using System.Collections.Immutable;
using System.Text.Json.Serialization;
using BuildTool.Rules;

namespace BuildTool.ProjectModel;

internal sealed record TargetDefinition(int SchemaVersion, string Name, TargetOutputKind OutputKind, string EntryModule,
    string? ScriptEntryPoint = null, ImmutableArray<string> AdditionalModules = default, string? StartupModule = null,
    string? NativeGameModule = null, TargetType Type = TargetType.Default, string? ManagedGameModule = null)
{
    [JsonIgnore]
    public string FilePath
    {
        get;
        init;
    } = string.Empty;

    public static TargetDefinition Load(string path)
    {
        if (!path.EndsWith(".Target.json", StringComparison.Ordinal))
        {
            throw new InvalidOperationException($"Expected a *.Target.json definition: {path}");
        }

        var target = DefinitionJson.Read<TargetDefinition>(path);
        if (target.SchemaVersion != 1)
        {
            throw new InvalidOperationException($"Unsupported target schemaVersion: {target.SchemaVersion} in {path}.");
        }

        if (target.Type == TargetType.Server && target.OutputKind != TargetOutputKind.Executable)
        {
            throw new InvalidOperationException($"A Server target requires outputKind Executable: {path}");
        }

        Manifest.ValidateName(target.Name);
        Manifest.ValidateName(target.EntryModule);
        if (target.StartupModule is { } startupModule)
        {
            Manifest.ValidateName(startupModule);
        }
        var additionalModules = target.AdditionalModules.IsDefault ? [] : target.AdditionalModules;
        foreach (var module in additionalModules)
        {
            Manifest.ValidateName(module);
        }
        if (target.NativeGameModule is { } nativeGameModule)
        {
            Manifest.ValidateName(nativeGameModule);
            if (!additionalModules.Contains(nativeGameModule, StringComparer.OrdinalIgnoreCase))
            {
                throw new InvalidOperationException($"nativeGameModule must be listed in additionalModules: {path}");
            }
        }
        if (target.ManagedGameModule is { } managedGameModule)
        {
            Manifest.ValidateName(managedGameModule);
            if (!additionalModules.Contains(managedGameModule, StringComparer.OrdinalIgnoreCase) ||
                managedGameModule.Equals(target.NativeGameModule, StringComparison.OrdinalIgnoreCase))
            {
                throw new InvalidOperationException($"managedGameModule must be a separate module listed in additionalModules: {path}");
            }
        }
        if (!additionalModules.IsEmpty &&
            (target.OutputKind == TargetOutputKind.StaticLibrary ||
                additionalModules.Append(target.EntryModule).Distinct(StringComparer.OrdinalIgnoreCase).Count() != additionalModules.Length + 1))
        {
            throw new InvalidOperationException($"additionalModules requires an executable target and distinct module IDs other than entryModule: {path}");
        }
        if (target.ScriptEntryPoint is not null && (target.OutputKind == TargetOutputKind.StaticLibrary ||
            !System.Text.RegularExpressions.Regex.IsMatch(target.ScriptEntryPoint, @"\A[A-Za-z_][A-Za-z0-9_]*(\.[A-Za-z_][A-Za-z0-9_]*)*\z")))
        {
            throw new InvalidOperationException($"scriptEntryPoint requires an executable target and a qualified C# type name: {path}");
        }
        return target with
        {
            FilePath = path,
            AdditionalModules = additionalModules,
        };
    }
}
