using BuildTool.ProjectModel;
using Xunit;

namespace BuildTool.Tests;

public sealed class ThirdPartyTests
{
    [Fact]
    public async Task DiscoversThirdPartyAndShowsSelectedFilesInSolution()
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.Module("Entry", "PrivateDependencies = [\"libe.Core\"],");
        (await fixture.GenerateAsync()).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(Path.Combine(fixture.Root, "libe.project.json"), "Test", "Windows", "x64");
        var dependency = project.Configurations[0].Modules["ThirdParty.fmt"];
        Assert.True(dependency.IsThirdParty);
        Assert.Equal("11.2.0", dependency.Definition.ThirdPartyVersion);
        Assert.Contains(dependency.Sources, path => Path.GetFileName(path) == "format.cc");
        var solution = System.Xml.Linq.XDocument.Load(fixture.SolutionPath);
        var folders = solution.Root!.Elements("Folder").ToDictionary(
            element => (string)element.Attribute("Name")!, StringComparer.Ordinal);
        Assert.Contains(folders["/ThirdParty/ThirdParty.fmt/"].Elements("File"),
            file => ((string)file.Attribute("Path")!).EndsWith("ThirdParty/fmt/LICENSE", StringComparison.Ordinal));
        Assert.Contains(folders["/ThirdParty/ThirdParty.fmt/"].Elements("File"),
            file => ((string)file.Attribute("Path")!).EndsWith("Fmt.ThirdParty.cs", StringComparison.Ordinal));
        Assert.Contains(folders["/ThirdParty/ThirdParty.fmt/src/"].Elements("File"),
            file => ((string)file.Attribute("Path")!).EndsWith("src/format.cc", StringComparison.Ordinal));
        Assert.Contains(folders["/ThirdParty/ThirdParty.fmt/include/fmt/"].Elements("File"),
            file => ((string)file.Attribute("Path")!).EndsWith("include/fmt/format.h", StringComparison.Ordinal));
        Assert.DoesNotContain("ThirdParty.fmt.vcxproj", File.ReadAllText(fixture.SolutionPath));
    }

    [Fact]
    public async Task RejectsWrongRuleBase()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Entry");
        var directory = Path.Combine(fixture.Root, "ThirdParty", "Bad");
        Directory.CreateDirectory(directory);
        File.WriteAllText(Path.Combine(directory, "Bad.ThirdParty.cs"), """
            using BuildTool.Rules;
            public sealed class Bad : ModuleRules
            {
                public override ModuleDefinition Evaluate(BuildContext context) => new()
                {
                    Id = "ThirdParty.Bad",
                    Role = ModuleRole.Runtime,
                };
            }
            """);
        (await fixture.GenerateAsync()).AssertFailure("matching rule base type");
    }
}
