using BuildTool.Rules;

namespace LibeThirdParty;

public sealed class Stb : ThirdPartyRules
{
    public override ThirdPartyDefinition EvaluateThirdParty(BuildContext context) => new()
    {
        Id = "ThirdParty.stb",
        Version = "9f755b604db3492df2cbeb39bf84b81e3e3932e3",
        SolutionDirectories = ["include", "src"],
        SolutionFiles = ["LICENSE"],
        SourceDirectories = ["src"],
        PublicIncludePaths = ["include"],
    };
}
