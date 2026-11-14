using BuildTool.Execution;
using BuildTool.Rules;

namespace BuildTool.Installations;

internal abstract class Installation
{
    public abstract string Name
    {
        get;
    }

    public abstract string Compiler
    {
        get;
    }

    public abstract string[] Tools
    {
        get;
    }

    public abstract string[] SystemIncludes
    {
        get;
    }

    public abstract IReadOnlyDictionary<string, string> Environment
    {
        get;
    }

    public abstract string ObjectExtension
    {
        get;
    }

    public abstract string BinaryName(string module, bool executable);
    public abstract NativeCommand Compile(string root, string source, string output, string dependencies,
        ModuleSettings settings, BuildConfiguration configuration);
    public abstract NativeCommand Archive(string root, string output, string[] objects);
    public abstract NativeCommand Link(string root, string output, string[] objects,
        (string Path, bool WholeArchive)[] libraries, string[] systemLibraries,
        TargetOutputKind kind, BuildConfiguration configuration);
    public abstract Task<string[]> LinkInputsAsync(string[] systemLibraries, BuildConfiguration configuration, CancellationToken cancellationToken);
    public abstract Task<string[]> ReadDependenciesAsync(string path, CancellationToken cancellationToken);

    public static Task<Installation> DiscoverAsync(string platform, string compiler, CancellationToken cancellationToken)
    {
        if (platform == "Windows" && OperatingSystem.IsWindows() && compiler == "default")
        {
            return VisualStudioInstallation.DiscoverAsync(cancellationToken);
        }

        if (platform == "Linux" && OperatingSystem.IsLinux())
        {
            return UnixInstallation.DiscoverAsync(compiler, cancellationToken);
        }

        throw new InvalidOperationException("Direct builds require a matching Windows/Linux x64 host. Run Linux builds inside WSL/Linux; Windows supports the default MSVC installation.");
    }
}
