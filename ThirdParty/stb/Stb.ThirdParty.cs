using BuildTool.Rules;

namespace LibeThirdParty;

public sealed class Stb : ThirdPartyRules
{
    public override ThirdPartyDefinition EvaluateThirdParty(BuildContext context) => new()
    {
        Id = "ThirdParty.stb",
        Version = "f0569113c93ad095470c54bf34a17b36646bbbb5",
        SolutionDirectories = ["include", "src"],
        SolutionFiles = ["LICENSE"],
        SourceDirectories = ["src"],
        PublicIncludePaths = ["include"],
    };
}
