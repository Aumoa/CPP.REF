using BuildTool.Rules;

namespace LibeModules;

public sealed class D3d12Rhi : ModuleRules
{
    public override ModuleDefinition Evaluate(BuildContext context) => new()
    {
        Id = "libe.D3d12Rhi",
        PublicIncludePaths = ["Public"],
        PrivateIncludePaths = ["Private"],
        TestPaths = ["Tests"],
        Role = ModuleRole.Runtime,
        PublicDependencies = ["libe.Rhi"],
        PrivateDefinitions = ["WIN32_LEAN_AND_MEAN", "NOMINMAX"],
        SystemLibraries = ["d3d12.lib", "dxgi.lib"],
    };
}
