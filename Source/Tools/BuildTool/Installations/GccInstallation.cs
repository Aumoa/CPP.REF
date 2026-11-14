namespace BuildTool.Installations;

internal sealed class GccInstallation : UnixInstallation
{
    public GccInstallation(string compiler, string archiver, string[] includes, string version)
        : base(compiler, archiver, includes, version)
    {
    }
}
