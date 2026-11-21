using BuildTool.Rules;

namespace LibeThirdParty;

public sealed class Abel : ThirdPartyRules
{
    public override ThirdPartyDefinition EvaluateThirdParty(BuildContext context) => new()
    {
        Id = "ThirdParty.Abel",
        Version = "3b99d83d2625944fc0b8bd328d793fa819b92381",
        PublicIncludePaths = ["include"],
        SolutionDirectories = ["include"],
        SolutionFiles = ["OFL.txt", "UPSTREAM.txt"],
    };
}
