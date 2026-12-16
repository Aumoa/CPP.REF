using BuildTool.Rules;

namespace LibeModules;

public sealed class Physics : ModuleRules
{
    public override IReadOnlyDictionary<string, string> UnsupportedPlatforms { get; } = new Dictionary<string, string>
    {
        ["Android"] = "libe.Physics",
        ["iOS"] = "libe.Physics",
        ["iOSSimulator"] = "libe.Physics",
    };

    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.Physics",
        Role = ModuleRole.Runtime,
        PrivateDefinitions = ["PHYSICS_API=LIBE_HOST_API"],
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        PublicDependencies = ["libe.Engine"],
        PrivateDependencies = ["ThirdParty.PhysX"],
        GenerateReflection = true,
        LinkWholeArchive = true,
    };
}
