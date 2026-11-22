using BuildTool.Rules;

namespace LibeThirdParty;

public sealed class DotNetHost : ThirdPartyRules
{
    public override ThirdPartyDefinition EvaluateThirdParty(BuildContext context) => new()
    {
        Id = "ThirdParty.DotNetHost",
        Version = "11.0.0",
        PublicIncludePaths = ["include"],
        SolutionDirectories = ["include"],
        SolutionFiles = ["LICENSE", "README.md"],
    };
}
