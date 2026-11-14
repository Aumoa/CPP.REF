namespace BuildTool.Installations;

internal sealed class LinuxClangInstallation : UnixInstallation
{
    public LinuxClangInstallation(string compiler, string archiver, string[] includes, string version)
        : base(compiler, archiver, includes, version)
    {
    }
}
