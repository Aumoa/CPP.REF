using BuildTool.Rules;

namespace LibeThirdParty;

public sealed class LibYaml : ThirdPartyRules
{
    public override ThirdPartyDefinition EvaluateThirdParty(BuildContext context) => new()
    {
        Id = "ThirdParty.LibYaml",
        Version = "0.2.5",
        SourceDirectories = ["src"],
        PublicIncludePaths = ["include"],
        PublicDefinitions = ["YAML_DECLARE_STATIC"],
        PrivateDefinitions = context.Platform == "Windows"
            ? ["HAVE_CONFIG_H=1", "_CRT_SECURE_NO_WARNINGS", "_CRT_NONSTDC_NO_WARNINGS"]
            : ["HAVE_CONFIG_H=1", "_POSIX_C_SOURCE=200809L"],
        // The parser initializes tag_mark whenever it reads the tag that enables its use.
        DisabledWarnings = context.Platform == "Windows" ? ["4244", "4245", "4267", "4456", "4701"] : [],
        SolutionDirectories = ["include", "src"],
        SolutionFiles = ["LICENSE", "UPSTREAM.txt"],
    };
}
