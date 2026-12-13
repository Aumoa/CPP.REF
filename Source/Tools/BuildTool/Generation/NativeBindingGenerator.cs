using System.Collections.Immutable;
using System.Security.Cryptography;
using System.Text;
using BuildTool.ProjectModel;
using BuildTool.Rules;

namespace BuildTool.Generation;

internal static class NativeBindingGenerator
{
    public static Dictionary<string, ImmutableArray<string>> Generate(EvaluatedProject project,
        EvaluatedConfiguration configuration, IEnumerable<EvaluatedModule> selected)
    {
        var pairs = ManagedProjectModel.Create(project, configuration);
        var entryPair = pairs.SingleOrDefault(pair => pair.Module.Id.Equals(project.Target.EntryModule, StringComparison.OrdinalIgnoreCase));
        if (project.Target.ScriptEntryPoint is not null &&
            (entryPair is null || !configuration.Modules.ContainsKey("libe.ManagedHost")))
        {
            throw new InvalidOperationException("scriptEntryPoint requires an entry Script pair and a dependency on libe.ManagedHost.");
        }
        var selectedIds = selected.Select(module => module.Id).ToHashSet(StringComparer.OrdinalIgnoreCase);
        var result = new Dictionary<string, ImmutableArray<string>>(StringComparer.OrdinalIgnoreCase);
        var functions = new List<string>();
        string DirectoryFor(string module) => Path.Combine(project.Root, "Artifacts", "Generated", "Bindings",
            project.Target.Name, project.Platform, project.Architecture, configuration.Name.ToString(), "Native", module);
        foreach (var pair in pairs)
        {
            var valueOutputs = new HashSet<string>(StringComparer.Ordinal);
            foreach (var structure in pair.Structs)
            {
                valueOutputs.Add(structure.Conversion.NativeHeader);
                Write(structure.Conversion.NativeHeader, HeaderTool.StructBindingGenerator.GenerateNative(structure));
            }
            foreach (var enumeration in pair.Enums)
            {
                valueOutputs.Add(enumeration.Conversion.NativeHeader);
                Write(enumeration.Conversion.NativeHeader, HeaderTool.EnumBindingGenerator.GenerateNative(enumeration));
            }
            var nativeDirectory = DirectoryFor(pair.Module.Id);
            if (Directory.Exists(nativeDirectory))
            {
                var valueHeaders = Directory.EnumerateFiles(nativeDirectory, "LibeStruct_*.generated.h")
                    .Concat(Directory.EnumerateFiles(nativeDirectory, "LibeEnum_*.generated.h"));
                foreach (var stale in valueHeaders)
                {
                    if (!valueOutputs.Contains(stale.Replace('\\', '/')))
                    {
                        File.Delete(stale);
                    }
                }
            }
            var path = Path.Combine(DirectoryFor(pair.Module.Id), "ObjectFactories.gen.cpp");
            var manual = pair.Module.Definition.BindingMappings.Where(mapping => mapping.IsObject).Select(mapping =>
                new HeaderTool.ManagedClassDefinition(string.Concat(mapping.NativeType.Where(character => !char.IsWhiteSpace(character))).TrimStart(':'),
                    mapping.ManagedType.Replace("global::", ""), null, false,
                    true, mapping.NativeHeader)
                {
                    ManagedAssembly = pairs.Single(provider => provider.Module.Id.Equals(mapping.ProviderModule, StringComparison.OrdinalIgnoreCase)).AssemblyName,
                }).ToArray();
            if (!pair.Classes.Any(type => type.HasObjectBinding) && manual.Length == 0)
            {
                if (File.Exists(path))
                {
                    File.Delete(path);
                }
                continue;
            }
            var name = "GetFactories_" + Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(pair.Module.Id)))[..16];
            functions.Add(name);
            if (selectedIds.Contains(pair.Module.Id))
            {
                Write(path, HeaderTool.ObjectBindingGenerator.GenerateFactories(pair.Classes, pair.Module.Directory, name,
                    pair.Module.PublicIncludes.Concat(pair.Module.PrivateIncludes).ToArray(), manual));
                result[pair.Module.Id] = [path];
            }
        }
        var targetPath = Path.Combine(DirectoryFor(project.Target.EntryModule), "TargetObjectBindings.gen.cpp");
        var reflectedModules = configuration.Modules.Values.Where(module => !configuration.IsNativeGameModule(module.Id) &&
            module.Definition.GenerateReflection &&
            (!module.ReflectedTypes.IsEmpty || module.Id == "libe.CoreObject")).Select(module => module.Id).ToArray();
        var usesManagedLaunch = configuration.Modules.ContainsKey("libe.Launch") &&
            configuration.Modules.ContainsKey("libe.ManagedHost");
        var needsTargetCatalog = functions.Count > 0 || reflectedModules.Length > 0 ||
            project.Target.ScriptEntryPoint is not null || usesManagedLaunch;
        if (needsTargetCatalog && selectedIds.Contains(project.Target.EntryModule))
        {
            Write(targetPath, HeaderTool.ObjectBindingGenerator.GenerateTarget(functions, reflectedModules,
                includeBindings: !project.IsMobile));
            result[project.Target.EntryModule] = result.GetValueOrDefault(project.Target.EntryModule, []).Add(targetPath);
        }
        else if (!needsTargetCatalog && selectedIds.Contains(project.Target.EntryModule))
        {
            if (File.Exists(targetPath))
            {
                File.Delete(targetPath);
            }
        }
        if (usesManagedLaunch && selectedIds.Contains(project.Target.EntryModule))
        {
            var path = Path.Combine(DirectoryFor(project.Target.EntryModule), "TargetManagedApplication.gen.cpp");
            var assembly = project.Target.ScriptEntryPoint is not null ? "\"" + entryPair!.AssemblyName + "\"" : "nullptr";
            Write(path, $$"""
                // <auto-generated/>
                #include "ManagedHost.h"

                namespace libe
                {
                    ManagedApplicationDesc GetManagedApplicationDesc() noexcept
                    {
                        return ManagedApplicationDesc
                        {
                            .AssemblyName = {{assembly}},
                        };
                    }
                }
                """ + "\n");
            result[project.Target.EntryModule] = result.GetValueOrDefault(project.Target.EntryModule, []).Add(path);
        }
        return result;
    }

    private static void Write(string path, string content)
    {
        System.IO.Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        if (!File.Exists(path) || File.ReadAllText(path) != content)
        {
            File.WriteAllText(path, content, new UTF8Encoding(false));
        }
    }
}
