using System.Xml.Linq;
using BuildTool.ProjectModel;
using Xunit;

namespace BuildTool.Tests;

public sealed class ThirdPartyTests
{
    [Fact]
    public async Task GeneratesCompiledThirdPartyAsNMakeProject()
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

        var solution = XDocument.Load(fixture.SolutionPath);
        var folder = solution.Root!.Elements("Folder").Single(element => (string?)element.Attribute("Name") == "/ThirdParty/");
        var entry = folder.Elements("Project").Single();
        Assert.Equal("fmt", (string?)entry.Attribute("DisplayName"));
        Assert.Equal("false", (string?)entry.Element("Build")?.Attribute("Project"));
        Assert.DoesNotContain(solution.Root.Elements("Folder"),
            element => ((string)element.Attribute("Name")!).Contains("ThirdParty.fmt", StringComparison.Ordinal));

        var path = Path.Combine(fixture.Root, ((string)entry.Attribute("Path")!).Replace('/', Path.DirectorySeparatorChar));
        var native = XDocument.Load(path);
        var ns = GenerationFixture.Ns;
        Assert.Equal("fmt", native.Descendants(ns + "ProjectName").Single().Value);
        Assert.All(native.Descendants(ns + "ConfigurationType"), value => Assert.Equal("Makefile", value.Value));
        Assert.All(native.Descendants(ns + "NMakeBuildCommandLine"), value =>
            Assert.Contains("--module ThirdParty.fmt", value.Value));
        Assert.All(native.Descendants(ns + "NMakeOutput"), value => Assert.EndsWith("ThirdParty.fmt.lib", value.Value));
        Assert.Empty(native.Descendants(ns + "ProjectReference"));
        Assert.Contains(native.Descendants(ns + "ClCompile"), value =>
            ((string?)value.Attribute("Include"))?.EndsWith(@"src\format.cc", StringComparison.Ordinal) == true);
        foreach (var name in new[]
        {
            "LICENSE", "Fmt.ThirdParty.cs",
        })
        {
            Assert.Contains(native.Descendants(ns + "None"), value =>
                ((string?)value.Attribute("Include"))?.EndsWith(name, StringComparison.Ordinal) == true);
        }

        static string[] Files(XDocument document) => document.Descendants()
            .Where(value => value.Name.LocalName is "ClCompile" or "ClInclude" or "None" && value.Attribute("Include") is not null)
            .Select(value => value.Name.LocalName + ":" + (string)value.Attribute("Include")!)
            .Order(StringComparer.Ordinal).ToArray();
        Assert.Equal(Files(native), Files(XDocument.Load(path + ".filters")));
    }

    [Fact]
    public async Task KeepsResourcesAsFoldersAndBrowsingSourcesExcludedFromCompilation()
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.Module("Entry", "PrivateDependencies = [\"ThirdParty.FreeType\", \"ThirdParty.stb\", \"ThirdParty.Abel\"],");
        (await fixture.GenerateAsync()).AssertSuccess();
        var solution = XDocument.Load(fixture.SolutionPath);
        var folders = solution.Root!.Elements("Folder").ToDictionary(
            element => (string)element.Attribute("Name")!, StringComparer.Ordinal);
        Assert.Equal(new[]
        {
            "FreeType", "stb",
        }, folders["/ThirdParty/"].Elements("Project").Select(value => (string)value.Attribute("DisplayName")!)
            .Order(StringComparer.Ordinal));
        Assert.Contains(folders["/ThirdParty/Abel/"].Elements("File"), value =>
            ((string)value.Attribute("Path")!).EndsWith("OFL.txt", StringComparison.Ordinal));
        Assert.Contains(folders["/ThirdParty/Abel/include/"].Elements("File"), value =>
            ((string)value.Attribute("Path")!).EndsWith("AbelRegular.inc", StringComparison.Ordinal));
        Assert.DoesNotContain(solution.Descendants("Project"), value =>
            ((string)value.Attribute("Path")!).Contains("ThirdParty.Abel", StringComparison.Ordinal));
        Assert.DoesNotContain(folders.Keys, name => name.StartsWith("/ThirdParty/ThirdParty.", StringComparison.Ordinal));

        var freeType = folders["/ThirdParty/"].Elements("Project").Single(value =>
            (string?)value.Attribute("DisplayName") == "FreeType");
        var path = Path.Combine(fixture.Root, ((string)freeType.Attribute("Path")!).Replace('/', Path.DirectorySeparatorChar));
        var native = XDocument.Load(path);
        var ns = GenerationFixture.Ns;
        var browsingSource = native.Descendants(ns + "ClCompile").Single(value =>
            ((string?)value.Attribute("Include"))?.EndsWith(@"src\base\ftobjs.c", StringComparison.Ordinal) == true);
        Assert.Equal(4, browsingSource.Elements(ns + "ExcludedFromBuild").Count());
        Assert.All(browsingSource.Elements(ns + "ExcludedFromBuild"), value => Assert.Equal("true", value.Value));
        var compiledSource = native.Descendants(ns + "ClCompile").Single(value =>
            ((string?)value.Attribute("Include"))?.EndsWith(@"src\base\ftbase.c", StringComparison.Ordinal) == true);
        Assert.Empty(compiledSource.Elements(ns + "ExcludedFromBuild"));
        Assert.Contains(native.Descendants(ns + "None"), value =>
            ((string?)value.Attribute("Include"))?.EndsWith("CMakeLists.txt", StringComparison.Ordinal) == true);
        Assert.Contains(native.Descendants(ns + "DisableSpecificWarnings"), value => value.Value.Contains("4267", StringComparison.Ordinal));
        Assert.Equal(native.Descendants().Count(value => value.Attribute("Include") is not null &&
            value.Name.LocalName is "ClCompile" or "ClInclude" or "None"), native.Descendants()
                .Where(value => value.Attribute("Include") is not null && value.Name.LocalName is "ClCompile" or "ClInclude" or "None")
                .Select(value => (string)value.Attribute("Include")!).Distinct(StringComparer.OrdinalIgnoreCase).Count());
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
