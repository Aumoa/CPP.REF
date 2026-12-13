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
    int AnimationPreviewTimeSlot, bool HasExplicitVertexOffsetProperties, string? SecondaryRayEntry)
{
    internal const int MaxProperties = 1024;
    internal const uint CompiledFormat = 0x3453464c; // LFS4, little endian.
    internal sealed record Property(string Name, bool IsColor, float[] Values, bool AffectsVertexOffset = false,
        bool UsesSceneTime = false, bool IsSceneTimeScale = false);

    private sealed record Asset(int Version, string Name, string Domain, string Source, string Entry,
        Dictionary<string, Declaration> Properties, string ShadingModel = "Lit", string? ReflectionEntry = null,
        bool SamplesBaseColorTexture = false, bool CastsFaceShadow = false, string? ToonShadowStrengthProperty = null,
        float ToonLightFeather = 0.0f, bool SamplesOpaqueScene = false, string? VertexOffsetEntry = null,
        string? AnimationPreviewTimeProperty = null, string[]? VertexOffsetProperties = null,
        SceneTimeBinding? SceneTime = null, string? SecondaryRayEntry = null);

    private sealed record SceneTimeBinding(string Property, string? ScaleProperty = null);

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
                        !IsIdentifier(descriptor.Entry) || descriptor.Properties.Count > MaxProperties)
                    {
                        throw new InvalidDataException($"Expected a version 1 surface shader with up to {MaxProperties} properties and a valid GUID.");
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

                    if (descriptor.SecondaryRayEntry is { } secondary &&
                        (descriptor.Domain != "TranslucentSurface" || !IsIdentifier(secondary)))
                    {
                        throw new InvalidDataException("secondaryRayEntry requires TranslucentSurface and a valid function name.");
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
                        var explicitOffsets = descriptor.VertexOffsetProperties is not null;
                        if (descriptor.VertexOffsetProperties is { } offsetNames)
                        {
                            var names = offsetNames.ToHashSet(StringComparer.Ordinal);
                            if (descriptor.VertexOffsetEntry is null || names.Count != offsetNames.Length ||
                                names.Any(name => name is null || !descriptor.Properties.ContainsKey(name)))
                            {
                                throw new InvalidDataException("vertexOffsetProperties requires a vertex offset entry and unique declared properties.");
                            }
                            properties = properties.Select(property => property with { AffectsVertexOffset = names.Contains(property.Name) }).ToArray();
                        }
                        var previewTimeSlot = -1;
                        if (descriptor.AnimationPreviewTimeProperty is { } previewTimeProperty)
                        {
                            previewTimeSlot = Array.FindIndex(properties, property => property.Name == previewTimeProperty && property.Values.Length == 1);
                            if (previewTimeSlot < 0)
                            {
                                throw new InvalidDataException("animationPreviewTimeProperty requires a declared Float property.");
                            }
                        }
                        if (descriptor.SceneTime is { } clock)
                        {
                            var timeSlot = Array.FindIndex(properties,
                                property => property.Name == clock.Property && property.Values.Length == 1);
                            var scaleSlot = clock.ScaleProperty is null ? -1 : Array.FindIndex(properties,
                                property => property.Name == clock.ScaleProperty && property.Values.Length == 1);
                            if (timeSlot < 0 || (clock.ScaleProperty is not null && scaleSlot < 0) ||
                                timeSlot == scaleSlot || timeSlot == previewTimeSlot ||
                                (scaleSlot >= 0 && scaleSlot == previewTimeSlot))
                            {
                                throw new InvalidDataException("sceneTime requires distinct declared Float properties for time and optional scale, " +
                                    "separate from animationPreviewTimeProperty.");
                            }
                            properties[timeSlot] = properties[timeSlot] with { UsesSceneTime = true };
                            if (scaleSlot >= 0)
                            {
                                properties[scaleSlot] = properties[scaleSlot] with { IsSceneTimeScale = true };
                            }
                        }
                        if (descriptor.ToonShadowStrengthProperty is { } shadowProperty &&
                            (descriptor.ShadingModel != "Toon" ||
                                !properties.Any(property => property.Name == shadowProperty && property.Values.Length == 1)))
                        {
                            throw new InvalidDataException("toonShadowStrengthProperty requires a declared Float property on a Toon shader.");
                        }

                        var directory = Path.Combine(objectRoot, "SurfaceShaders", guid.ToString("D"));
                        Directory.CreateDirectory(directory);
                        var wrapper = Path.Combine(directory, "Surface.hlsl");
                        var common = MakeSurfaceSource(directory, source, engineShaders, properties, explicitOffsets, descriptor.SamplesOpaqueScene);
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
                            var offsetLoader = explicitOffsets ? "ReadVertexOffsetParameters" : "ReadMaterialParameters";
                            var offsetSource = common + $"#define LIBE_SURFACE_VERTEX_OFFSET {vertexEntry}\n" +
                                $"#define LIBE_READ_VERTEX_OFFSET_PARAMETERS {offsetLoader}\n";
                            var vertexText = offsetSource +
                                MakeInclude(directory, Path.Combine(engineShaders, "StaticMeshVertex.hlsli")) + "\n";
                            await WriteWrapperAsync(vertexWrapper, vertexText, cancellationToken);
                            if (!opaqueSceneOverlay)
                            {
                                deformationWrapper = Path.Combine(directory, "SurfaceDeformation.hlsl");
                                // Some raster offsets expand a macro that reads the raster Pass.
                                // The shared ray scene has no per-view constants.
                                await WriteWrapperAsync(deformationWrapper, "#define LIBE_SURFACE_DEFORMATION 1\n" + offsetSource +
                                    "#define Pass LIBE_DEFORMATION_REQUIRES_RASTER_VIEW\n" +
                                    MakeInclude(directory, Path.Combine(engineShaders, "Skinning.hlsl")) + "\n", cancellationToken);
                            }
                        }

                        var output = Path.Combine(executableDirectory, "Shaders", guid.ToString("D") + ".bin");
                        results.Add(new(path, source, wrapper, output, descriptor.Name, assetConfiguration, properties, descriptor.ShadingModel,
                            results.Count + 1, descriptor.Entry, descriptor.ReflectionEntry, descriptor.SamplesBaseColorTexture,
                            translucent, descriptor.CastsFaceShadow, descriptor.ToonShadowStrengthProperty,
                            descriptor.ToonLightFeather, descriptor.SamplesOpaqueScene, opaqueSceneOverlay, vertexWrapper, deformationWrapper,
                            previewTimeSlot, explicitOffsets, descriptor.SecondaryRayEntry));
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
        text.AppendLine(Include(Path.Combine(engine, "Assets/Shaders/SurfaceMaterial.hlsli")));
        assets = assets.Where(asset => !asset.IsOpaqueSceneOverlay).ToArray();
        if (assets.Any(asset => asset.SamplesOpaqueScene))
        {
            text.AppendLine(Include(Path.Combine(engine, "Assets/Shaders/OpaqueScene.hlsli")));
        }
        foreach (var asset in assets)
        {
            text.AppendLine($"namespace Surface{asset.RayId}").AppendLine("{");
            text.Append(MakeMaterialSource(directory, asset.SourcePath, asset.Properties, asset.HasExplicitVertexOffsetProperties));
            text.AppendLine("}");
        }
        const string evaluateRaySurface =
            "SurfaceOutput EvaluateRaySurface(uint id, SurfaceInput input, uint materialRow, inout float2 reflectance, " +
            "out uint shadingModel, out float2 toonLighting)";
        text.AppendLine(evaluateRaySurface)
            .AppendLine("{").AppendLine("    shadingModel = kSurfaceLit;").AppendLine("    toonLighting = float2(-1.0, 0.0);")
            .AppendLine("    switch (id)").AppendLine("    {");
        foreach (var asset in assets.Where(asset => !asset.IsTranslucent))
        {
            text.AppendLine($"    case {asset.RayId}:").AppendLine("    {");
            text.AppendLine($"        Surface{asset.RayId}::MaterialParameters material = Surface{asset.RayId}::ReadMaterialParameters(materialRow);");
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
        text.AppendLine("    }").AppendLine("    SurfaceOutput surface = { SurfaceMaterialRows[materialRow + 1u].rgb, input.WorldNormal };")
            .AppendLine("    return surface;").AppendLine("}");
        // An overlay can be reached while shading an opaque reflection, before the scene snapshot exists.
        // Keep scene-sampling functions out of that call graph even for compilers that retain every switch arm.
        const string evaluateTransparency = "float4 EvaluateRayTransparency(uint id, SurfaceInput input, uint materialRow)";
        const string evaluateOverlay = "float4 EvaluateRayOverlay(uint id, SurfaceInput input, uint materialRow)";
        const string evaluateSecondary = "float4 EvaluateSecondaryRaySurface(uint id, SecondarySurfaceInput hit, uint materialRow)";
        foreach (var overlay in new[] { false, true })
        {
            text.AppendLine(overlay ? evaluateOverlay : evaluateTransparency)
                .AppendLine("{").AppendLine("    switch (id)").AppendLine("    {");
            foreach (var asset in assets.Where(asset => asset.IsTranslucent && asset.SamplesBaseColorTexture == overlay))
            {
                var call = $"Surface{asset.RayId}::{asset.Entry}(input, Surface{asset.RayId}::ReadMaterialParameters(materialRow))";
                var color = asset.SamplesOpaqueScene ? call : $"saturate({call})";
                text.AppendLine($"    case {asset.RayId}:")
                    .AppendLine($"        return {color};");
            }
            text.AppendLine("    }").AppendLine("    return 0.0;").AppendLine("}");
        }
        text.AppendLine(evaluateSecondary).AppendLine("{").AppendLine("    switch (id)").AppendLine("    {");
        foreach (var asset in assets.Where(asset => asset.IsTranslucent && !asset.SamplesBaseColorTexture &&
            (asset.SecondaryRayEntry is not null || !asset.SamplesOpaqueScene)))
        {
            var hit = asset.SecondaryRayEntry is null ? "MakeSurfaceInput(hit.WorldNormal, hit.Uv)" : "hit";
            var entry = asset.SecondaryRayEntry ?? asset.Entry;
            text.AppendLine($"    case {asset.RayId}:")
                .AppendLine($"        return Surface{asset.RayId}::{entry}({hit}, Surface{asset.RayId}::ReadMaterialParameters(materialRow));");
        }
        text.AppendLine("    }").AppendLine("    return 0.0;").AppendLine("}");

        var catalog = Path.Combine(directory, "RaySurfaceFunctions.hlsli");
        var wrapperPath = Path.Combine(directory, "RayStaticMesh.hlsl");
        foreach (var (path, content) in new[]
        {
            (catalog, text.ToString()),
            (wrapperPath, Include(Path.Combine(engine, "Assets/Shaders/SurfaceTypes.hlsli")) + "\n" +
                evaluateRaySurface + ";\n" +
                evaluateTransparency + ";\n" +
                evaluateOverlay + ";\n" +
                evaluateSecondary + ";\n" +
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
                writer.Write(CompiledFormat);
                writer.Write(RayId);
                writer.Write((ShadingModel == "Unlit" ? 1 : 0) | (SamplesBaseColorTexture ? 2 : 0) |
                    (IsTranslucent ? 4 : 0) | (CastsFaceShadow ? 8 : 0) | (ShadingModel == "ToonFace" ? 16 : 0) |
                    (SamplesOpaqueScene ? 32 : 0) | (vertex is null ? 0 : 64) | (deformation is null ? 0 : 128) |
                    (IsOpaqueSceneOverlay ? 256 : 0) | ((AnimationPreviewTimeSlot + 1) << 9) |
                    (SecondaryRayEntry is not null ? 1 << 30 : 0) |
                    (HasExplicitVertexOffsetProperties ? int.MinValue : 0));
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
                    writer.Write(property.Values.Length | (property.IsColor ? 0x100 : 0) |
                        (property.AffectsVertexOffset ? 0x200 : 0) |
                        (property.UsesSceneTime ? 0x400 : 0) | (property.IsSceneTimeScale ? 0x800 : 0));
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
        if (!IsIdentifier(name) || name == "Reflectance" || declaration is null)
        {
            throw new InvalidDataException($"Invalid shader property '{name}'.");
        }

        var count = declaration.Type switch
        {
            "Float" => 1,
            "Float2" => 2,
            "Float3" => 3,
            "Float4" or "Color" => 4,
            _ => throw new InvalidDataException($"Unsupported type for property '{name}'."),
        };
        float[] values = count == 1 ? [declaration.Default.GetSingle()] :
            declaration.Default.EnumerateArray().Select(value => value.GetSingle()).ToArray();
        if (values.Length != count || values.Any(value => !float.IsFinite(value)))
        {
            throw new InvalidDataException($"Invalid default for shader property '{name}'.");
        }
        return new(name, declaration.Type == "Color", values);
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

    private static string MakeMaterialSource(string directory, string source, Property[] properties, bool explicitOffsets)
    {
        var text = new StringBuilder();
        var slots = properties.Select((property, index) => (Property: property, Row: index + 1)).ToArray();
        void WriteParameters(string typeName, (Property Property, int Row)[] selected, bool reflectance)
        {
            text.AppendLine($"struct {typeName}").AppendLine("{");
            if (reflectance)
            {
                text.AppendLine("    float2 Reflectance;");
            }
            else if (selected.Length == 0)
            {
                text.AppendLine("    float Unused;");
            }
            foreach (var (property, _) in selected)
            {
                var type = property.Values.Length == 1 ? "float" : $"float{property.Values.Length}";
                text.AppendLine($"    {type} {property.Name};");
            }
            text.AppendLine("};");
            text.AppendLine($"{typeName} Read{typeName}(uint materialRow)").AppendLine("{");
            text.AppendLine($"    {typeName} material = ({typeName})0;");
            if (reflectance)
            {
                text.AppendLine("    material.Reflectance = SurfaceMaterialRows[materialRow].xy;");
            }
            foreach (var (property, row) in selected)
            {
                var channels = "xyzw"[..property.Values.Length];
                text.AppendLine($"    material.{property.Name} = SurfaceMaterialRows[materialRow + {row}u].{channels};");
            }
            text.AppendLine("    return material;").AppendLine("}");
        }
        WriteParameters("MaterialParameters", slots, true);
        if (explicitOffsets)
        {
            WriteParameters("VertexOffsetParameters", slots.Where(slot => slot.Property.AffectsVertexOffset).ToArray(), false);
        }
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
        Property[] properties, bool explicitOffsets, bool samplesOpaqueScene)
    {
        var text = new StringBuilder();
        text.AppendLine(MakeInclude(directory, Path.Combine(engineShaders, "SurfaceTypes.hlsli")));
        text.AppendLine(MakeInclude(directory, Path.Combine(engineShaders, "SurfaceMaterial.hlsli")));
        if (samplesOpaqueScene)
        {
            text.AppendLine("#define LIBE_SAMPLE_OPAQUE_SCENE 1");
            text.AppendLine(MakeInclude(directory, Path.Combine(engineShaders, "OpaqueScene.hlsli")));
        }
        text.Append(MakeMaterialSource(directory, source, properties, explicitOffsets));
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
