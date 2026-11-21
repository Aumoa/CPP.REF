using System.Collections.Immutable;
using BuildTool.Rules;

namespace LibeThirdParty;

public sealed class FreeType : ThirdPartyRules
{
    public override ThirdPartyDefinition EvaluateThirdParty(BuildContext context)
    {
        var imported = FromCMake(context, "ThirdParty.FreeType",
            "2.14.3-0a0221a1347e2f1e07c395263540026e9a0aa7c7", "BASE_SRCS");

        return imported with
        {
            // Resource compilation and configure-time platform probes are outside the importer scope.
            // Use upstream's portable stdio/debug implementations on both supported platforms.
            SourceFiles = imported.SourceFiles.Where(path => path.EndsWith(".c", StringComparison.Ordinal))
                .Select(path => path.EndsWith("/ftsystem.c", StringComparison.Ordinal) ? "src/base/ftsystem.c"
                    : path.EndsWith("/ftdebug.c", StringComparison.Ordinal) ? "src/base/ftdebug.c" : path)
                .ToImmutableArray(),
            SolutionDirectories = ["include", "src", "Build"],
            SolutionFiles = [.. imported.SolutionFiles, "LICENSE.TXT", "docs/FTL.TXT", "docs/GPLv2.TXT", "UPSTREAM.txt"],
            PublicIncludePaths = ["include"],
            PrivateIncludePaths = ["Build"],
            PrivateDefinitions = ["_CRT_SECURE_NO_WARNINGS", "FT2_BUILD_LIBRARY",
                "FT_CONFIG_MODULES_H=<LibeFtModules.h>", "FT_CONFIG_OPTIONS_H=<LibeFtOptions.h>"],
            // Upstream narrowing conversions; keep /W4 enabled and do not export these suppressions.
            DisabledWarnings = context.Platform == "Windows" ? ["4244", "4267", "4065"] : [],
        };
    }
}
