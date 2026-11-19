using BuildTool.Rules;

namespace LibeThirdParty;

public sealed class FreeType : ThirdPartyRules
{
    public override ThirdPartyDefinition EvaluateThirdParty(BuildContext context) => new()
    {
        Id = "ThirdParty.FreeType",
        Version = "2.14.3-0a0221a1347e2f1e07c395263540026e9a0aa7c7",
        SolutionDirectories = ["include", "src", "Build"],
        SolutionFiles = ["LICENSE.TXT", "docs/FTL.TXT", "docs/GPLv2.TXT", "UPSTREAM.txt"],
        SourceDirectories = ["Build"],
        PublicIncludePaths = ["include"],
        PrivateIncludePaths = [".", "Build"],
        PrivateDefinitions = ["_CRT_SECURE_NO_WARNINGS", "FT2_BUILD_LIBRARY", "FT_CONFIG_MODULES_H=<LibeFtModules.h>", "FT_CONFIG_OPTIONS_H=<LibeFtOptions.h>"],
    };
}
