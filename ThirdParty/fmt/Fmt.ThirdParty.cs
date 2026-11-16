using BuildTool.Rules;

namespace LibeThirdParty;

public sealed class Fmt : ThirdPartyRules
{
    public override ThirdPartyDefinition EvaluateThirdParty(BuildContext context) => new()
    {
        Id = "ThirdParty.fmt",
        Version = "11.2.0",
        SolutionDirectories = ["include", "src"],
        SolutionFiles = ["LICENSE"],
        SourceDirectories = ["src"],
        PublicIncludeDirectories = ["include"],
    };
}
