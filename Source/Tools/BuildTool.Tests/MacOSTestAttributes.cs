using Xunit;

namespace BuildTool.Tests;

internal static class MacOSTestEnvironment
{
    public static string? SkipReason(bool requireGui)
    {
        if (!OperatingSystem.IsMacOS())
        {
            return "Requires a macOS host.";
        }

        if (requireGui && Environment.GetEnvironmentVariable("LIBE_MACOS_GUI_TEST") != "1")
        {
            return "Requires a graphical session and LIBE_MACOS_GUI_TEST=1.";
        }

        return null;
    }
}

internal sealed class MacOSFactAttribute : FactAttribute
{
    public MacOSFactAttribute(bool requireGui = false)
    {
        Skip = MacOSTestEnvironment.SkipReason(requireGui);
    }
}

internal sealed class MacOSTheoryAttribute : TheoryAttribute
{
    public MacOSTheoryAttribute(bool requireGui = false)
    {
        Skip = MacOSTestEnvironment.SkipReason(requireGui);
    }
}
