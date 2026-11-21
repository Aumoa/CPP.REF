using System.Collections.Immutable;
using System.Runtime.InteropServices;
using Microsoft.CodeAnalysis;

namespace BuildTool.Execution;

internal sealed record ManagedFramework(string[] Paths)
{
    private readonly Lazy<ImmutableArray<MetadataReference>> m_references = new(() =>
        Paths.Select(path => (MetadataReference)MetadataReference.CreateFromFile(path)).ToImmutableArray());

    public ImmutableArray<MetadataReference> References => m_references.Value;

    public static ManagedFramework Discover(string? dotnetRoot = null)
    {
        // A published self-contained BuildTool has no shared-runtime root. Locate installed targeting packs
        // independently; no child host/SDK process is required, including when launched from WSL scripts.
        var roots = dotnetRoot is not null ? new[]
        {
            dotnetRoot,
        } : new[]
        {
            Path.GetFullPath(Path.Combine(RuntimeEnvironment.GetRuntimeDirectory(), "..", "..", "..")),
            Environment.GetEnvironmentVariable("DOTNET_ROOT"),
            Environment.GetEnvironmentVariable("DOTNET_ROOT_X64"),
            Environment.GetEnvironmentVariable("DOTNET_ROOT_ARM64"),
            Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), ".dotnet"),
            OperatingSystem.IsWindows() ? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "dotnet") : null,
            "/usr/share/dotnet", "/usr/lib/dotnet", "/usr/local/share/dotnet",
        };
        var searched = roots.Where(root => !string.IsNullOrWhiteSpace(root)).Select(root => Path.GetFullPath(root!))
            .Distinct(StringComparer.Ordinal).Select(root => Path.Combine(root, "packs", "Microsoft.NETCore.App.Ref")).ToArray();
        foreach (var root in searched)
        {
            var candidates = Directory.Exists(root) ? Directory.EnumerateDirectories(root).Select(path =>
            {
                var name = Path.GetFileName(path);
                return (Path: path, Version: Version.TryParse(name.Split('-')[0], out var version) ? version : null,
                    Stable: !name.Contains('-'));
            }).Where(item => item.Version is { Major: 11, Minor: 0 })
                .OrderByDescending(item => item.Version).ThenByDescending(item => item.Stable)
                .ThenByDescending(item => item.Path, StringComparer.Ordinal).Select(item => Path.Combine(item.Path, "ref", "net11.0"))
                .Where(Directory.Exists).ToArray() : [];
            var selected = candidates.FirstOrDefault();
            if (selected is not null && File.Exists(Path.Combine(selected, "System.Runtime.dll")))
            {
                return new(Directory.GetFiles(selected, "*.dll").Order(StringComparer.Ordinal).ToArray());
            }
        }
        throw new InvalidOperationException($"Direct managed compilation requires the .NET 11 targeting pack (Microsoft.NETCore.App.Ref). Searched: {string.Join(", ", searched)}. No SDK command or runtime-assembly fallback is used.");
    }
}
