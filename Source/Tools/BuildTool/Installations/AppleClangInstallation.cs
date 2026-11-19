using BuildTool.Execution;
using BuildTool.Rules;

namespace BuildTool.Installations;

internal sealed class AppleClangInstallation : UnixInstallation
{
    private readonly string libtool;
    private readonly string linker;
    private readonly string sdk;

    private AppleClangInstallation(string compiler, string archiver, string[] includes, string version, string sdk, string linker)
        : base(compiler, archiver, includes, version)
    {
        this.libtool = archiver;
        this.linker = linker;
        this.sdk = sdk;
        SetEnvironment("SDKROOT", sdk);
    }

    public new static async Task<Installation> DiscoverAsync(string selection, CancellationToken cancellationToken)
    {
        if (selection is not ("default" or "clang" or "clang++"))
        {
            throw new InvalidOperationException("MacOS --compiler must be default or clang.");
        }

        var environment = new Dictionary<string, string> { ["LC_ALL"] = "C" };
        var root = System.Environment.CurrentDirectory;
        async Task<string> Xcrun(params string[] arguments) =>
            (await new NativeCommand("/usr/bin/xcrun", arguments, root, environment).RunAsync(cancellationToken)).Trim();
        var compiler = await Xcrun("--find", "clang++");
        var archiver = await Xcrun("--find", "libtool");
        var linker = await Xcrun("--find", "ld");
        var sdk = await Xcrun("--sdk", "macosx", "--show-sdk-path");
        environment["SDKROOT"] = sdk;
        var version = await new NativeCommand(compiler, ["--version"], root, environment).RunAsync(cancellationToken);
        var target = await new NativeCommand(compiler, ["-dumpmachine"], root, environment).RunAsync(cancellationToken);
        if (!target.Trim().StartsWith("arm64-apple-darwin", StringComparison.Ordinal))
        {
            throw new InvalidOperationException("The selected Apple Clang must target MacOS arm64.");
        }

        var probe = await new NativeCommand(compiler, ["-E", "-x", "c++", "-v", "/dev/null"], root, environment).RunAsync(cancellationToken);
        var paths = probe.Split("#include <...> search starts here:", StringSplitOptions.None);
        if (paths.Length != 2)
        {
            throw new InvalidOperationException("Cannot discover Apple Clang system include directories.");
        }
        var includes = paths[1].Split("End of search list.", StringSplitOptions.None)[0]
            .Split('\n', StringSplitOptions.RemoveEmptyEntries).Select(path => path.Trim())
            .Where(Directory.Exists).ToArray();
        return new AppleClangInstallation(compiler, archiver, includes, version, sdk, linker);
    }

    public override NativeCommand Archive(string root, string output, string[] objects) =>
        new(libtool, ["-static", "-o", output, .. objects], root, Environment);

    public override string[] Tools => [.. base.Tools, linker];

    public override NativeCommand Link(string root, string output, string[] objects,
        (string Path, bool WholeArchive)[] libraries, string[] systemLibraries, string[] frameworks,
        TargetOutputKind kind, BuildConfiguration configuration) => new(Compiler,
        ["-o", output, .. objects,
            .. libraries.SelectMany(library => library.WholeArchive
                ? new[] { "-Xlinker", "-force_load", "-Xlinker", library.Path }
                : new[] { library.Path }),
            .. systemLibraries.Select(library => "-l" + library),
            .. frameworks.SelectMany(framework => new[] { "-framework", framework })], root, Environment);

    public override Task<string[]> LinkInputsAsync(string[] systemLibraries, string[] frameworks, BuildConfiguration configuration,
        CancellationToken cancellationToken)
    {
        cancellationToken.ThrowIfCancellationRequested();
        var directory = Path.Combine(sdk, "usr", "lib");
        var libraries = systemLibraries.Concat(["System", "c++"]).Distinct(StringComparer.Ordinal);
        var inputs = libraries.Select(library =>
        {
            var path = new[] { ".tbd", ".dylib", ".a" }
                .Select(extension => Path.Combine(directory, "lib" + library + extension))
                .FirstOrDefault(File.Exists);
            return path ?? throw new FileNotFoundException($"System library not found in the macOS SDK: {library}");
        }).ToArray();
        var frameworkInputs = frameworks.Select(framework =>
        {
            var path = Path.Combine(sdk, "System", "Library", "Frameworks", framework + ".framework", framework + ".tbd");
            return File.Exists(path) ? path : throw new FileNotFoundException($"Framework not found in the macOS SDK: {framework}");
        });
        return Task.FromResult(inputs.Concat(frameworkInputs).ToArray());
    }
}
