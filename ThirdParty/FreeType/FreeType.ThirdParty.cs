using System.Collections.Immutable;
using BuildTool.Rules;

namespace LibeThirdParty;

public sealed class FreeType : ThirdPartyRules
{
    public override ThirdPartyDefinition EvaluateThirdParty(BuildContext context)
    {
        var imported = FromCMake(context, "ThirdParty.FreeType",
            "2.15.0-37515cf56ba3349656049edbed89ffc6f6466f2d", "BASE_SRCS");

        return imported with
        {
            // Use portable stdio/debug implementations and omit Windows resources and the optional Apple HVF driver.
            SourceFiles = imported.SourceFiles
                .Where(path => path.EndsWith(".c", StringComparison.Ordinal) && path != "src/hvf/hvf.c")
                .Select(path => path.EndsWith("/ftsystem.c", StringComparison.Ordinal) ? "src/base/ftsystem.c"
                    : path.EndsWith("/ftdebug.c", StringComparison.Ordinal) ? "src/base/ftdebug.c" : path)
                .ToImmutableArray(),
            SolutionDirectories = ["include", "src", "Build"],
            SolutionFiles = [.. imported.SolutionFiles, "LICENSE.TXT", "docs/FTL.TXT", "docs/GPLv2.TXT",
                "docs/BSL-1.0.txt", "UPSTREAM.txt"],
            PublicIncludePaths = ["include"],
            PrivateIncludePaths = ["Build"],
            PrivateDefinitions = ["_CRT_SECURE_NO_WARNINGS", "FT2_BUILD_LIBRARY",
                "FT_CONFIG_MODULES_H=<LibeFtModules.h>", "FT_CONFIG_OPTIONS_H=<LibeFtOptions.h>"],
            // Upstream narrowing conversions; keep /W4 enabled and do not export these suppressions.
            DisabledWarnings = context.Platform == "Windows" ? ["4244", "4267", "4065"] : [],
        };
    }
}
