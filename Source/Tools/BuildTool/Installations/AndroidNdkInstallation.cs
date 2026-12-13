using System.Runtime.InteropServices;
using BuildTool.Execution;
using BuildTool.Rules;

namespace BuildTool.Installations;

internal sealed class AndroidNdkInstallation : UnixInstallation
{
    private const string Triple = "aarch64-linux-android";
    internal const string ApiLevel = "26";
    private readonly bool activity;
    private readonly string linker;
    private readonly string libraries;
    private readonly string runtime;

    private AndroidNdkInstallation(string compiler, string archiver, string linker, string version,
        string sysroot, string resourceDirectory, bool activity)
        : base(compiler, archiver,
            [Path.Combine(sysroot, "usr", "include"), Path.Combine(resourceDirectory, "include")], version)
    {
        this.linker = linker;
        this.activity = activity;
        libraries = Path.Combine(sysroot, "usr", "lib", Triple);
        runtime = Path.Combine(resourceDirectory, "lib", "linux");
    }

    public override string[] Tools => [.. base.Tools, linker];
    protected override string[] TargetArguments => ["--target=" + Triple + ApiLevel, "-fPIC"];
    protected override string[] LinkArguments => activity
        ? ["-static-libstdc++", "-shared", "-Wl,--no-undefined,-soname,libmain.so,-z,max-page-size=16384"]
        : ["-static-libstdc++"];

    public override string BinaryName(string module, bool executable) =>
        activity && executable ? "libmain.so" : base.BinaryName(module, executable);

    // NDK Clang defaults to POSIX escaping even on Windows, dropping path separators.
    public override string[] ResponseFileArguments(string path) => OperatingSystem.IsWindows()
        ? ["--rsp-quoting=windows", "@" + path] : base.ResponseFileArguments(path);

    public static async Task<Installation> DiscoverAsync(string selection, TargetOutputKind outputKind,
        CancellationToken cancellationToken)
    {
        if (selection is not ("default" or "clang" or "clang++"))
        {
            throw new InvalidOperationException("Android --compiler must be default or clang.");
        }

        var ndk = System.Environment.GetEnvironmentVariable("NDK_HOME");
        if (string.IsNullOrWhiteSpace(ndk))
        {
            throw new InvalidOperationException("Set NDK_HOME to the Android NDK installation directory.");
        }

        var host = RuntimeInformation.OSArchitecture switch
        {
            Architecture.X64 when OperatingSystem.IsWindows() => "windows-x86_64",
            Architecture.X64 when OperatingSystem.IsLinux() => "linux-x86_64",
            Architecture.Arm64 when OperatingSystem.IsMacOS() => "darwin-x86_64",
            _ => throw new NotSupportedException("Android builds require a Windows/Linux x64 or MacOS arm64 host."),
        };
        var root = Path.Combine(Path.GetFullPath(ndk), "toolchains", "llvm", "prebuilt", host);
        string Tool(string name)
        {
            var path = Path.Combine(root, "bin", OperatingSystem.IsWindows() ? name + ".exe" : name);
            return File.Exists(path) ? path : throw new FileNotFoundException($"Check NDK_HOME. Missing Android tool: {path}");
        }

        var compiler = Tool("clang++");
        var archiver = Tool("llvm-ar");
        var linker = Tool("ld.lld");
        var sysroot = Path.Combine(root, "sysroot");
        if (!Directory.Exists(Path.Combine(sysroot, "usr", "lib", Triple, ApiLevel)))
        {
            throw new InvalidOperationException($"Android NDK lacks {Triple} API {ApiLevel} under {sysroot}.");
        }

        var environment = new Dictionary<string, string>();
        var version = await new NativeCommand(compiler, ["--version"], root, environment, Utf8Output: true)
            .RunAsync(cancellationToken);
        var resources = await new NativeCommand(compiler, ["--print-resource-dir"], root, environment, Utf8Output: true)
            .RunAsync(cancellationToken);
        return new AndroidNdkInstallation(compiler, archiver, linker, version, sysroot, Path.GetFullPath(resources.Trim()),
            outputKind == TargetOutputKind.WindowedExecutable);
    }

    public override Task<string[]> LinkInputsAsync(string[] systemLibraries, string[] frameworks,
        BuildConfiguration configuration, CancellationToken cancellationToken)
    {
        cancellationToken.ThrowIfCancellationRequested();
        var api = Path.Combine(libraries, ApiLevel);
        string Resolve(string name)
        {
            foreach (var directory in new[] { api, libraries })
            {
                foreach (var extension in new[] { ".so", ".a" })
                {
                    var path = Path.Combine(directory, "lib" + name + extension);
                    if (File.Exists(path))
                    {
                        return path;
                    }
                }
            }

            throw new FileNotFoundException($"Android system library not found for API {ApiLevel}: {name}");
        }

        // libc++.a is an NDK linker script. Track both archives it references as well.
        return Task.FromResult<string[]>(
        [
            Path.Combine(api, activity ? "crtbegin_so.o" : "crtbegin_dynamic.o"),
            Path.Combine(api, activity ? "crtend_so.o" : "crtend_android.o"),
            Path.Combine(api, "libc++.a"),
            Path.Combine(libraries, "libc++_static.a"),
            Path.Combine(libraries, "libc++abi.a"),
            Path.Combine(runtime, "libclang_rt.builtins-aarch64-android.a"),
            Path.Combine(runtime, "aarch64", "libunwind.a"),
            .. systemLibraries.Concat(["c", "dl", "m"]).Distinct(StringComparer.Ordinal).Select(Resolve),
        ]);
    }
}
