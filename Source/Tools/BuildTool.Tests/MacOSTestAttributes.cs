using Xunit;

namespace BuildTool.Tests;

internal static class MacOSTestEnvironment
{
    public static string? SkipReason(bool requireGui, bool requirePixels)
    {
        if (!OperatingSystem.IsMacOS())
        {
            return "Requires a macOS host.";
        }

        if (requireGui && Environment.GetEnvironmentVariable("LIBE_MACOS_GUI_TEST") != "1")
        {
            return "Requires a graphical session and LIBE_MACOS_GUI_TEST=1.";
        }

        if (requirePixels && Environment.GetEnvironmentVariable("LIBE_MACOS_PIXEL_TEST") != "1")
        {
            return "Requires screen capture access and LIBE_MACOS_PIXEL_TEST=1.";
        }

        return null;
    }
}

internal sealed class MacOSFactAttribute : FactAttribute
{
    public MacOSFactAttribute(bool requireGui = false)
    {
        Skip = MacOSTestEnvironment.SkipReason(requireGui, false);
    }
}

internal sealed class MacOSTheoryAttribute : TheoryAttribute
{
    public MacOSTheoryAttribute(bool requireGui = false, bool requirePixels = false)
    {
        Skip = MacOSTestEnvironment.SkipReason(requireGui, requirePixels);
    }
}
