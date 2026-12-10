using System.Text.Json;
using BuildTool.Execution;
using BuildTool.Rules;
using Microsoft.Win32;

namespace BuildTool.Installations;

internal sealed class VisualStudioInstallation : Installation
{
    private readonly string toolDirectory;
    private readonly string standard;
    private readonly string[] libraryDirectories;
    private readonly string[] includes;
    private readonly Dictionary<string, string> environment;

    private VisualStudioInstallation(string tools, string sdk, string version)
    {
        toolDirectory = Path.Combine(tools, "bin", "Hostx64", "x64");
        standard = Version.Parse(Path.GetFileName(tools)) >= new Version(14, 52) ? "/std:c++23" : "/std:c++23preview";
        includes = [Path.Combine(tools, "include"), .. new[]
        {
            "ucrt",
            "shared",
            "um",
            "winrt"
        }
            .Select(part => Path.Combine(sdk, "Include", version, part))];
        libraryDirectories = [Path.Combine(tools, "lib", "x64"),
            Path.Combine(sdk, "Lib", version, "ucrt", "x64"), Path.Combine(sdk, "Lib", version, "um", "x64")];
        environment = new()
        {
            ["PATH"] = toolDirectory + Path.PathSeparator + System.Environment.GetEnvironmentVariable("PATH"),
            ["INCLUDE"] = string.Join(';', includes),
            ["LIB"] = string.Join(';', libraryDirectories),
            ["VSLANG"] = "1033",
        };
    }

    public override string Name => "Visual Studio MSVC (" + toolDirectory + ")";
    public override string Compiler => Path.Combine(toolDirectory, "cl.exe");
    public override string[] Tools => [Compiler, Path.Combine(toolDirectory, "lib.exe"), Path.Combine(toolDirectory, "link.exe"),
        .. Directory.EnumerateFiles(toolDirectory, "*.dll")];
    public override string[] SystemIncludes => includes;
    public override IReadOnlyDictionary<string, string> Environment => environment;
    public override string ObjectExtension => ".obj";
    public override string BinaryName(string module, bool executable) => module + (executable ? ".exe" : ".lib");

    public static async Task<Installation> DiscoverAsync(CancellationToken cancellationToken)
    {
        if (!OperatingSystem.IsWindows())
        {
            throw new PlatformNotSupportedException("Visual Studio discovery requires Windows.");
        }

        var vswhere = Path.Combine(System.Environment.GetFolderPath(System.Environment.SpecialFolder.ProgramFilesX86),
            "Microsoft Visual Studio", "Installer", "vswhere.exe");
        var command = new NativeCommand(vswhere,
            ["-latest", "-prerelease", "-products", "*", "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath"],
            System.Environment.CurrentDirectory, new Dictionary<string, string>());
        var studio = (await command.RunAsync(cancellationToken)).Trim();
        if (studio.Length == 0)
        {
            throw new InvalidOperationException("No Visual Studio C++ x64 tools installation found.");
        }

        var version = (await File.ReadAllTextAsync(Path.Combine(studio, "VC", "Auxiliary", "Build", "Microsoft.VCToolsVersion.default.txt"), cancellationToken)).Trim();
        if (Version.Parse(version) < new Version(14, 50))
        {
            throw new InvalidOperationException("C++23 builds require MSVC 14.50 or newer.");
        }

        var tools = Path.Combine(studio, "VC", "Tools", "MSVC", version);
        using var key = Registry.LocalMachine.OpenSubKey(@"SOFTWARE\Microsoft\Windows Kits\Installed Roots");
        var sdk = key?.GetValue("KitsRoot10") as string
            ?? Path.Combine(System.Environment.GetFolderPath(System.Environment.SpecialFolder.ProgramFilesX86), "Windows Kits", "10");
        var sdkVersion = Directory.EnumerateDirectories(Path.Combine(sdk, "Include"))
            .Select(Path.GetFileName).Where(value => Version.TryParse(value, out _))
            .OrderByDescending(value => Version.Parse(value!))
            .FirstOrDefault(value => File.Exists(Path.Combine(sdk, "Include", value!, "um", "Windows.h")) &&
                File.Exists(Path.Combine(sdk, "Lib", value!, "um", "x64", "kernel32.lib")) &&
                File.Exists(Path.Combine(sdk, "Lib", value!, "ucrt", "x64", "ucrt.lib")))
            ?? throw new InvalidOperationException("No complete Windows SDK x64 installation found.");
        var installation = new VisualStudioInstallation(tools, sdk, sdkVersion);
        foreach (var tool in installation.Tools)
        {
            if (!File.Exists(tool))
            {
                throw new FileNotFoundException("Incomplete Visual Studio installation", tool);
            }
        }

        return installation;
    }

    public override NativeCommand Compile(string root, string source, string output, string dependencies,
        ModuleSettings settings, BuildConfiguration configuration)
    {
        var debug = configuration == BuildConfiguration.Debug;
        var language = Path.GetExtension(source).Equals(".c", StringComparison.OrdinalIgnoreCase)
            ? new[]
            {
                "/TC", "/std:c17",
            }
            : new[]
            {
                "/TP", standard, "/permissive-", "/Zc:__cplusplus", "/EHsc",
            };
        return new(Compiler,
            ["/nologo", "/c", .. language, "/utf-8", "/W4", "/Z7", "/DUNICODE", "/D_UNICODE",
                settings.Optimize ? "/O2" : "/Od", debug ? "/MDd" : "/MD", debug ? "/D_DEBUG" : "/DNDEBUG",
                "/Fo" + output, "/sourceDependencies", dependencies,
                .. settings.Includes.Select(path => "/I" + path),
                .. settings.Definitions.Select(value => "/D" + value),
                .. (settings.ForcedInclude is { } header ? new[] { "/FI" + header } : []),
                .. settings.DisabledWarnings.Select(value => "/wd" + value), source], root, Environment);
    }

    public override NativeCommand Archive(string root, string output, string[] objects) =>
        new(Tools[1], ["/NOLOGO", "/OUT:" + output, .. objects], root, Environment);

    public override NativeCommand Link(string root, string output, string[] objects,
        (string Path, bool WholeArchive)[] libraries, string[] systemLibraries, string[] frameworks,
        TargetOutputKind kind, BuildConfiguration configuration) => new(Tools[2],
            ["/NOLOGO", "/MACHINE:X64", "/INCREMENTAL:NO", "/DEBUG:FULL", "/OUT:" + output,
                "/PDB:" + Path.ChangeExtension(output, ".pdb"),
                kind == TargetOutputKind.WindowedExecutable ? "/SUBSYSTEM:WINDOWS" : "/SUBSYSTEM:CONSOLE",
                .. objects, .. libraries.Select(library => library.Path),
                .. libraries.Where(library => library.WholeArchive).Select(library => "/WHOLEARCHIVE:" + library.Path),
                "kernel32.lib", .. systemLibraries], root, Environment);

    public NativeCommand LinkGameModule(string root, string output, string[] objects,
        string hostImportLibrary, string[] systemLibraries) => new(Tools[2],
        ["/NOLOGO", "/DLL", "/MACHINE:X64", "/INCREMENTAL:NO", "/DEBUG:FULL", "/OUT:" + output,
            "/PDB:" + Path.ChangeExtension(output, ".pdb"), .. objects, hostImportLibrary, "kernel32.lib", .. systemLibraries],
        root, Environment);

    public override Task<string[]> LinkInputsAsync(string[] systemLibraries, string[] frameworks, BuildConfiguration configuration, CancellationToken cancellationToken)
    {
        // Include implicit CRT archives as well as explicit system libraries.
        var suffix = configuration == BuildConfiguration.Debug ? "d" : "";
        var names = systemLibraries.Concat(new[]
        {
            "kernel32.lib", "oldnames.lib", "msvcrt" + suffix + ".lib", "msvcprt" + suffix + ".lib",
            "vcruntime" + suffix + ".lib", "ucrt" + suffix + ".lib",
        }).Distinct(StringComparer.OrdinalIgnoreCase);
        var inputs = names.Select(library => libraryDirectories.Select(directory => Path.Combine(directory, library))
            .FirstOrDefault(File.Exists) ?? throw new FileNotFoundException($"System library not found in the selected toolchain: {library}")).ToArray();

        return Task.FromResult(inputs);
    }

    public override async Task<string[]> ReadDependenciesAsync(string path, CancellationToken cancellationToken) =>
        DependencyFile.ReadMsvc(await File.ReadAllTextAsync(path, cancellationToken));
}
