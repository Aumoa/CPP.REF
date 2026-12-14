using BuildTool.ProjectModel;
using System.Text;
using YamlDotNet.RepresentationModel;

namespace BuildTool.Execution;

internal sealed class GameContent(string directory, bool server = false)
{
    private sealed record Asset(string Type, string Source, string Output);

    private static readonly EnumerationOptions AssetEnumeration = new()
    {
        RecurseSubdirectories = true,
        AttributesToSkip = FileAttributes.ReparsePoint,
        IgnoreInaccessible = false,
    };

    private readonly HashSet<string> m_outputs = new(StringComparer.OrdinalIgnoreCase);
    private readonly Dictionary<string, Asset> m_assets = new(StringComparer.Ordinal);
    private readonly Dictionary<string, string> m_assetGuidsByPath = new(
        OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal);
    private readonly HashSet<string> m_strippedAssets = new(
        OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal);
    private readonly HashSet<string> m_runtimeAssetGuids = new(StringComparer.Ordinal);
    private string[] m_scenes = [];
    private (string Type, string Guid)[] m_additionalAssets = [];
    private string m_additionalAssetOrigin = "";
    private bool m_isMobile;

    private static string SceneSettings(EvaluatedProject project)
    {
        var settings = Path.Combine(project.Root, "ProjectSettings", "BuildSettings.yaml");
        return File.Exists(settings) ? settings : Path.Combine(project.Root, "Build", "Scenes.yaml");
    }

    public async Task PrepareAsync(EvaluatedProject project, string objectRoot, List<FileDeployment> deployments,
        CancellationToken cancellationToken, IReadOnlySet<string>? inactiveShaders = null)
    {
        m_isMobile = project.IsMobile;
        var settings = SceneSettings(project);
        if (File.Exists(settings))
        {
            (m_scenes, m_additionalAssets) = ReadBuildSettings(settings, project.Target.Name);
            m_additionalAssetOrigin = $"'{settings}':additionalAssets.{project.Target.Name}";
        }
        var selected = m_scenes.ToHashSet();
        var missing = m_scenes.ToHashSet();

        async Task StageAsync(string source, string relative)
        {
            var output = Path.Combine(directory, relative);
            if (!m_outputs.Add(output))
            {
                throw new InvalidDataException($"Duplicate game content output '{relative}'.");
            }
            var state = Path.Combine(objectRoot, "GameContent", "State", relative + ".json");
            if (await FileDeployment.PlanAsync(source, output, state, cancellationToken) is { } action)
            {
                deployments.Add(action);
            }
        }

        async Task CollectAsync(string root, string owner, bool game)
        {
            var assets = Path.Combine(root, "Assets");
            if (!Directory.Exists(assets) || (File.GetAttributes(assets) & FileAttributes.ReparsePoint) != 0)
            {
                return;
            }
            foreach (var asset in Directory.EnumerateFiles(assets, "*.libeasset", AssetEnumeration).Order(StringComparer.Ordinal))
            {
                cancellationToken.ThrowIfCancellationRequested();
                if (inactiveShaders?.Contains(asset) == true)
                {
                    continue;
                }

                var metadata = ReadMapping(asset + ".meta", 64 * 1024);
                var guid = ReadScalar(metadata, "guid");
                var type = ReadScalar(metadata, "type");
                if (ReadScalar(metadata, "version") != "1" || guid is null || !IsGuid(guid) || string.IsNullOrEmpty(type))
                {
                    throw new InvalidDataException($"Invalid asset metadata at '{asset}.meta'. Expected version 1, a GUID and a type.");
                }
                if (server && type is ("Shader" or "Material" or "ColorTexture"))
                {
                    m_strippedAssets.Add(asset);
                    continue;
                }
                if (type == "Scene" && (!game || !selected.Contains(guid)))
                {
                    continue;
                }
                var relative = Path.Combine("Assets", owner, Path.GetRelativePath(assets, asset));
                if (!m_assets.TryAdd(guid, new(type, asset, Path.Combine(directory, relative))))
                {
                    throw new InvalidDataException($"Duplicate asset GUID '{guid}' in '{asset}' and '{m_assets[guid].Source}'.");
                }
                m_assetGuidsByPath.Add(asset, guid);
                if (type == "Scene")
                {
                    missing.Remove(guid);
                }
                await StageAsync(asset, relative);
                await StageAsync(asset + ".meta", relative + ".meta");
            }
        }

        await CollectAsync(project.Root, "Game", true);
        if (project.EngineRoot is { } engine)
        {
            await CollectAsync(engine, "Engine", false);
        }
        if (missing.Count != 0)
        {
            throw new InvalidDataException($"Build Settings '{settings}' references missing game scenes: {string.Join(", ", m_scenes.Where(missing.Contains))}.");
        }

        var index = Path.Combine(objectRoot, "GameContent", "Scenes.txt");
        var contents = string.Concat(m_scenes.Select(guid => guid + "\n"));
        Directory.CreateDirectory(Path.GetDirectoryName(index)!);
        if (!File.Exists(index) || await File.ReadAllTextAsync(index, cancellationToken) != contents)
        {
            await File.WriteAllTextAsync(index, contents, cancellationToken);
        }
        await StageAsync(index, "Scenes.txt");
    }

    public bool IncludeRuntimeAsset(string path)
    {
        var assetPath = path.EndsWith(".libeasset.meta", StringComparison.OrdinalIgnoreCase) ? path[..^5] : path;
        if (!m_assetGuidsByPath.TryGetValue(assetPath, out var guid))
        {
            return m_strippedAssets.Contains(assetPath);
        }

        m_runtimeAssetGuids.Add(guid);
        return true;
    }

    public IEnumerable<string> PackageFiles(string executableDirectory, CancellationToken cancellationToken)
    {
        var included = new HashSet<string>(StringComparer.Ordinal);
        var pending = new Queue<(Asset Asset, string Guid, string Origin)>();
        var files = new List<string>
        {
            Path.Combine(directory, "Scenes.txt"),
        };

        void IncludeProperties(YamlNode? node, string origin, int depth = 0)
        {
            if (node is not YamlMappingNode mapping)
            {
                return;
            }
            if (depth >= 32 || !mapping.Anchor.IsEmpty || !mapping.Tag.IsEmpty)
            {
                throw new InvalidDataException($"Unsupported asset property nesting, anchor or tag at {origin}.");
            }
            if (ReadField(mapping, AssetReferenceDocument.Key) is not null)
            {
                var (type, guid) = AssetReferenceDocument.Read(mapping, origin);
                if (guid.Length != 0 && !(server && type is ("Shader" or "Material" or "ColorTexture")))
                {
                    Include(guid, type, origin);
                }
                return;
            }
            foreach (var (key, value) in mapping.Children)
            {
                IncludeProperties(value, $"{origin}.{(key as YamlScalarNode)?.Value}", depth + 1);
            }
        }

        void Include(string guid, string type, string referencedBy)
        {
            cancellationToken.ThrowIfCancellationRequested();
            if (!m_assets.TryGetValue(guid, out var asset))
            {
                throw new InvalidDataException($"{referencedBy} references missing {type} asset '{guid}'.");
            }
            if (asset.Type != type)
            {
                throw new InvalidDataException($"{referencedBy} references '{guid}' as {type}, but '{asset.Source}' is {asset.Type}.");
            }
            if (!included.Add(guid))
            {
                return;
            }

            pending.Enqueue((asset, guid, referencedBy));
        }

        void IncludeDependencies(Asset asset, string guid, string referencedBy)
        {
            var type = asset.Type;
            var origin = $"{referencedBy} -> '{asset.Source}'";
            files.Add(asset.Output);
            files.Add(asset.Output + ".meta");
            if (type == "Shader")
            {
                files.Add(Path.Combine(executableDirectory, "Shaders", guid + ".bin"));
            }
            else if (type == "Material")
            {
                var material = ReadMapping(asset.Source, 64 * 1024);
                Include(ReadScalar(material, "shader") ?? "", "Shader", origin);
                if (ReadField(material, "baseColorTexture") is not null)
                {
                    Include(ReadScalar(material, "baseColorTexture") ?? "", "ColorTexture", origin);
                }
            }
            else if (type is "SkeletalMesh" or "AnimationClip")
            {
                Include(ReadSkeletonReference(asset), "Skeleton", origin);
            }
            else if (type == "DataAsset")
            {
                var document = ReadMapping(asset.Source, 1024 * 1024);
                if (document.Children.Count != 3 || ReadScalar(document, "version") != "1" ||
                    string.IsNullOrEmpty(ReadScalar(document, "schema")) ||
                    ReadField(document, "properties") is not YamlMappingNode properties)
                {
                    throw new InvalidDataException($"Expected a version 1 DataAsset with schema and properties at {origin}.");
                }
                IncludeProperties(properties, origin + ".properties");
            }
            else if (type == "Scene")
            {
                var scene = ReadMapping(asset.Source, 32 * 1024 * 1024);
                var actorIndex = 0;
                foreach (var actor in ReadSequence(scene, "actors", asset.Source))
                {
                    var actorOrigin = $"{origin}:actors[{actorIndex++}]";
                    IncludeProperties(ReadField(actor, "properties"), actorOrigin + ".properties");
                    if (m_isMobile && ReadField(actor, "script") is not null)
                    {
                        throw new InvalidDataException($"Mobile players cannot load Script Actors in '{asset.Source}'.");
                    }
                    var componentIndex = 0;
                    foreach (var component in ReadSequence(actor, "components", asset.Source))
                    {
                        var componentType = ReadScalar(component, "type");
                        var componentOrigin = $"{actorOrigin}.components[{componentIndex++}] ({componentType})";
                        IncludeProperties(ReadField(component, "properties"), componentOrigin + ".properties");
                        if (componentType is not ("StaticMesh" or "SkeletalMesh"))
                        {
                            continue;
                        }
                        if (ReadField(component, "settings") is not YamlMappingNode settings)
                        {
                            throw new InvalidDataException($"Expected {componentType} settings in '{asset.Source}'.");
                        }
                        if (ReadScalar(settings, "mesh") is not "null")
                        {
                            Include(ReadScalar(settings, "mesh") ?? "", componentType, componentOrigin);
                        }
                        if (!server && ReadField(settings, "material") is not null && ReadScalar(settings, "material") is not "null")
                        {
                            Include(ReadScalar(settings, "material") ?? "", "Material", componentOrigin);
                        }
                        if (componentType == "SkeletalMesh" && ReadField(settings, "clip") is not null &&
                            ReadScalar(settings, "clip") is not "null")
                        {
                            Include(ReadScalar(settings, "clip") ?? "", "AnimationClip", componentOrigin);
                        }
                    }
                }
            }
        }

        foreach (var guid in m_scenes)
        {
            Include(guid, "Scene", "Build Settings");
        }
        for (var index = 0; index < m_additionalAssets.Length; ++index)
        {
            var (type, guid) = m_additionalAssets[index];
            var origin = $"{m_additionalAssetOrigin}[{index}]";
            if (server && type is ("Shader" or "Material" or "ColorTexture"))
            {
                throw new InvalidDataException($"{origin} selects {type} asset '{guid}', which is excluded from Server packages.");
            }
            Include(guid, type, origin);
        }
        foreach (var guid in m_runtimeAssetGuids.Order(StringComparer.Ordinal))
        {
            var asset = m_assets[guid];
            Include(guid, asset.Type, "RuntimeAssets");
        }
        while (pending.TryDequeue(out var item))
        {
            cancellationToken.ThrowIfCancellationRequested();
            IncludeDependencies(item.Asset, item.Guid, item.Origin);
        }
        return files;
    }

    private static string ReadSkeletonReference(Asset asset)
    {
        using var reader = new BinaryReader(File.OpenRead(asset.Source));
        var magic = asset.Type == "SkeletalMesh" ? "LIBESKIN"u8 : "LIBEANIM"u8;
        if (!reader.ReadBytes(magic.Length).AsSpan().SequenceEqual(magic) || reader.ReadUInt32() != 1)
        {
            throw new InvalidDataException($"Invalid {asset.Type} header in '{asset.Source}'.");
        }
        var nameSize = reader.ReadUInt32();
        if (nameSize > 64 * 1024 || nameSize > reader.BaseStream.Length - reader.BaseStream.Position)
        {
            throw new InvalidDataException($"Invalid {asset.Type} name size in '{asset.Source}'.");
        }
        reader.BaseStream.Seek(nameSize, SeekOrigin.Current);
        var size = reader.ReadUInt32();
        var guid = size == 36 ? Encoding.ASCII.GetString(reader.ReadBytes(36)) : "";
        if (!IsGuid(guid))
        {
            throw new InvalidDataException($"Invalid skeleton GUID in '{asset.Source}'.");
        }
        return guid;
    }

    private static IEnumerable<YamlMappingNode> ReadSequence(YamlMappingNode mapping, string key, string path)
    {
        if (ReadField(mapping, key) is not YamlSequenceNode sequence)
        {
            throw new InvalidDataException($"Expected a '{key}' sequence in '{path}'.");
        }
        foreach (var node in sequence.Children)
        {
            yield return node as YamlMappingNode ?? throw new InvalidDataException($"Expected a '{key}' entry in '{path}'.");
        }
    }

    public void RemoveObsoleteAssets()
    {
        if (!Directory.Exists(directory))
        {
            return;
        }
        foreach (var path in Directory.EnumerateFiles(directory, "*", AssetEnumeration))
        {
            if (!m_outputs.Contains(path) &&
                (path.EndsWith(".libeasset", StringComparison.OrdinalIgnoreCase) ||
                    path.EndsWith(".libeasset.meta", StringComparison.OrdinalIgnoreCase)))
            {
                File.Delete(path);
            }
        }
    }

    private static (string[] Scenes, (string Type, string Guid)[] AdditionalAssets) ReadBuildSettings(string path, string target)
    {
        var settings = ReadMapping(path, 1024 * 1024);
        var version = ReadScalar(settings, "version");
        var profiles = ReadField(settings, "additionalAssets");
        if (!(version == "1" && settings.Children.Count == 2 ||
            version == "2" && settings.Children.Count == 3 && profiles is YamlMappingNode) ||
            ReadField(settings, "scenes") is not YamlSequenceNode sequence || sequence.Children.Count > 4096)
        {
            throw new InvalidDataException($"Expected version 1 or 2 and a bounded scene list in '{path}'.");
        }
        var scenes = sequence.Children.Select(node => (node as YamlScalarNode)?.Value ?? "").ToArray();
        if (scenes.Any(guid => !IsGuid(guid)) || scenes.Distinct(StringComparer.Ordinal).Count() != scenes.Length)
        {
            throw new InvalidDataException($"Expected unique scene GUIDs in '{path}'.");
        }
        (string Type, string Guid)[] selected = [];
        if (profiles is YamlMappingNode mapping)
        {
            foreach (var (key, value) in mapping.Children)
            {
                if (key is not YamlScalarNode { Value: { Length: > 0 } name } ||
                    value is not YamlSequenceNode list || list.Children.Count > 4096)
                {
                    throw new InvalidDataException($"Expected a bounded asset list for each target in '{path}':additionalAssets.");
                }

                var refs = new List<(string Type, string Guid)>(list.Children.Count);
                var seen = new HashSet<string>(StringComparer.Ordinal);
                foreach (var node in list.Children)
                {
                    var origin = $"'{path}':additionalAssets.{name}[{refs.Count}]";
                    var reference = AssetReferenceDocument.Read(node, origin);
                    if (reference.Type == "Scene" || reference.Guid.Length == 0 || !seen.Add(reference.Guid))
                    {
                        throw new InvalidDataException($"Expected a unique, nonempty, non-scene asset reference at {origin}.");
                    }
                    refs.Add(reference);
                }

                if (name == target)
                {
                    selected = refs.ToArray();
                }
            }
        }
        return (scenes, selected);
    }

    private static YamlMappingNode ReadMapping(string path, long maxBytes)
    {
        if (!File.Exists(path) || (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
        {
            throw new InvalidDataException($"Expected a regular file at '{path}'.");
        }
        using var file = File.OpenRead(path);
        if (file.Length is 0 || file.Length > maxBytes)
        {
            throw new InvalidDataException($"Unexpected YAML file size at '{path}'.");
        }
        using var reader = new StreamReader(file);
        var yaml = new YamlStream();
        try
        {
            yaml.Load(reader);
        }
        catch (YamlDotNet.Core.YamlException error)
        {
            throw new InvalidDataException($"Invalid YAML in '{path}': {error.Message}", error);
        }
        return yaml.Documents.Count == 1 && yaml.Documents[0].RootNode is YamlMappingNode mapping
            ? mapping : throw new InvalidDataException($"Expected a single YAML mapping in '{path}'.");
    }

    private static YamlNode? ReadField(YamlMappingNode mapping, string key) =>
        mapping.Children.TryGetValue(new YamlScalarNode(key), out var node) ? node : null;

    private static string? ReadScalar(YamlMappingNode mapping, string key) =>
        (ReadField(mapping, key) as YamlScalarNode)?.Value;

    private static bool IsGuid(string? value) =>
        Guid.TryParseExact(value, "D", out var guid) && guid != Guid.Empty && guid.ToString("D") == value;
}
