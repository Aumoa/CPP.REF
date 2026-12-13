using BuildTool.Execution;
using BuildTool.Rules;

namespace BuildTool.Installations;

// GCC and Linux Clang use the same driver/depfile/archive conventions. Discovery keeps their identity explicit.
internal abstract class UnixInstallation : Installation
{
    private readonly string compiler;
    private readonly string archiver;
    private readonly string[] includes;
    private readonly string version;
    private string[] extraTools = [];
    private readonly Dictionary<string, string> environment = new()
    {
        ["LC_ALL"] = "C",
    };

    protected UnixInstallation(string compiler, string archiver, string[] includes, string version)
    {
        this.compiler = compiler;
        this.archiver = archiver;
        this.includes = includes;
        this.version = version;
    }

    protected void SetEnvironment(string name, string value) => environment[name] = value;

    public override string Name => version.Split('\n')[0];
    public override string Compiler => compiler;
    public override string[] Tools => [compiler, archiver, .. extraTools];
    public override string[] SystemIncludes => includes;
    public override IReadOnlyDictionary<string, string> Environment => environment;
    public override string ObjectExtension => ".o";
    protected virtual string[] TargetArguments => [];
    protected virtual string[] LinkArguments => [];
    public override string BinaryName(string module, bool executable) => executable ? module : "lib" + module + ".a";

    public static async Task<Installation> DiscoverAsync(string selection, CancellationToken cancellationToken)
    {
        var compiler = Find(selection switch
        {
            "default" or "clang" or "clang++" => "clang++",
            "gcc" or "g++" => "g++",
            _ => throw new InvalidOperationException("Linux --compiler must be default, clang, or gcc."),
        });
        var archiver = Find("ar");
        var environment = new Dictionary<string, string>
        {
            ["LC_ALL"] = "C",
        };
        var root = System.Environment.CurrentDirectory;
        var versionTask = new NativeCommand(compiler, ["--version"], root, environment).RunAsync(cancellationToken);
        var targetTask = new NativeCommand(compiler, ["-dumpmachine"], root, environment).RunAsync(cancellationToken);
        var probeTask = new NativeCommand(compiler, ["-E", "-x", "c++", "-v", "/dev/null"], root, environment).RunAsync(cancellationToken);
        await Task.WhenAll(versionTask, targetTask, probeTask);
        var version = await versionTask;
        var target = await targetTask;
        if (!target.Trim().StartsWith("x86_64", StringComparison.Ordinal) || !target.Contains("linux", StringComparison.Ordinal))
        {
            throw new InvalidOperationException("The selected compiler must target Linux x64.");
        }

        var probe = await probeTask;
        var paths = probe.Split("#include <...> search starts here:", StringSplitOptions.None);
        if (paths.Length != 2)
        {
            throw new InvalidOperationException("Cannot discover compiler system include directories.");
        }

        var includes = paths[1].Split("End of search list.", StringSplitOptions.None)[0]
            .Split('\n', StringSplitOptions.RemoveEmptyEntries).Select(path => path.Trim()).Where(Directory.Exists).ToArray();
        UnixInstallation installation = selection is "gcc" or "g++"
            ? new GccInstallation(compiler, archiver, includes, version)
            : new LinuxClangInstallation(compiler, archiver, includes, version);
        var tools = new List<string>();
        foreach (var name in new[]
        {
            "cc1",
            "cc1plus",
            "collect2",
            "ld",
            "as"
        })
        {
            var path = (await new NativeCommand(compiler, ["-print-prog-name=" + name], root, environment).RunAsync(cancellationToken)).Trim();
            if (!Path.IsPathRooted(path))
            {
                try
                {
                    path = Find(path);
                }
                catch (InvalidOperationException)
                {
                    continue;
                }
            }

            if (File.Exists(path))
            {
                tools.Add(Path.GetFullPath(path));
            }
        }

        installation.extraTools = tools.ToArray();
        return installation;
    }

    public static async Task SplitDebugInfoAsync(string executable, string debugFile, CancellationToken cancellationToken)
    {
        var objcopy = Find("objcopy");
        var directory = Path.GetDirectoryName(executable)!;
        var environment = new Dictionary<string, string>();
        await new NativeCommand(objcopy, ["--only-keep-debug", executable, debugFile], directory, environment)
            .RunAsync(cancellationToken);
        await new NativeCommand(objcopy, ["--strip-debug", "--add-gnu-debuglink=" + debugFile, executable], directory, environment)
            .RunAsync(cancellationToken);
    }

    private static string Find(string name) => (System.Environment.GetEnvironmentVariable("PATH") ?? "")
        .Split(Path.PathSeparator).Where(path => path.Length != 0).Select(path => Path.GetFullPath(Path.Combine(path, name)))
        .FirstOrDefault(File.Exists) ?? throw new InvalidOperationException($"Required tool not found on PATH: {name}");

    public override NativeCommand Compile(string root, string source, string output, string dependencies,
        ModuleSettings settings, BuildConfiguration configuration) => new(compiler,
            [.. TargetArguments, "-x", Path.GetExtension(source).ToLowerInvariant() switch
                {
                    ".c" => "c",
                    ".mm" => "objective-c++",
                    _ => "c++",
                },
                Path.GetExtension(source).Equals(".c", StringComparison.OrdinalIgnoreCase) ? "-std=c17" : "-std=c++23",
                "-Wall", "-Wextra", "-Wpedantic", "-g", settings.Optimize ? "-O2" : "-O0",
                configuration == BuildConfiguration.Debug ? "-D_DEBUG" : "-DNDEBUG",
                "-MD", "-MF", dependencies, "-MT", "dependency_target", "-c", source, "-o", output,
                .. settings.Includes.SelectMany(path => new[]
                {
                    "-I",
                    path
                }),
                .. settings.Definitions.Select(value => "-D" + value),
                .. (settings.ForcedInclude is { } header ? new[] { "-include", header } : []),
                .. settings.DisabledWarnings.Select(value => "-Wno-" + value)], root, Environment);

    public override NativeCommand Archive(string root, string output, string[] objects) =>
        new(archiver, ["rcs", output, .. objects], root, Environment);

    public override NativeCommand Link(string root, string output, string[] objects,
        (string Path, bool WholeArchive)[] libraries, string[] systemLibraries, string[] frameworks,
        TargetOutputKind kind, BuildConfiguration configuration) => new(compiler,
            [.. TargetArguments, .. LinkArguments, "-o", output, .. objects, "-Wl,--start-group",
                .. libraries.SelectMany(library => library.WholeArchive
                    ? new[]
                    {
                        "-Wl,--whole-archive",
                        library.Path,
                        "-Wl,--no-whole-archive"
                    } : new[]
                    {
                        library.Path
                    }),
                "-Wl,--end-group", .. systemLibraries.Select(library => "-l" + library)], root, Environment);

    public override async Task<string[]> LinkInputsAsync(string[] systemLibraries, string[] frameworks, BuildConfiguration configuration, CancellationToken cancellationToken)
    {
        var names = systemLibraries.Select(value => "lib" + value + ".so")
            .Concat(new[]
            {
                "libstdc++.so",
                "libgcc.a",
                "libgcc_s.so",
                "libc.so",
                "libm.so",
                "crt1.o",
                "Scrt1.o",
                "crti.o",
                "crtn.o",
                "crtbeginS.o",
                "crtendS.o"
            }).Distinct(StringComparer.Ordinal);
        var groups = await Task.WhenAll(names.Select(async library =>
        {
            var inputs = new List<string>();
            var path = (await new NativeCommand(compiler, ["-print-file-name=" + library], System.Environment.CurrentDirectory, Environment)
                .RunAsync(cancellationToken)).Trim();
            if (File.Exists(path))
            {
                inputs.Add(Path.GetFullPath(path));
                var target = File.ResolveLinkTarget(path, returnFinalTarget: true);
                if (target is not null)
                {
                    inputs.Add(target.FullName);
                }
            }
            else if (systemLibraries.Any(value => "lib" + value + ".so" == library))
            {
                var archive = (await new NativeCommand(compiler, ["-print-file-name=" + Path.ChangeExtension(library, ".a")],
                    System.Environment.CurrentDirectory, Environment).RunAsync(cancellationToken)).Trim();
                if (!File.Exists(archive))
                {
                    throw new FileNotFoundException($"System library not found by the selected compiler: {library}");
                }

                inputs.Add(Path.GetFullPath(archive));
            }

            return inputs;
        }));

        return groups.SelectMany(inputs => inputs).Distinct(StringComparer.Ordinal).ToArray();
    }

    public override async Task<string[]> ReadDependenciesAsync(string path, CancellationToken cancellationToken) =>
        DependencyFile.ReadMake(await File.ReadAllTextAsync(path, cancellationToken));
}
