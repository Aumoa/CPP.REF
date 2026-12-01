using BuildTool.Rules;

namespace LibeThirdParty;

public sealed class NotoSans : ThirdPartyRules
{
    public override ThirdPartyDefinition EvaluateThirdParty(BuildContext context) => new()
    {
        Id = "ThirdParty.NotoSans",
        Version = "ffebf8c1ee449e544955a7e813c54f9b73848eac",
        PublicIncludePaths = ["include"],
        SolutionDirectories = ["include"],
        SolutionFiles = ["OFL.txt", "UPSTREAM.txt"],
    };
}
