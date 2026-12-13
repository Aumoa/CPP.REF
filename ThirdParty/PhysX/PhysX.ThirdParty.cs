using BuildTool.Rules;
using System.Text.Json;

namespace LibeThirdParty;

public sealed class PhysX : ThirdPartyRules
{
    public override IReadOnlyDictionary<string, string> UnsupportedPlatforms { get; } = new Dictionary<string, string>
    {
        ["Android"] = "ThirdParty.PhysX",
        ["iOS"] = "ThirdParty.PhysX",
        ["iOSSimulator"] = "ThirdParty.PhysX",
    };

    public override ThirdPartyDefinition EvaluateThirdParty(BuildContext context)
    {
        var windows = context.Platform == "Windows";
        var common = ReadInputs(context, "Common.json");
        var platform = ReadInputs(context, windows ? "Windows.json" : "Unix.json");

        return new()
        {
            Id = "ThirdParty.PhysX",
            Version = "5.9.1",
            SourceFiles = [.. common.Sources.Concat(platform.Sources).Select(path => "SDK/" + path)],
            PublicIncludePaths = ["SDK/include"],
            PrivateIncludePaths = [.. platform.IncludePaths.Select(path => "SDK/" + path)],
            PublicDefinitions = ["PX_PHYSX_STATIC_LIB", "PX_SUPPORT_PVD=0", "PX_SUPPORT_OMNI_PVD=0",
                .. (context.Platform == "MacOS" ? new[] { "PX_SIMD_DISABLED" } : []),
                .. (context.Configuration == BuildConfiguration.Debug ? new[] { "PX_DEBUG=1", "PX_CHECKED=1" } : [])],
            PrivateDefinitions = windows
                ? ["DISABLE_CUDA_PHYSX", "PX_PUBLIC_RELEASE=1", "WIN32", "WIN64", "_CRT_SECURE_NO_WARNINGS",
                    "_CRT_NONSTDC_NO_WARNINGS", "_WINSOCK_DEPRECATED_NO_WARNINGS",
                    "PX_PHYSX_GPU_SHARED_LIB_NAME=PhysXGpu_64.dll"]
                : ["DISABLE_CUDA_PHYSX", "PX_PUBLIC_RELEASE=1", "PX_PHYSX_GPU_SHARED_LIB_NAME=libPhysXGpu_64.so"],
            SystemLibraries = windows ? ["ws2_32.lib"] : context.Platform == "Linux" ? ["pthread", "dl"] : [],
            DisabledWarnings = windows ? ["4100", "4127", "4244", "4267", "4324", "4456", "4457", "4458",
                "4702", "4996", "5054", "5055"]
                : ["unused-parameter", "unused-variable", "unused-function", "unused-but-set-variable",
                    "invalid-offsetof", "unknown-pragmas", "pedantic"],
            SolutionDirectories = ["SDK/include"],
            SolutionFiles = ["LICENSE.md", "UPSTREAM.md", "Common.json", "Windows.json", "Unix.json"],
        };
    }

    private static Inputs ReadInputs(BuildContext context, string name) =>
        JsonSerializer.Deserialize<Inputs>(File.ReadAllText(Path.Combine(context.ModuleDirectory, name)))
            ?? throw new InvalidDataException($"Invalid PhysX SDK source list: {name}");

    private sealed record Inputs(string[] IncludePaths, string[] Sources);
}
