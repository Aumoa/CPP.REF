using BuildTool.Rules;

namespace LibeThirdParty;

public sealed class Smaa : ThirdPartyRules
{
    public override ThirdPartyDefinition EvaluateThirdParty(BuildContext context) => new()
    {
        Id = "ThirdParty.Smaa",
        Version = "2.8-71c806a",
        PublicIncludePaths = ["."],
        SolutionFiles = ["SMAA.hlsl", "AreaTex.h", "SearchTex.h", "LICENSE.txt", "REVISION.txt", "README.md"],
    };
}
