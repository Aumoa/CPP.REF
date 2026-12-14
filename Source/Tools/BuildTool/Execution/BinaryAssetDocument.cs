using System.Globalization;
using System.Text;
using libe;
using YamlDotNet.RepresentationModel;

namespace BuildTool.Execution;

internal static class BinaryAssetDocument
{
    internal const string SceneWire = "scene/2;actors[script:string;properties:LRA2;components[tag:u8;properties:LRA2;mesh:string;material:string]]";
    internal const string ScriptSceneWire = "scene/3;actors[script:string;properties:LRA2;components[tag:u8;properties:LRA2;mesh:string;material:string];scriptProperties:optional-LRA2]";
    internal const string SkeletalSceneWire = "scene/4;actors[script:string;properties:LRA2;components[tag:u8;properties:LRA2;mesh:string;material:string;tag5:clip:string];scriptProperties:optional-LRA2]";
    internal const string HierarchySceneWire = "scene/5;actors[parent:u32;script:string;properties:LRA2;components[tag:u8;properties:LRA2;mesh:string;material:string;tag5:clip:string];scriptProperties:optional-LRA2]";
    internal const string NativeActorSceneWire = "scene/7;actors[parent:u32;script:string;module:string;type:string;properties:LRA2;components[tag:u8;tag255:{module:string;type:string;properties:LRA2};legacy:{properties:LRA2;mesh:string;material:string;tag5:clip:string}];scriptProperties:optional-LRA2]";
    internal const string ReflectedSceneWire = "scene/6;actors[parent:u32;script:string;properties:LRA2;components[tag:u8;tag255:{module:string;type:string;properties:LRA2};legacy:{properties:LRA2;mesh:string;material:string;tag5:clip:string}];scriptProperties:optional-LRA2]";
    private const byte ReflectedComponentTag = 255;
    internal const string MaterialWire = "material/2;shader:string;layout:u64;values:2x4xf32;roughness:f32;metallic:f32;tint:bool+3xf32";
    internal const string TexturedMaterialWire = "material/3;shader:string;layout:u64;values:2x4xf32;roughness:f32;metallic:f32;tint:bool+3xf32;baseColorTexture:string";
    internal const string VariableMaterialWire = "material/4;shader:string;layout:u64;count:u32;values:countx4xf32;roughness:f32;metallic:f32;tint:bool+3xf32;baseColorTexture:string";

    public static ulong Hash(string text)
    {
        var hash = 14695981039346656037UL;
        foreach (var value in Encoding.UTF8.GetBytes(text))
        {
            hash = unchecked((hash ^ value) * 1099511628211UL);
        }
        return hash;
    }

    private static YamlNode? Find(YamlNode node, string key) => node is YamlMappingNode mapping &&
        mapping.Children.TryGetValue(new YamlScalarNode(key), out var value) ? value : null;
    private static YamlNode Required(YamlNode node, string key) => Find(node, key) ??
        throw new InvalidDataException($"Missing serialized field '{key}'. Save the asset in the editor to materialize defaults before packaging.");
    private static string Text(YamlNode node) => (node as YamlScalarNode)?.Value ?? throw new InvalidDataException("Expected a scalar.");
    private static YamlMappingNode Map(params (string Key, YamlNode Value)[] fields) =>
        new(fields.Select(field => new KeyValuePair<YamlNode, YamlNode>(new YamlScalarNode(field.Key), field.Value)));
    private static YamlNode Scalar(string value) => new YamlScalarNode(value);
    private static YamlNode Vector(YamlNode sequence) => new YamlMappingNode(
        ((YamlSequenceNode)sequence).Children.Select((value, index) => new KeyValuePair<YamlNode, YamlNode>(Scalar(index.ToString(CultureInfo.InvariantCulture)), value)));

    private static uint[] ReadSceneParents(IList<YamlNode> actors, bool hasHierarchy)
    {
        var parents = new uint[actors.Count];
        var children = new int[actors.Count];
        for (var index = 0; index < actors.Count; ++index)
        {
            var parent = Find(actors[index], "parent");
            if (parent is null)
            {
                parents[index] = uint.MaxValue;
                continue;
            }
            if (!hasHierarchy || !uint.TryParse(Text(parent), NumberStyles.None, CultureInfo.InvariantCulture, out var parentIndex) ||
                parentIndex >= actors.Count)
            {
                throw new InvalidDataException("Scene parent must be a valid zero-based actor index in a scene that supports hierarchy.");
            }
            parents[index] = parentIndex;
            ++children[parentIndex];
        }

        var leaves = new Queue<int>();
        for (var index = 0; index < actors.Count; ++index)
        {
            if (children[index] == 0)
            {
                leaves.Enqueue(index);
            }
        }
        var visited = 0;
        while (leaves.TryDequeue(out var leaf))
        {
            ++visited;
            var parent = parents[leaf];
            if (parent != uint.MaxValue && --children[parent] == 0)
            {
                leaves.Enqueue((int)parent);
            }
        }
        if (visited != actors.Count)
        {
            throw new InvalidDataException("Scene actor hierarchy contains a cycle.");
        }
        return parents;
    }

    private static string StringValue(YamlNode node)
    {
        if (node is YamlScalarNode)
        {
            return Text(node);
        }
        var hex = Text(Required(node, "$utf16"));
        if (hex.Length % 4 != 0)
        {
            throw new InvalidDataException("Invalid UTF-16 code units.");
        }
        return new string(Enumerable.Range(0, hex.Length / 4).Select(index =>
            (char)ushort.Parse(hex.AsSpan(index * 4, 4), NumberStyles.HexNumber, CultureInfo.InvariantCulture)).ToArray());
    }

    private static void WriteString(BinaryWriter writer, string text)
    {
        ArchiveLayout.WriteString(writer, text);
    }

    private static void WriteValues(BinaryWriter writer, ArchiveLayout schema, YamlNode value)
    {
        if (schema.Name is AssetReferenceDocument.SchemaName or AssetReferenceDocument.SharedSchemaName)
        {
            var (type, guid) = AssetReferenceDocument.Read(value, "a cooked property");
            if (type != schema.Fields[0].Value.Name)
            {
                throw new InvalidDataException($"Asset reference type '{type}' does not match '{schema.Fields[0].Value.Name}'.");
            }
            WriteString(writer, type);
            WriteString(writer, guid);
            return;
        }
        if (schema.Kind == 5)
        {
            if (value is not YamlMappingNode)
            {
                throw new InvalidDataException("Expected a structured value.");
            }
            foreach (var field in schema.Fields)
            {
                var previous = field.FormerlySerializedAs is { } former ? Find(value, former) : null;
                if (previous is not null && Find(value, field.Key) is not null)
                {
                    throw new InvalidDataException($"Both current and former names supplied for '{field.Key}'.");
                }
                WriteValues(writer, field.Value, previous ?? Required(value, field.Key));
            }
            return;
        }
        if (schema.Kind == 4)
        {
            WriteString(writer, StringValue(value));
            return;
        }
        var text = Text(value);
        if (schema.Kind == 3)
        {
            writer.Write(text switch
            {
                "true" => (byte)1,
                "false" => (byte)0,
                _ => throw new InvalidDataException("Invalid boolean."),
            });
        }
        else if (schema.Kind == 2)
        {
            if (schema.Width == 4)
            {
                writer.Write(float.Parse(text, CultureInfo.InvariantCulture));
            }
            else
            {
                writer.Write(double.Parse(text, CultureInfo.InvariantCulture));
            }
        }
        else
        {
            ulong bits;
            if (schema.Kind == 1)
            {
                var signed = long.Parse(text, CultureInfo.InvariantCulture);
                if (schema.Width < 8 && (signed < -(1L << (schema.Width * 8 - 1)) || signed >= (1L << (schema.Width * 8 - 1))))
                {
                    throw new InvalidDataException("Signed value is outside the declared width.");
                }
                bits = unchecked((ulong)signed);
            }
            else
            {
                bits = ulong.Parse(text, CultureInfo.InvariantCulture);
                if (schema.Width < 8 && bits >= (1UL << (schema.Width * 8)))
                {
                    throw new InvalidDataException("Unsigned value is outside the declared width.");
                }
            }
            for (var index = 0; index < schema.Width; ++index)
            {
                writer.Write((byte)(bits >> (index * 8)));
            }
        }
    }

    private static void WriteObject(BinaryWriter writer, ArchiveLayout schema, YamlNode properties)
    {
        using var data = new MemoryStream();
        using (var payload = new BinaryWriter(data, Encoding.UTF8, leaveOpen: true))
        {
            payload.Write("LRA2"u8);
            payload.Write(schema.Identity);
            WriteValues(payload, schema, properties);
        }
        writer.Write(checked((uint)data.Length));
        writer.Write(data.GetBuffer().AsSpan(0, checked((int)data.Length)));
    }

    private static YamlNode LegacyActor(YamlNode actor)
    {
        var rotation = ((YamlSequenceNode)Required(actor, "rotation")).Children;
        return Map(("libe::Actor", Map(("m_name", Required(actor, "name")), ("m_isActive", Required(actor, "active")),
            ("m_isTickEnabled", Required(actor, "tick")), ("m_transform", Map(("Position", Vector(Required(actor, "position"))),
                ("Rotation", Map(("Imaginary", Vector(new YamlSequenceNode(rotation.Take(3)))), ("W", rotation[3]))),
                ("Scale", Vector(Required(actor, "scale"))))))));
    }

    private static YamlNode LegacyComponent(YamlNode component, string type)
    {
        var result = Map(("libe::Component", Map(("m_isTickEnabled", Required(component, "tick")))));
        var settings = Required(component, "settings");
        if (type == "Camera")
        {
            var camera = Map(("Projection", Scalar(Text(Required(settings, "projection")) switch
            {
                "Perspective" => "0",
                "Orthographic" => "1",
                _ => throw new InvalidDataException("Unknown camera projection."),
            })), ("VerticalFovRadians", Required(settings, "fov")), ("OrthographicHeight", Required(settings, "height")),
                ("NearPlane", Required(settings, "near")), ("FarPlane", Required(settings, "far")));
            result.Add("libe::CameraComponent", Map(("m_camera", camera)));
        }
        else if (type == "DirectionalLight")
        {
            result.Add("libe::DirectionalLightComponent", Map(("m_color", Vector(Required(settings, "color"))),
                ("m_intensity", Required(settings, "intensity"))));
        }
        return result;
    }

    public static byte[] Compile(string source, string type, ArchiveSchemaCatalog schemas,
        Func<string, byte[]>? shaderData = null, IReadOnlyDictionary<string, ArchiveLayout>? managedSchemas = null)
    {
        if (new FileInfo(source).Length > 32 * 1024 * 1024)
        {
            throw new InvalidDataException("Asset source exceeds the size limit.");
        }
        var yaml = new YamlStream();
        using (var reader = new StreamReader(source, new UTF8Encoding(false, true)))
        {
            yaml.Load(reader);
        }
        if (yaml.Documents.Count != 1)
        {
            throw new InvalidDataException("Expected one asset document.");
        }
        var root = yaml.Documents[0].RootNode;
        void Validate(YamlNode node, int depth)
        {
            if (depth == 32 || !node.Anchor.IsEmpty || !node.Tag.IsEmpty)
            {
                throw new InvalidDataException("Unsupported asset nesting, anchor or tag.");
            }
            if (node is YamlMappingNode mapping)
            {
                foreach (var (key, value) in mapping.Children)
                {
                    if (key is not YamlScalarNode)
                    {
                        throw new InvalidDataException("Asset keys must be scalar.");
                    }
                    Validate(value, depth + 1);
                }
            }
            if (node is YamlSequenceNode sequence)
            {
                foreach (var child in sequence.Children)
                {
                    Validate(child, depth + 1);
                }
            }
        }
        Validate(root, 0);
        using var output = new MemoryStream();
        using var writer = new BinaryWriter(output, Encoding.UTF8, leaveOpen: true);
        if (type == "Scene")
        {
            var version = Text(Required(root, "version"));
            if (version is not ("1" or "2" or "3" or "4" or "5" or "6"))
            {
                throw new InvalidDataException("Unsupported scene version.");
            }
            var actors = ((YamlSequenceNode)Required(root, "actors")).Children;
            var hasNativeActors = version == "6";
            var hasReflectedComponents = hasNativeActors || version == "5";
            var hasHierarchy = hasReflectedComponents || version == "4";
            var parents = ReadSceneParents(actors, hasHierarchy);
            var hasSkeletalMeshes = actors.SelectMany(actor => ((YamlSequenceNode)Required(actor, "components")).Children)
                .Any(component => Text(Required(component, "type")) == "SkeletalMesh");
            var hasScriptPayloads = version == "3" || hasHierarchy;
            writer.Write(hasNativeActors ? "LSC7"u8 : hasReflectedComponents ? "LSC6"u8 : hasHierarchy ? "LSC5"u8 :
                hasSkeletalMeshes ? "LSC4"u8 : hasScriptPayloads ? "LSC3"u8 : "LSC2"u8);
            writer.Write(Hash(hasNativeActors ? NativeActorSceneWire : hasReflectedComponents ? ReflectedSceneWire : hasHierarchy ? HierarchySceneWire : hasSkeletalMeshes ? SkeletalSceneWire :
                hasScriptPayloads ? ScriptSceneWire : SceneWire));
            writer.Write((uint)actors.Count);
            for (var index = 0; index < actors.Count; ++index)
            {
                var actor = actors[index];
                if (hasHierarchy)
                {
                    writer.Write(parents[index]);
                }
                var script = Find(actor, "script") is { } scriptName ? StringValue(scriptName) : "";
                WriteString(writer, script);
                var module = Find(actor, "module") is { } actorModule ? Text(actorModule) : "";
                var name = Find(actor, "type") is { } actorName ? Text(actorName) : "";
                var isNative = Find(actor, "module") is not null || Find(actor, "type") is not null;
                if (isNative && (!hasNativeActors || module.Length == 0 || name.Length == 0 ||
                    Find(actor, "script") is not null || Find(actor, "scriptProperties") is not null))
                {
                    throw new InvalidDataException($"Invalid reflected Actor record in scene '{source}'.");
                }
                if (hasNativeActors)
                {
                    WriteString(writer, module);
                    WriteString(writer, name);
                }
                var actorSchema = isNative ? schemas.ResolveSceneActor(module, name, source) : schemas.Resolve("libe::Actor");
                WriteObject(writer, actorSchema, isNative ? Required(actor, "properties") :
                    Find(actor, "properties") ?? LegacyActor(actor));
                var components = ((YamlSequenceNode)Required(actor, "components")).Children;
                writer.Write((uint)components.Count);
                foreach (var component in components)
                {
                    var componentType = Text(Required(component, "type"));
                    if (Find(component, "module") is { } moduleNode)
                    {
                        if (!hasReflectedComponents || component is not YamlMappingNode { Children.Count: 3 })
                        {
                            throw new InvalidDataException($"Invalid reflected component record for '{componentType}' in scene '{source}'.");
                        }

                        var componentModule = Text(moduleNode);
                        var schema = schemas.ResolveSceneComponent(componentModule, componentType, source);
                        writer.Write(ReflectedComponentTag);
                        WriteString(writer, componentModule);
                        WriteString(writer, componentType);
                        WriteObject(writer, schema, Required(component, "properties"));
                        continue;
                    }
                    var (tag, nativeType) = componentType switch
                    {
                        "Camera" => ((byte)0, "CameraComponent"),
                        "DirectionalLight" => ((byte)1, "DirectionalLightComponent"),
                        "Movement" => ((byte)2, "MovementComponent"),
                        "StaticMesh" => ((byte)4, "StaticMeshComponent"),
                        "SkeletalMesh" => ((byte)5, "SkeletalMeshComponent"),
                        _ => throw new InvalidDataException($"Unknown component {componentType}"),
                    };
                    writer.Write(tag);
                    WriteObject(writer, schemas.Resolve("libe::" + nativeType), Find(component, "properties") ?? LegacyComponent(component, componentType));
                    var settings = Required(component, "settings");
                    string Reference(string key) => Find(settings, key) is { } node && Text(node) != "null" ? Text(node) : "";
                    WriteString(writer, Reference("mesh"));
                    WriteString(writer, Reference("material"));
                    if (tag == 5)
                    {
                        WriteString(writer, Reference("clip"));
                    }
                }

                if (Find(actor, "scriptProperties") is { } scriptProperties)
                {
                    if (!hasScriptPayloads || managedSchemas?.GetValueOrDefault(script) is not { } schema)
                    {
                        throw new InvalidDataException($"No player scene schema for Script Actor '{script}'.");
                    }
                    WriteObject(writer, schema, scriptProperties);
                }
                else if (hasScriptPayloads || hasSkeletalMeshes)
                {
                    writer.Write(0U);
                }
            }
        }
        else if (type == "Material")
        {
            if (Text(Required(root, "version")) != "1")
            {
                throw new InvalidDataException("Unsupported Material version.");
            }
            var texture = Find(root, "baseColorTexture");
            writer.Write("LMT4"u8);
            writer.Write(Hash(VariableMaterialWire));
            var shader = Text(Required(root, "shader"));
            WriteString(writer, shader);
            var data = shaderData?.Invoke(shader) ?? throw new InvalidDataException("Material cooking needs its compiled Shader layout.");
            using var input = new BinaryReader(new MemoryStream(data), Encoding.UTF8);
            if (input.ReadUInt32() != SurfaceShaderAsset.CompiledFormat)
            {
                throw new InvalidDataException("Invalid compiled Shader format.");
            }
            input.ReadUInt32();
            input.ReadUInt32();
            string ReadText()
            {
                var length = input.ReadInt32();
                if (length < 0 || length > 65536)
                {
                    throw new InvalidDataException("Invalid Shader text length.");
                }
                var text = input.ReadBytes(length);
                if (text.Length != length)
                {
                    throw new EndOfStreamException();
                }
                return Encoding.UTF8.GetString(text);
            }
            ReadText();
            var count = input.ReadUInt32();
            if (count > SurfaceShaderAsset.MaxProperties)
            {
                throw new InvalidDataException("Unsupported Shader property count.");
            }
            var fields = new List<ArchiveSlot>();
            var values = new float[count, 4];
            var overrides = Find(root, "properties") as YamlMappingNode;
            for (var index = 0; index < count; ++index)
            {
                var name = ReadText();
                var channels = (int)(input.ReadUInt32() & 0xffu);
                if (channels is < 1 or > 4)
                {
                    throw new InvalidDataException("Invalid Shader component count.");
                }
                var scalar = ArchiveLayout.Scalar(2, 4);
                fields.Add(new(name, channels == 1 ? scalar : ArchiveLayout.Record("", Enumerable.Range(0, channels)
                    .Select(channel => new ArchiveSlot(channel.ToString(CultureInfo.InvariantCulture), scalar)).ToArray())));
                var replacement = overrides is null ? null : Find(overrides, name);
                if (replacement is not null && channels > 1 &&
                    (replacement is not YamlSequenceNode vector || vector.Children.Count != channels))
                {
                    throw new InvalidDataException($"Expected {channels} components for Material property '{name}'.");
                }
                for (var channel = 0; channel < channels; ++channel)
                {
                    values[index, channel] = input.ReadSingle();
                    if (replacement is not null)
                    {
                        values[index, channel] = float.Parse(Text(channels == 1 ? replacement : ((YamlSequenceNode)replacement).Children[channel]), CultureInfo.InvariantCulture);
                    }
                }
            }
            if (overrides is not null && overrides.Children.Keys.Any(key => fields.All(field => field.Key != Text(key))))
            {
                throw new InvalidDataException("Unknown Material property.");
            }
            writer.Write(ArchiveLayout.Record("libe::SurfaceParameters", fields.ToArray()).Identity);
            writer.Write(count);
            foreach (var value in values)
            {
                writer.Write(value);
            }
            writer.Write(Find(root, "roughness") is { } roughness ? float.Parse(Text(roughness), CultureInfo.InvariantCulture) : 1.0f);
            writer.Write(Find(root, "metallic") is { } metallic ? float.Parse(Text(metallic), CultureInfo.InvariantCulture) : 0.0f);
            var tint = Find(root, "reflectionTint") as YamlSequenceNode;
            writer.Write(tint is not null);
            for (var index = 0; index < 3; ++index)
            {
                writer.Write(tint is null ? 1.0f : float.Parse(Text(tint.Children[index]), CultureInfo.InvariantCulture));
            }
            WriteString(writer, texture is null ? "" : Text(texture));
        }
        else
        {
            throw new InvalidDataException("Unsupported cooked asset type.");
        }
        if (output.Length > 32 * 1024 * 1024)
        {
            throw new InvalidDataException("Cooked asset exceeds the size limit.");
        }
        return output.ToArray();
    }
}
