using System.Globalization;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.RegularExpressions;
using BuildTool.ProjectModel;
using BuildTool.Rules;

namespace BuildTool.Execution;

internal sealed record SurfaceShaderAsset(string DescriptorPath, string SourcePath, string WrapperPath, string Output, string Name,
    BuildConfiguration Configuration, SurfaceShaderAsset.Property[] Properties, string ShadingModel, int RayId, string Entry, string? ReflectionEntry,
    bool SamplesBaseColorTexture, bool IsTranslucent, bool CastsFaceShadow, string? ToonShadowStrengthProperty, float ToonLightFeather,
    bool SamplesOpaqueScene, bool IsOpaqueSceneOverlay, string? VertexWrapperPath, string? DeformationWrapperPath,
    int AnimationPreviewTimeSlot)
{
    internal sealed record Property(string Name, bool IsColor, float[] Values);

    private sealed record Asset(int Version, string Name, string Domain, string Source, string Entry,
        Dictionary<string, Declaration> Properties, string ShadingModel = "Lit", string? ReflectionEntry = null,
        bool SamplesBaseColorTexture = false, bool CastsFaceShadow = false, string? ToonShadowStrengthProperty = null,
        float ToonLightFeather = 0.0f, bool SamplesOpaqueScene = false, string? VertexOffsetEntry = null,
        string? AnimationPreviewTimeProperty = null);

    private sealed record Declaration(string Type, JsonElement Default);

    private sealed record Metadata(int Version, string Guid, string Type);

    internal sealed record InactiveShader(string DescriptorPath, Guid Guid, string RuntimePath)
    {
        public void RemoveOutputs(string executableDirectory, bool hasActiveDescriptor)
        {
            var shaders = Path.Combine(executableDirectory, "Shaders");
            if (Directory.Exists(shaders))
            {
                File.Delete(Path.Combine(shaders, $"{Guid:D}.bin"));
            }

            var descriptor = Path.Combine(executableDirectory, RuntimePath);
            if (!hasActiveDescriptor && Directory.Exists(Path.GetDirectoryName(descriptor)))
            {
                File.Delete(descriptor);
                File.Delete(descriptor + ".meta");
            }
        }
    }

    private static readonly JsonSerializerOptions Json = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow,
        RespectRequiredConstructorParameters = true,
        RespectNullableAnnotations = true,
        AllowDuplicateProperties = false,
    };

    public static async Task<(SurfaceShaderAsset[] Active, InactiveShader[] Inactive)> PrepareAsync(
        EvaluatedProject project, EvaluatedConfiguration configuration, string objectRoot, string executableDirectory,
        CancellationToken cancellationToken)
    {
        var results = new List<SurfaceShaderAsset>();
        var inactive = new List<InactiveShader>();
        var ids = new HashSet<Guid>();
        var engine = project.EngineRoot ?? project.Root;
        var engineShaders = Path.Combine(engine, "Assets", "Shaders");
        foreach (var root in new[] { project.Root, engine }.Distinct())
        {
            var assets = Path.Combine(root, "Assets");
            if (!Directory.Exists(assets))
            {
                continue;
            }

            var assetConfiguration = configuration.Name;
            if (assetConfiguration == BuildConfiguration.DebugGame)
            {
                assetConfiguration = root == project.Root && project.Manifest.Owner == ProjectOwner.Game
                    ? BuildConfiguration.Debug
                    : BuildConfiguration.Development;
            }

            var paths = Directory.EnumerateFiles(assets, "*.shader.libeasset", new EnumerationOptions
            {
                RecurseSubdirectories = true,
                AttributesToSkip = FileAttributes.ReparsePoint,
                IgnoreInaccessible = false,
            }).Order(StringComparer.Ordinal);
            foreach (var path in paths)
            {
                try
                {
                    var descriptor = await ReadAsync<Asset>(path, cancellationToken);
                    var metadata = await ReadAsync<Metadata>(path + ".meta", cancellationToken);
                    if (metadata.Version != 1 || metadata.Type != "Shader" ||
                        !Guid.TryParseExact(metadata.Guid, "D", out var guid) || guid == Guid.Empty ||
                        metadata.Guid != guid.ToString("D") ||
                        descriptor.Version != 1 ||
                        descriptor.Domain is not ("OpaqueSurface" or "TranslucentSurface" or "SurfaceOverlay" or "OpaqueSceneOverlay") ||
                        string.IsNullOrWhiteSpace(descriptor.Name) || Encoding.UTF8.GetByteCount(descriptor.Name) > 256 ||
                        !IsIdentifier(descriptor.Entry) || descriptor.Properties.Count > 2)
                    {
                        throw new InvalidDataException("Expected a version 1 surface shader with up to two properties and a valid GUID.");
                    }
                    if (descriptor.ShadingModel is not ("Lit" or "Unlit" or "Toon" or "ToonFace") ||
                        (descriptor.ReflectionEntry is not null &&
                            (descriptor.ShadingModel != "Lit" || !IsIdentifier(descriptor.ReflectionEntry))))
                    {
                        throw new InvalidDataException("Shading model must be Lit, Unlit, Toon or ToonFace. Only Lit shaders may declare a valid reflectionEntry.");
                    }
                    if (descriptor.ToonLightFeather is < 0.0f or > 1.0f ||
                        (descriptor.ToonLightFeather != 0.0f && descriptor.ShadingModel != "Toon"))
                    {
                        throw new InvalidDataException("toonLightFeather requires a value from 0 to 1 on a Toon shader.");
                    }

                    var translucent = descriptor.Domain != "OpaqueSurface";
                    var overlay = descriptor.Domain == "SurfaceOverlay";
                    var opaqueSceneOverlay = descriptor.Domain == "OpaqueSceneOverlay";
                    if (translucent && (descriptor.ShadingModel != "Unlit" || descriptor.SamplesBaseColorTexture != overlay))
                    {
                        throw new InvalidDataException("TranslucentSurface and OpaqueSceneOverlay require Unlit shading without a base color texture. " +
                            "SurfaceOverlay requires Unlit shading with a base color texture.");
                    }

                    if (descriptor.SamplesOpaqueScene && descriptor.Domain != "TranslucentSurface" && !opaqueSceneOverlay)
                    {
                        throw new InvalidDataException("samplesOpaqueScene requires TranslucentSurface or OpaqueSceneOverlay.");
                    }

                    if (opaqueSceneOverlay && !descriptor.SamplesOpaqueScene)
                    {
                        throw new InvalidDataException("OpaqueSceneOverlay requires samplesOpaqueScene.");
                    }

                    if (descriptor.VertexOffsetEntry is { } offset &&
                        ((descriptor.Domain != "TranslucentSurface" && !opaqueSceneOverlay) || !IsIdentifier(offset)))
                    {
                        throw new InvalidDataException("vertexOffsetEntry requires TranslucentSurface or OpaqueSceneOverlay and a valid function name.");
                    }

                    if (translucent && descriptor.CastsFaceShadow)
                    {
                        throw new InvalidDataException("A face shadow caster must be opaque.");
                    }

                    if (!ids.Add(guid))
                    {
                        throw new InvalidDataException($"Duplicate shader GUID {guid:D}.");
                    }

                    if (!configuration.UsesToonRendering && descriptor.ShadingModel is ("Toon" or "ToonFace"))
                    {
                        inactive.Add(new(path, guid, Path.GetRelativePath(root, path)));
                        continue;
                    }

                    var sourceDirectory = Path.GetDirectoryName(path)!;
                    if (Path.IsPathRooted(descriptor.Source) ||
                        !Path.GetExtension(descriptor.Source).Equals(".hlsl", StringComparison.OrdinalIgnoreCase))
                    {
                        throw new InvalidDataException("Source must be a relative .hlsl path.");
                    }

                    var source = Manifest.InputPath(root,
                        Path.GetRelativePath(root, Path.GetFullPath(descriptor.Source, sourceDirectory)));
                    if (!Path.GetRelativePath(assets, source).StartsWith(".." + Path.DirectorySeparatorChar, StringComparison.Ordinal) &&
                        File.Exists(source))
                    {
                        var properties = descriptor.Properties.Select(pair => ParseProperty(pair.Key, pair.Value)).ToArray();
                        var previewTimeSlot = -1;
                        if (descriptor.AnimationPreviewTimeProperty is { } previewTimeProperty)
                        {
                            previewTimeSlot = Array.FindIndex(properties, property => property.Name == previewTimeProperty && !property.IsColor);
                            if (previewTimeSlot < 0)
                            {
                                throw new InvalidDataException("animationPreviewTimeProperty requires a declared Float property.");
                            }
                        }
                        if (descriptor.ToonShadowStrengthProperty is { } shadowProperty &&
                            (descriptor.ShadingModel != "Toon" ||
                                !properties.Any(property => property.Name == shadowProperty && !property.IsColor)))
                        {
                            throw new InvalidDataException("toonShadowStrengthProperty requires a declared Float property on a Toon shader.");
                        }

                        var directory = Path.Combine(objectRoot, "SurfaceShaders", guid.ToString("D"));
                        Directory.CreateDirectory(directory);
                        var wrapper = Path.Combine(directory, "Surface.hlsl");
                        var common = MakeSurfaceSource(directory, source, engineShaders, properties, descriptor.SamplesOpaqueScene);
                        var text = MakeWrapper(directory, engineShaders, common, descriptor.Entry,
                            descriptor.ShadingModel, descriptor.ReflectionEntry, descriptor.SamplesBaseColorTexture,
                            translucent, descriptor.CastsFaceShadow, descriptor.ToonShadowStrengthProperty,
                            descriptor.ToonLightFeather);
                        await WriteWrapperAsync(wrapper, text, cancellationToken);
                        string? vertexWrapper = null;
                        string? deformationWrapper = null;
                        if (descriptor.VertexOffsetEntry is { } vertexEntry)
                        {
                            vertexWrapper = Path.Combine(directory, "SurfaceVertex.hlsl");
                            var offsetSource = common + $"#define LIBE_SURFACE_VERTEX_OFFSET {vertexEntry}\n";
                            var vertexText = offsetSource +
                                MakeInclude(directory, Path.Combine(engineShaders, "StaticMeshVertex.hlsli")) + "\n";
                            await WriteWrapperAsync(vertexWrapper, vertexText, cancellationToken);
                            if (!opaqueSceneOverlay)
                            {
                                deformationWrapper = Path.Combine(directory, "SurfaceDeformation.hlsl");
                                // Some raster offsets expand a macro that reads the raster Pass.
                                // The shared ray scene has no per-view constants.
                                await WriteWrapperAsync(deformationWrapper, offsetSource +
                                    "#define Pass LIBE_DEFORMATION_REQUIRES_RASTER_VIEW\n" +
                                    MakeInclude(directory, Path.Combine(engineShaders, "Skinning.hlsl")) + "\n", cancellationToken);
                            }
                        }

                        var output = Path.Combine(executableDirectory, "Shaders", guid.ToString("D") + ".bin");
                        results.Add(new(path, source, wrapper, output, descriptor.Name, assetConfiguration, properties, descriptor.ShadingModel,
                            results.Count + 1, descriptor.Entry, descriptor.ReflectionEntry, descriptor.SamplesBaseColorTexture,
                            translucent, descriptor.CastsFaceShadow, descriptor.ToonShadowStrengthProperty,
                            descriptor.ToonLightFeather, descriptor.SamplesOpaqueScene, opaqueSceneOverlay, vertexWrapper, deformationWrapper,
                            previewTimeSlot));
                        continue;
                    }

                    throw new InvalidDataException("Source must exist under the owning Assets directory.");
                }
                catch (Exception exception) when (exception is IOException or InvalidDataException or JsonException or
                    ArgumentException or InvalidOperationException or FormatException)
                {
                    throw new InvalidOperationException($"Shader asset '{path}': {exception.Message}", exception);
                }
            }
        }
        return (results.ToArray(), inactive.ToArray());
    }

    public static async Task<string> PrepareRayShaderAsync(string engine, string objectRoot,
        SurfaceShaderAsset[] assets, CancellationToken cancellationToken, bool validateOnly = false)
    {
        var directory = Path.Combine(objectRoot, "SurfaceShaders");
        Directory.CreateDirectory(directory);
        string Include(string path) => MakeInclude(directory, path);
        var text = new StringBuilder();
        text.AppendLine(Include(Path.Combine(engine, "Assets/Shaders/SurfaceTypes.hlsli")));
        assets = assets.Where(asset => !asset.IsOpaqueSceneOverlay).ToArray();
        if (assets.Any(asset => asset.SamplesOpaqueScene))
        {
            text.AppendLine(Include(Path.Combine(engine, "Assets/Shaders/OpaqueScene.hlsli")));
        }
        foreach (var asset in assets)
        {
            text.AppendLine($"namespace Surface{asset.RayId}").AppendLine("{");
            text.Append(MakeMaterialSource(directory, asset.SourcePath, asset.Properties));
            text.AppendLine("}");
        }
        const string evaluateRaySurface =
            "SurfaceOutput EvaluateRaySurface(uint id, SurfaceInput input, float4 values[2], inout float2 reflectance, " +
            "out uint shadingModel, out float2 toonLighting)";
        text.AppendLine(evaluateRaySurface)
            .AppendLine("{").AppendLine("    shadingModel = kSurfaceLit;").AppendLine("    toonLighting = float2(-1.0, 0.0);")
            .AppendLine("    switch (id)").AppendLine("    {");
        foreach (var asset in assets.Where(asset => !asset.IsTranslucent))
        {
            text.AppendLine($"    case {asset.RayId}:").AppendLine("    {");
            text.AppendLine($"        Surface{asset.RayId}::MaterialParameters material = Surface{asset.RayId}::ReadMaterialParameters(values);");
            text.AppendLine($"        shadingModel = kSurface{asset.ShadingModel};");
            if (asset.ReflectionEntry is not null)
            {
                text.AppendLine($"        reflectance = Surface{asset.RayId}::{asset.ReflectionEntry}(input, material, reflectance);");
            }
            if (asset.ToonShadowStrengthProperty is { } shadowProperty)
            {
                text.AppendLine($"        toonLighting.x = material.{shadowProperty};");
            }
            if (asset.ToonLightFeather != 0.0f)
            {
                text.AppendLine($"        toonLighting.y = {asset.ToonLightFeather.ToString("R", CultureInfo.InvariantCulture)};");
            }
            text.AppendLine($"        return Surface{asset.RayId}::{asset.Entry}(input, material);").AppendLine("    }");
        }
        text.AppendLine("    }").AppendLine("    SurfaceOutput surface = { values[0].rgb, input.WorldNormal };")
            .AppendLine("    return surface;").AppendLine("}");
        // An overlay can be reached while shading an opaque reflection, before the scene snapshot exists.
        // Keep scene-sampling functions out of that call graph even for compilers that retain every switch arm.
        const string evaluateTransparency = "float4 EvaluateRayTransparency(uint id, SurfaceInput input, float4 values[2])";
        const string evaluateOverlay = "float4 EvaluateRayOverlay(uint id, SurfaceInput input, float4 values[2])";
        foreach (var overlay in new[] { false, true })
        {
            text.AppendLine(overlay ? evaluateOverlay : evaluateTransparency)
                .AppendLine("{").AppendLine("    switch (id)").AppendLine("    {");
            foreach (var asset in assets.Where(asset => asset.IsTranslucent && asset.SamplesBaseColorTexture == overlay))
            {
                var call = $"Surface{asset.RayId}::{asset.Entry}(input, Surface{asset.RayId}::ReadMaterialParameters(values))";
                var color = asset.SamplesOpaqueScene ? call : $"saturate({call})";
                text.AppendLine($"    case {asset.RayId}:")
                    .AppendLine($"        return {color};");
            }
            text.AppendLine("    }").AppendLine("    return 0.0;").AppendLine("}");
        }
        var catalog = Path.Combine(directory, "RaySurfaceFunctions.hlsli");
        var wrapperPath = Path.Combine(directory, "RayStaticMesh.hlsl");
        foreach (var (path, content) in new[]
        {
            (catalog, text.ToString()),
            (wrapperPath, Include(Path.Combine(engine, "Assets/Shaders/SurfaceTypes.hlsli")) + "\n" +
                evaluateRaySurface + ";\n" +
                evaluateTransparency + ";\n" +
                evaluateOverlay + ";\n" +
                Include(Path.Combine(engine, "Assets/Shaders/StaticMesh.hlsl")) + "\n" + Include(catalog) + "\n"),
        })
        {
            if (!File.Exists(path) || await File.ReadAllTextAsync(path, cancellationToken) != content)
            {
                if (validateOnly)
                {
                    throw new InvalidOperationException("The embedded ray shader catalog changed. Rebuild the full editor target and reopen it.");
                }
                await File.WriteAllTextAsync(path, content, cancellationToken);
            }
        }
        return wrapperPath;
    }

    public ShaderDefinition Definition => new(WrapperPath, IsTranslucent ? "TranslucentPixel" : "GBufferPixel", "ps_6_0", "Surface");

    public async Task WriteCompiledAsync(byte[] bytecode, byte[]? vertex, byte[]? deformation, CancellationToken cancellationToken)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(Output)!);
        var temporary = Output + ".tmp";
        try
        {
            await using (var file = File.Create(temporary))
            {
                using var writer = new BinaryWriter(file, Encoding.UTF8, leaveOpen: true);
                writer.Write(0x3353464c); // LFS3, little endian.
                writer.Write(RayId);
                writer.Write((ShadingModel == "Unlit" ? 1 : 0) | (SamplesBaseColorTexture ? 2 : 0) |
                    (IsTranslucent ? 4 : 0) | (CastsFaceShadow ? 8 : 0) | (ShadingModel == "ToonFace" ? 16 : 0) |
                    (SamplesOpaqueScene ? 32 : 0) | (vertex is null ? 0 : 64) | (deformation is null ? 0 : 128) |
                    (IsOpaqueSceneOverlay ? 256 : 0) | ((AnimationPreviewTimeSlot + 1) << 9));
                void WriteText(string text)
                {
                    var utf8 = Encoding.UTF8.GetBytes(text);
                    writer.Write(utf8.Length);
                    writer.Write(utf8);
                }

                WriteText(Name);
                writer.Write(Properties.Length);
                foreach (var property in Properties)
                {
                    WriteText(property.Name);
                    writer.Write(property.IsColor ? 4 : 1);
                    foreach (var value in property.Values)
                    {
                        writer.Write(value);
                    }
                }
                writer.Write(bytecode.Length);
                await file.WriteAsync(bytecode, cancellationToken);
                if (vertex is not null)
                {
                    writer.Write(vertex.Length);
                    await file.WriteAsync(vertex, cancellationToken);
                }
                if (deformation is not null)
                {
                    writer.Write(deformation.Length);
                    await file.WriteAsync(deformation, cancellationToken);
                }
            }
            File.Move(temporary, Output, overwrite: true);
        }
        finally
        {
            File.Delete(temporary);
        }
    }

    private static async Task<T> ReadAsync<T>(string path, CancellationToken cancellationToken)
    {
        await using var file = File.OpenRead(path);
        if (file.Length > 64 * 1024)
        {
            throw new InvalidDataException("The descriptor exceeds 64 KiB.");
        }
        return await JsonSerializer.DeserializeAsync<T>(file, Json, cancellationToken)
            ?? throw new InvalidDataException("Expected a JSON object.");
    }

    private static bool IsIdentifier(string name) => Regex.IsMatch(name, @"\A[A-Za-z][A-Za-z0-9_]{0,63}\z",
        RegexOptions.CultureInvariant);

    private static Property ParseProperty(string name, Declaration declaration)
    {
        if (!IsIdentifier(name) || declaration is null)
        {
            throw new InvalidDataException($"Invalid shader property '{name}'.");
        }

        var color = declaration.Type == "Color";
        float[] values = declaration.Type switch
        {
            "Color" when declaration.Default.ValueKind == JsonValueKind.Array =>
                declaration.Default.EnumerateArray().Select(value => value.GetSingle()).ToArray(),
            "Float" => [declaration.Default.GetSingle()],
            _ => throw new InvalidDataException($"Unsupported type or default for property '{name}'."),
        };
        if (values.Length != (color ? 4 : 1) || values.Any(value => !float.IsFinite(value)))
        {
            throw new InvalidDataException($"Invalid default for shader property '{name}'.");
        }
        return new(name, color, values);
    }

    private static string MakeInclude(string directory, string path)
    {
        // Windows DXC can reject a deep relative include before normalizing its parent segments.
        var include = (OperatingSystem.IsWindows() ? Path.GetFullPath(path) : Path.GetRelativePath(directory, path))
            .Replace('\\', '/');
        if (include.IndexOfAny(['"', '\r', '\n']) >= 0)
        {
            throw new InvalidDataException("Shader include paths cannot contain quotes or line breaks.");
        }
        return $"#include \"{include}\"";
    }

    private static string MakeMaterialSource(string directory, string source, Property[] properties)
    {
        var text = new StringBuilder();
        text.AppendLine("struct MaterialParameters").AppendLine("{");
        foreach (var property in properties)
        {
            text.AppendLine($"    {(property.IsColor ? "float4" : "float")} {property.Name};");
        }
        if (properties.Length == 0)
        {
            text.AppendLine("    float Unused;");
        }
        text.AppendLine("};");
        text.AppendLine("MaterialParameters ReadMaterialParameters(float4 values[2])").AppendLine("{");
        text.AppendLine("    MaterialParameters material = (MaterialParameters)0;");
        for (var index = 0; index < properties.Length; ++index)
        {
            text.AppendLine($"    material.{properties[index].Name} = values[{index}]{(properties[index].IsColor ? "" : ".x")};");
        }
        text.AppendLine("    return material;").AppendLine("}");
        text.AppendLine(MakeInclude(directory, source));
        return text.ToString();
    }

    private static async Task WriteWrapperAsync(string path, string text, CancellationToken cancellationToken)
    {
        if (!File.Exists(path) || await File.ReadAllTextAsync(path, cancellationToken) != text)
        {
            await File.WriteAllTextAsync(path, text, cancellationToken);
        }
    }

    private static string MakeSurfaceSource(string directory, string source, string engineShaders,
        Property[] properties, bool samplesOpaqueScene)
    {
        var text = new StringBuilder();
        text.AppendLine(MakeInclude(directory, Path.Combine(engineShaders, "SurfaceTypes.hlsli")));
        if (samplesOpaqueScene)
        {
            text.AppendLine("#define LIBE_SAMPLE_OPAQUE_SCENE 1");
            text.AppendLine(MakeInclude(directory, Path.Combine(engineShaders, "OpaqueScene.hlsli")));
        }
        text.Append(MakeMaterialSource(directory, source, properties));
        return text.ToString();
    }

    private static string MakeWrapper(string directory, string engineShaders, string common, string entry,
        string shadingModel, string? reflectionEntry, bool samplesBaseColorTexture,
        bool translucent, bool castsFaceShadow, string? toonShadowStrengthProperty, float toonLightFeather)
    {
        var text = new StringBuilder(common);
        text.AppendLine($"#define LIBE_SURFACE_ENTRY {entry}");
        text.AppendLine($"#define LIBE_SURFACE_TRANSLUCENT {(translucent ? 1 : 0)}");
        text.AppendLine($"#define LIBE_SURFACE_UNLIT {(shadingModel == "Unlit" ? 1 : 0)}");
        text.AppendLine($"#define LIBE_SURFACE_MODEL kSurface{shadingModel}");
        text.AppendLine($"#define LIBE_SURFACE_BASE_COLOR_TEXTURE {(samplesBaseColorTexture ? 1 : 0)}");
        text.AppendLine($"#define LIBE_SURFACE_CASTS_FACE_SHADOW {(castsFaceShadow ? 1 : 0)}");
        text.AppendLine($"#define LIBE_SURFACE_TOON_LIGHT_FEATHER {toonLightFeather.ToString("R", CultureInfo.InvariantCulture)}");
        if (reflectionEntry is not null)
        {
            text.AppendLine($"#define LIBE_SURFACE_REFLECTION_ENTRY {reflectionEntry}");
        }
        if (toonShadowStrengthProperty is not null)
        {
            text.AppendLine($"#define LIBE_SURFACE_TOON_SHADOW_STRENGTH material.{toonShadowStrengthProperty}");
        }
        text.AppendLine(MakeInclude(directory, Path.Combine(engineShaders, "SurfacePixel.hlsli")));
        return text.ToString();
    }
}
