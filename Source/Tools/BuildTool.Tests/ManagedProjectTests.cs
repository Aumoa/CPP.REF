using System.Xml.Linq;
using BuildTool.Execution;
using BuildTool.Generation;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;

namespace BuildTool.Tests;

public sealed class ManagedProjectTests
{
    private static string Platform => OperatingSystem.IsWindows() ? "Windows" : OperatingSystem.IsMacOS() ? "MacOS" : "Linux";
    private static string Architecture => OperatingSystem.IsMacOS() ? "arm64" : "x64";

    [Fact]
    public void SceneEventSchemasDistinguishOrderedFieldsAndRejectDuplicates()
    {
        using var fixture = new GenerationFixture();
        var path = Path.Combine(fixture.Root, "Events.json");
        SceneEventContract Read(string fields)
        {
            File.WriteAllText(path, $$"""
                { "Progress": { {{fields}} } }
                """);
            return Assert.Single(SceneEventContract.Read(path));
        }

        var original = Read(" \"First\": \"int\", \"Second\": \"int\"");
        var reordered = Read("\"Second\":\"int\",\"First\":\"int\"");
        Assert.Equal(original.Id, reordered.Id);
        Assert.NotEqual(original.Schema, reordered.Schema);
        Assert.NotEqual(original.Schema, Read("\"First\":\"int\",\"Second\":\"float\"").Schema);
        Assert.Throws<InvalidOperationException>(() => Read("\"First\":\"int\",\"First\":\"bool\""));
    }

    private static string Core(GenerationFixture fixture, string settings = "", string ruleSetup = "")
    {
        var path = fixture.Module("CoreObject", settings, ruleSetup: ruleSetup);
        File.WriteAllText(path, File.ReadAllText(path).Replace("test.CoreObject", "libe.CoreObject"));
        WriteSource(fixture, "CoreObject", "Object.cs", """
            namespace libe;

            public abstract class Object
            {
            }
            """);
        return path;
    }

    private static async Task<EvaluatedProject> LoadAsync(GenerationFixture fixture)
    {
        (await fixture.GenerateAsync()).AssertSuccess();
        return await EvaluatedProject.LoadAsync(fixture.ManifestPath, "Test", Platform, Architecture);
    }

    private static string WriteSource(GenerationFixture fixture, string module, string name, string content)
    {
        var path = Path.Combine(fixture.Root, "Source", "Runtime", module, "Scripts", name);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        File.WriteAllText(path, content);
        return path;
    }

    private sealed class BindingLoadContext(string assemblyPath) : System.Runtime.Loader.AssemblyLoadContext(isCollectible: true)
    {
        private readonly System.Runtime.Loader.AssemblyDependencyResolver m_resolver = new(assemblyPath);

        protected override System.Reflection.Assembly? Load(System.Reflection.AssemblyName name)
        {
            var path = m_resolver.ResolveAssemblyToPath(name);
            if (path is null)
            {
                return null;
            }
            using var stream = File.OpenRead(path);
            return LoadFromStream(stream);
        }
    }

    private const string Mapping = """
        BindingMappings =
        [
            new()
            {
                NativeType = "example::Value",
                ManagedType = "Example.Value",
                ProviderModule = "libe.CoreObject",
                NativeHeader = "Value.h",
                NativeBoundaryType = "example::ValueBoundary",
                ManagedBoundaryType = "Example.Value",
                NativeToBoundary = "example::ToBoundary",
                NativeFromBoundary = "example::FromBoundary",
                ManagedToBoundary = "Example.Convert.ToBoundary",
                ManagedFromBoundary = "Example.Convert.FromBoundary",
                Ownership = BindingOwnership.Value,
                Forms = BindingValueForms.Value | BindingValueForms.ReturnValue,
                InputFiles = ["Public/CoreObject.h"],
            },
        ],
        """;

    [Fact]
    public async Task PairsFollowCoreObjectTransitivelyAndCoreIsTheOnlyException()
    {
        using var fixture = new GenerationFixture();
        fixture.Module("Plain");
        Core(fixture, Mapping);
        var source = WriteSource(fixture, "CoreObject", "Value.cs", """
            namespace Example;

            public struct Value
            {
                public float X;
            }
            """);
        fixture.Module("Middle", "PublicDependencies = [\"libe.CoreObject\", \"test.Plain\"],");
        fixture.Module("Entry", "PublicDependencies = [\"test.Middle\"], ManagedReferences = [\"test.Middle\"],");
        var project = await LoadAsync(fixture);
        var pairs = ManagedProjectModel.Create(project, project.Configurations[0]);
        Assert.Equal(3, pairs.Length);
        var core = Assert.Single(pairs, pair => pair.Module.Id == "libe.CoreObject");
        Assert.Equal("libe.Core", core.AssemblyName);
        Assert.Contains(source, core.Sources);
        Assert.Equal(new[]
        {
            "libe.CoreObject", "test.Middle",
        }, pairs.Single(pair => pair.Module.Id == "test.Entry").References);
        var xml = XDocument.Load(Path.Combine(fixture.Root, "Artifacts", "Generated", "Bindings", "Test", "Windows", "x64",
            "Projects", "libe.CoreObject", "libe.Core.Script.csproj"));
        Assert.Equal("libe", xml.Descendants("RootNamespace").Single().Value);
        Assert.Contains(xml.Descendants("Compile"), item => item.Attribute("Include")!.Value.EndsWith("Value.cs"));
        Assert.Contains(xml.Descendants("Compile"), item => item.Attribute("Include")!.Value.EndsWith("/**/*.cs"));
        var solution = XDocument.Load(fixture.SolutionPath);
        var managed = solution.Descendants("Project").Where(item => item.Attribute("Path")!.Value.EndsWith(".Script.csproj")).ToArray();
        Assert.Equal(3, managed.Length);
        Assert.All(managed, item => Assert.Equal("false", item.Element("Build")!.Attribute("Project")!.Value));
        Assert.All(managed, item => Assert.Equal("/Engine/Runtime/", item.Parent!.Attribute("Name")!.Value));
    }

    [Fact]
    public async Task MappingManifestTracksInputsAndGenerationPreservesTimestamps()
    {
        using var fixture = new GenerationFixture();
        Core(fixture, Mapping);
        fixture.Module("Entry", "PublicDependencies = [\"libe.CoreObject\"],");
        var project = await LoadAsync(fixture);
        ManagedProjectGenerator.Generate(project);
        var pair = ManagedProjectModel.Create(project, project.Configurations[0]).Single(item => item.Module.Id == "libe.CoreObject");
        var manifest = Path.Combine(ManagedPaths.GeneratedDirectory(project, BuildConfiguration.Debug, pair), "BindingMappings.json");
        var original = File.ReadAllText(manifest);
        var timestamp = File.GetLastWriteTimeUtc(manifest);
        ManagedProjectGenerator.Generate(project);
        Assert.Equal(timestamp, File.GetLastWriteTimeUtc(manifest));
        File.AppendAllText(Path.Combine(fixture.Root, "Source", "Runtime", "CoreObject", "Public", "CoreObject.h"), "// changed");
        ManagedProjectGenerator.Generate(project);
        Assert.NotEqual(original, File.ReadAllText(manifest));
        Assert.Contains("example::Value", File.ReadAllText(manifest));
    }

    [Theory]
    [InlineData("ManagedReferences = [\"test.Missing\"],", "Unknown managed provider")]
    [InlineData("ManagedReferences = [\"test.Plain\"],", "Unknown managed provider")]
    [InlineData("ManagedReferences = [\"test.Entry\"],", "cannot reference itself")]
    public async Task InvalidManagedDefinitionsFailBeforeWritingProjects(string settings, string error)
    {
        using var fixture = new GenerationFixture();
        Core(fixture);
        fixture.Module("Plain");
        fixture.Module("Entry", "PublicDependencies = [\"libe.CoreObject\", \"test.Plain\"]," + settings);
        (await fixture.GenerateAsync()).AssertFailure(error);
        Assert.False(File.Exists(fixture.SolutionPath));
    }

    [Theory]
    [InlineData("../../../../outside.cs", "escapes")]
    [InlineData("Scripts/Missing.cs", "Missing managed input")]
    public async Task RulesSourcePathsStillValidateOwnershipAndMissingExplicitFiles(string path, string error)
    {
        using var fixture = new GenerationFixture();
        Core(fixture, ruleSetup: $"ScriptsPath.Add(\"{path}\");");
        fixture.Module("Entry", "PublicDependencies = [\"libe.CoreObject\"],");
        (await fixture.GenerateAsync()).AssertFailure(error);
    }

    [Fact]
    public async Task RulesAddExtendsScriptsAndClearOverridesDefaultWithoutScanningOtherLocations()
    {
        using var fixture = new GenerationFixture();
        var rule = Core(fixture, ruleSetup: "ScriptsPath.Add(\"Extra\");");
        fixture.Module("Entry", "PublicDependencies = [\"libe.CoreObject\"],");
        var script = WriteSource(fixture, "CoreObject", "Default.cs", "// default source");
        var directory = Path.GetDirectoryName(rule)!;
        var extra = Path.Combine(directory, "Extra", "Custom.cs");
        Directory.CreateDirectory(Path.GetDirectoryName(extra)!);
        File.WriteAllText(extra, "// custom source");
        Directory.CreateDirectory(Path.Combine(directory, "Managed"));
        File.WriteAllText(Path.Combine(directory, "Managed", "Ignored.cs"), "invalid C#");
        var project = await LoadAsync(fixture);
        var pair = ManagedProjectModel.Create(project, project.Configurations[0]).Single(item => item.Module.Id == "libe.CoreObject");
        Assert.Equal(new[]
        {
            extra, script, Path.Combine(directory, "Scripts", "Object.cs"),
        }.Order(StringComparer.Ordinal), pair.Sources);
        File.WriteAllText(rule, File.ReadAllText(rule).Replace("ScriptsPath.Add(\"Extra\");",
            """
            ScriptsPath.Clear();
            ScriptsPath.Add("Extra");
            """));
        project = await LoadAsync(fixture);
        pair = ManagedProjectModel.Create(project, project.Configurations[0]).Single(item => item.Module.Id == "libe.CoreObject");
        Assert.Equal(new[]
        {
            extra,
        }, pair.Sources);
    }

    [Fact]
    public async Task DuplicateMappingsAndManagedCyclesAreRejected()
    {
        using var fixture = new GenerationFixture();
        Core(fixture, Mapping);
        var entry = fixture.Module("Entry", "PublicDependencies = [\"libe.CoreObject\"]," + Mapping.Replace("Public/CoreObject.h", "Public/Entry.h"));
        (await fixture.GenerateAsync()).AssertFailure("Duplicate native type mapping");
        File.WriteAllText(entry, File.ReadAllText(entry).Replace(Mapping.Replace("Public/CoreObject.h", "Public/Entry.h"), ""));
        var core = Path.Combine(fixture.Root, "Source", "Runtime", "CoreObject", "CoreObject.Module.cs");
        File.WriteAllText(core, File.ReadAllText(core).Replace(Mapping, "ManagedReferences = [\"test.Entry\"],"));
        (await fixture.GenerateAsync()).AssertFailure("Managed reference cycle");
    }

    [Theory]
    [InlineData("ProviderModule = \"libe.CoreObject\"", "ProviderModule = \"test.Missing\"", "Unknown managed provider")]
    [InlineData("BindingValueForms.Value | BindingValueForms.ReturnValue", "(BindingValueForms)32", "Invalid manual binding")]
    [InlineData("ManagedType = \"Example.Value\"", "ManagedType = \"Bad type name\"", "qualified managed type")]
    public async Task InvalidPublicMappingsAreDiagnosed(string original, string replacement, string error)
    {
        using var fixture = new GenerationFixture();
        Core(fixture, Mapping.Replace(original, replacement));
        fixture.Module("Entry", "PublicDependencies = [\"libe.CoreObject\"],");
        (await fixture.GenerateAsync()).AssertFailure(error);
    }

    [Fact]
    public async Task AuthoredSourceDiscoverySkipsOutputsAndNestedProjects()
    {
        using var fixture = new GenerationFixture();
        Core(fixture);
        fixture.Module("Entry", "PublicDependencies = [\"libe.CoreObject\"],");
        var source = WriteSource(fixture, "CoreObject", "Value.cs", """
            namespace Example;

            public struct Value
            {
                public float X;
            }
            """);
        WriteSource(fixture, "CoreObject", "obj/Ignored.cs", "invalid C#");
        var nested = WriteSource(fixture, "CoreObject", "Nested/Ignored.cs", "invalid C#");
        File.WriteAllText(Path.Combine(Path.GetDirectoryName(nested)!, "Nested.libeproj"), "{}");
        var project = await LoadAsync(fixture);
        Assert.Equal(new[]
        {
            Path.Combine(Path.GetDirectoryName(source)!, "Object.cs"), source,
        }, ManagedProjectModel.Create(project, project.Configurations[0]).Single(pair => pair.Module.Id == "libe.CoreObject").Sources);
    }

    [Fact]
    public void MissingTargetingPackIsDiagnosedWithoutFallback()
    {
        using var fixture = new GenerationFixture();
        var error = Assert.Throws<InvalidOperationException>(() => ManagedFramework.Discover(fixture.Root));
        Assert.Contains(".NET 11 targeting pack", error.Message);
    }

    [Theory]
    [InlineData(BuildConfiguration.Debug, true)]
    [InlineData(BuildConfiguration.DebugGame, false)]
    [InlineData(BuildConfiguration.Development, false)]
    [InlineData(BuildConfiguration.Release, false)]
    public async Task DirectCompilationPreservesFrameworkSymbolsDefaultsAndConfiguration(BuildConfiguration name, bool debug)
    {
        using var fixture = new GenerationFixture();
        Core(fixture);
        fixture.Module("Entry", "PublicDependencies = [\"libe.CoreObject\"],");
        var probeSource = WriteSource(fixture, "CoreObject", "Probe.cs", """
            #if !NET || !NET11_0 || !NET11_0_OR_GREATER || !NETCOREAPP || !TRACE
            #error Missing framework symbols
            #endif
            namespace Example;

            public static class Probe
            {
            #if DEBUG
                public const bool IsDebug = true;
            #else
                public const bool IsDebug = false;
            #endif
                public static Type RootType => typeof(Object);

                public static unsafe int Read(int* address)
                {
                    return *address;
                }

                public static Task<string> Label()
                {
                    List<string> words = ["hello", "world"];
                    return Task.FromResult(string.Join(" ", words));
                }
            }
            """);
        if (debug)
        {
            File.WriteAllText(probeSource, File.ReadAllText(probeSource), new System.Text.UTF8Encoding(encoderShouldEmitUTF8Identifier: true));
        }
        var project = await LoadAsync(fixture);
        var configuration = project.Configurations.Single(item => item.Name == name);
        var actions = await ManagedBuilder.PlanAsync(project, configuration, configuration.Modules.Values, CancellationToken.None);
        await NativeActionScheduler.ExecuteAsync(actions.Select(action => new NativeBuildAction(action.Output, action.Inputs,
            async token =>
            {
                await ManagedBuilder.ExecuteAsync(action, token);
            })).ToArray(), 2, CancellationToken.None);
        var binary = actions.Single(action => action.AssemblyName == "libe.Core").Output;
        using (var stream = File.OpenRead(Path.ChangeExtension(binary, ".pdb")))
        using (var provider = System.Reflection.Metadata.MetadataReaderProvider.FromPortablePdbStream(stream))
        {
            var reader = provider.GetMetadataReader();
            var document = reader.Documents.Select(handle => reader.GetDocument(handle))
                .Single(item => reader.GetString(item.Name) == probeSource);
            Assert.Equal(System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(probeSource)), reader.GetBlobBytes(document.Hash));
        }
        var context = new BindingLoadContext(binary);
        try
        {
            using var stream = File.OpenRead(binary);
            var assembly = context.LoadFromStream(stream);
            Assert.Equal(debug, assembly.GetType("Example.Probe")!.GetField("IsDebug")!.GetRawConstantValue());
            Assert.Same(assembly.GetType("libe.Object"),
                assembly.GetType("Example.Probe")!.GetProperty("RootType")!.GetValue(null));
            var label = (Task<string>)assembly.GetType("Example.Probe")!.GetMethod("Label")!.Invoke(null, null)!;
            Assert.Equal("hello world", await label);
            Assert.Equal(name.ToString(), assembly.GetCustomAttributesData()
                .Single(attribute => attribute.AttributeType.FullName == "System.Reflection.AssemblyConfigurationAttribute")
                .ConstructorArguments[0].Value);
        }
        finally
        {
            context.Unload();
        }
    }

    [Fact]
    public async Task SeparateBuildToolInvocationsReuseOutputsAfterToolAssemblyChanges()
    {
        using var fixture = new GenerationFixture();
        Core(fixture);
        fixture.Module("Entry", "PublicDependencies = [\"libe.CoreObject\"],");
        await LoadAsync(fixture);
        var artifacts = Path.Combine(fixture.Root, "Artifacts");
        Assert.StartsWith(Path.GetFullPath(fixture.Root) + Path.DirectorySeparatorChar, Path.GetFullPath(artifacts));
        Directory.Delete(artifacts, recursive: true);
        File.Delete(fixture.SolutionPath);
        var host = Path.GetFullPath(Path.Combine(System.Runtime.InteropServices.RuntimeEnvironment.GetRuntimeDirectory(),
            "..", "..", "..", OperatingSystem.IsWindows() ? "dotnet.exe" : "dotnet"));
        var testAssembly = typeof(ManagedProjectTests).Assembly.Location;
        var toolDirectory = Path.Combine(artifacts, "TestBuildTool");
        Directory.CreateDirectory(toolDirectory);
        foreach (var assembly in Directory.EnumerateFiles(Path.GetDirectoryName(testAssembly)!, "*.dll"))
        {
            File.Copy(assembly, Path.Combine(toolDirectory, Path.GetFileName(assembly)));
        }
        var toolAssembly = Path.Combine(toolDirectory, Path.GetFileName(typeof(ModuleRules).Assembly.Location));
        async Task<string> BuildAsync()
        {
            var environment = Environment.GetEnvironmentVariables().Cast<System.Collections.DictionaryEntry>()
                .ToDictionary(entry => (string)entry.Key, entry => (string)entry.Value!, StringComparer.OrdinalIgnoreCase);
            environment["DOTNET_CLI_TELEMETRY_SESSIONID"] = Guid.NewGuid().ToString();
            return await new NativeCommand(host,
            [
                "exec", "--runtimeconfig", Path.ChangeExtension(testAssembly, ".runtimeconfig.json"),
                "--depsfile", Path.ChangeExtension(testAssembly, ".deps.json"), toolAssembly,
                "build", "--project", fixture.Root, "--target", "Test", "--platform", Platform,
                "--architecture", Architecture, "--configuration", "Debug", "--jobs", "2",
            ], fixture.Root, environment, Utf8Output: true).RunAsync(CancellationToken.None);
        }
        Assert.Contains("2 managed", await BuildAsync());
        // Change the PE file's content hash without changing executable IL or its dependency paths.
        await File.AppendAllTextAsync(toolAssembly, "BuildTool assembly cache probe");
        Assert.Contains("0 tasks.", await BuildAsync());
        Assert.False(File.Exists(fixture.SolutionPath));
        Assert.Empty(Directory.EnumerateFiles(fixture.Root, "*.csproj", SearchOption.AllDirectories));
        Assert.Empty(Directory.EnumerateFiles(fixture.Root, "*.vcxproj", SearchOption.AllDirectories));
    }

    [Fact]
    public async Task TargetBuildCompilesAuthoredAndGeneratedManagedCodeAndRebuildsConsumers()
    {
        using var fixture = new GenerationFixture();
        Core(fixture);
        var source = WriteSource(fixture, "CoreObject", "Value.cs", """
            namespace Example;

            public struct Value
            {
                public float X;
            }
            """);
        fixture.Module("Entry", "PublicDependencies = [\"libe.CoreObject\"],");
        var entrySource = WriteSource(fixture, "Entry", "Usage.cs", """
            namespace Example;

            public class Usage : Object
            {
                public Value Data;
            }
            """);
        var project = await LoadAsync(fixture);
        var config = project.Configurations[0];
        var pairs = ManagedProjectModel.Create(project, config);
        ManagedProjectGenerator.Generate(project);
        var entry = pairs.Single(pair => pair.Module.Id == "test.Entry");
        File.WriteAllText(Path.Combine(ManagedPaths.GeneratedDirectory(project, config.Name, entry), "Fixture.g.cs"),
            """
            namespace Example;

            public class GeneratedValue
            {
                public Usage Data = new();
            }
            """);
        foreach (var pair in pairs)
        {
            File.Delete(ManagedPaths.ProjectPath(project, pair));
        }
        File.Delete(fixture.SolutionPath);
        using var output = new StringWriter();
        await NativeBuilder.ExecuteAsync(project, config.Name, "build", "default", null, 2, CancellationToken.None, output);
        Assert.Contains("2 managed", output.ToString());
        Assert.False(File.Exists(fixture.SolutionPath));
        Assert.All(pairs, pair => Assert.False(File.Exists(ManagedPaths.ProjectPath(project, pair))));
        Assert.DoesNotContain(Directory.EnumerateFiles(Path.Combine(fixture.Root, "Artifacts", "Obj"), "*", SearchOption.AllDirectories),
            path => Path.GetFileName(path) == "project.assets.json");
        Assert.All(pairs, pair => Assert.True(File.Exists(ManagedPaths.Binary(project, config.Name, pair))));
        var entryBinary = ManagedPaths.Binary(project, config.Name, entry);
        var context = new BindingLoadContext(entryBinary);
        try
        {
            using var stream = File.OpenRead(entryBinary);
            var assembly = context.LoadFromStream(stream);
            var usage = assembly.GetType("Example.Usage", throwOnError: true)!;
            Assert.Equal("libe.Object", usage.BaseType!.FullName);
            Assert.Equal("Example.Value", usage.GetField("Data")!.FieldType.FullName);
            Assert.NotNull(assembly.GetType("Example.GeneratedValue", throwOnError: true));
        }
        finally
        {
            context.Unload();
        }
        Assert.Empty(await ManagedBuilder.PlanAsync(project, config, config.Modules.Values, CancellationToken.None));
        File.AppendAllText(source, "\n// modified");
        Assert.Equal(2, (await ManagedBuilder.PlanAsync(project, config, config.Modules.Values, CancellationToken.None)).Length);
        var actions = await ManagedBuilder.PlanAsync(project, config, config.Modules.Values, CancellationToken.None);
        await NativeActionScheduler.ExecuteAsync(actions.Select(action => new NativeBuildAction(action.Output, action.Inputs,
            async token =>
            {
                await ManagedBuilder.ExecuteAsync(action, token);
            })).ToArray(), 2, CancellationToken.None);
        // Removing a generated source changes membership even without changing the project file.
        File.Delete(Path.Combine(ManagedPaths.GeneratedDirectory(project, config.Name, entry), "Fixture.g.cs"));
        Assert.Single(await ManagedBuilder.PlanAsync(project, config, config.Modules.Values, CancellationToken.None));
        var release = project.Configurations.Single(item => item.Name == BuildConfiguration.Release);
        var releaseActions = await ManagedBuilder.PlanAsync(project, release, release.Modules.Values, CancellationToken.None);
        await NativeActionScheduler.ExecuteAsync(releaseActions.Select(action => new NativeBuildAction(action.Output, action.Inputs,
            async token =>
            {
                await ManagedBuilder.ExecuteAsync(action, token);
            })).ToArray(), 2, CancellationToken.None);
        Assert.All(pairs, pair => Assert.True(File.Exists(ManagedPaths.Binary(project, release.Name, pair))));
        var validEntrySource = File.ReadAllText(entrySource);
        File.WriteAllText(entrySource, "not valid C#");
        var invalid = Assert.Single(await ManagedBuilder.PlanAsync(project, config, config.Modules.Values, CancellationToken.None));
        await Assert.ThrowsAsync<InvalidOperationException>(() => ManagedBuilder.ExecuteAsync(invalid, CancellationToken.None));
        Assert.False(File.Exists(invalid.Output));
        Assert.False(File.Exists(invalid.StatePath));
        File.WriteAllText(entrySource, validEntrySource);
        var recovery = Assert.Single(await ManagedBuilder.PlanAsync(project, config, config.Modules.Values, CancellationToken.None));
        using var cancelled = new CancellationTokenSource();
        cancelled.Cancel();
        await Assert.ThrowsAnyAsync<OperationCanceledException>(() => ManagedBuilder.ExecuteAsync(recovery, cancelled.Token));
        Assert.False(File.Exists(recovery.Output));
        Assert.False(File.Exists(recovery.StatePath));
        await ManagedBuilder.ExecuteAsync(recovery, CancellationToken.None);
        Assert.True(File.Exists(recovery.Output));
        await NativeBuilder.ExecuteAsync(project, config.Name, "clean", "default", null, 1, CancellationToken.None, output);
        Assert.All(pairs, pair => Assert.False(File.Exists(ManagedPaths.Binary(project, config.Name, pair))));
    }
    [Theory]
    [InlineData(BuildConfiguration.Debug)]
    [InlineData(BuildConfiguration.Release)]
    public async Task ReflectedClassesUseManualTypesAndInferCrossModuleBaseReferences(BuildConfiguration name)
    {
        using var fixture = new GenerationFixture();
        Core(fixture, """
            GenerateReflection = true,
            BindingMappings =
            [
                new()
                {
                    NativeType = "libe::ManualBase",
                    ManagedType = "Game.ScriptBase",
                    ProviderModule = "libe.CoreObject",
                    NativeHeader = "CoreObject.h",
                    InputFiles = ["Scripts/Manual.cs"],
                },
            ],
            """);
        WriteSource(fixture, "CoreObject", "Manual.cs", """
            namespace Game;

            public class ScriptBase : Object
            {
            }
            """);
        File.WriteAllText(Path.Combine(fixture.Root, "Source", "Runtime", "CoreObject", "Public", "CoreObject.h"), """
            namespace libe
            {
                LIBECLASS()
                class ManualBase
                {
                    GENERATED_BODY()
                };
            }
            """);
        fixture.Module("Middle", "GenerateReflection = true, PublicDependencies = [\"libe.CoreObject\"],");
        File.WriteAllText(Path.Combine(fixture.Root, "Source", "Runtime", "Middle", "Private", "Types.h"), """
            namespace game::play
            {
                LIBECLASS()
                class Intermediate : public ::libe::ManualBase
                {
                    GENERATED_BODY()
                };
            }
            """);
        fixture.Module("Entry", "GenerateReflection = true, PublicDependencies = [\"test.Middle\"],");
        var header = Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Public", "Entry.h");
        File.WriteAllText(header, """
            namespace game::play
            {
                LIBECLASS()
                class Player final : public Intermediate
                {
                    GENERATED_BODY()
                };
            }
            """);
        WriteSource(fixture, "Entry", "Player.cs", """
            namespace Game.Play;

            public partial class Player
            {
                public const int Marker = 7;
            }
            """);
        var project = await LoadAsync(fixture);
        var configuration = project.Configurations.Single(item => item.Name == name);
        var pairs = ManagedProjectModel.Create(project, configuration);
        ManagedProjectGenerator.Generate(project);
        var entry = pairs.Single(pair => pair.Module.Id == "test.Entry");
        Assert.Contains("test.Middle", entry.References);
        Assert.Empty(pairs.Single(pair => pair.Module.Id == "libe.CoreObject").Classes);
        foreach (var pair in pairs)
        {
            File.Delete(ManagedPaths.ProjectPath(project, pair));
        }
        File.Delete(fixture.SolutionPath);
        var actions = await ManagedBuilder.PlanAsync(project, configuration, configuration.Modules.Values, CancellationToken.None);
        await NativeActionScheduler.ExecuteAsync(actions.Select(action => new NativeBuildAction(action.Output, action.Inputs,
            async token =>
            {
                await ManagedBuilder.ExecuteAsync(action, token);
            })).ToArray(), 2, CancellationToken.None);
        Assert.All(pairs, pair => Assert.False(File.Exists(ManagedPaths.ProjectPath(project, pair))));
        var binary = ManagedPaths.Binary(project, name, entry);
        var context = new BindingLoadContext(binary);
        try
        {
            using var stream = File.OpenRead(binary);
            var assembly = context.LoadFromStream(stream);
            var type = assembly.GetType("Game.Play.Player", throwOnError: true)!;
            Assert.True(type.IsSealed);
            Assert.Equal(7, type.GetField("Marker")!.GetRawConstantValue());
            Assert.Equal("Game.Play.Intermediate", type.BaseType!.FullName);
            Assert.Equal("test.Middle", type.BaseType.Assembly.GetName().Name);
            Assert.Equal("Game.ScriptBase", type.BaseType.BaseType!.FullName);
            Assert.Equal("libe.Core", type.BaseType.BaseType.Assembly.GetName().Name);
            Assert.Equal("libe.Object", type.BaseType.BaseType.BaseType!.FullName);
            Assert.Empty(type.GetFields(System.Reflection.BindingFlags.Public | System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.DeclaredOnly));
            Assert.Empty(type.GetMethods(System.Reflection.BindingFlags.Public | System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.DeclaredOnly));
        }
        finally
        {
            context.Unload();
        }
        var generated = Path.Combine(ManagedPaths.GeneratedDirectory(project, name, entry), "Headers", "Public", "Entry.g.cs");
        var timestamp = File.GetLastWriteTimeUtc(generated);
        Assert.Empty(await ManagedBuilder.PlanAsync(project, configuration, configuration.Modules.Values, CancellationToken.None));
        Assert.Equal(timestamp, File.GetLastWriteTimeUtc(generated));
        File.WriteAllText(header, "#pragma once\n");
        File.Delete(Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Scripts", "Player.cs"));
        project = await EvaluatedProject.LoadAsync(fixture.ManifestPath, "Test", Platform, Architecture);
        configuration = project.Configurations.Single(item => item.Name == name);
        Assert.Single(await ManagedBuilder.PlanAsync(project, configuration, configuration.Modules.Values, CancellationToken.None));
        Assert.False(File.Exists(generated));
    }

    [Fact]
    public async Task ClassFilesFollowHeadersAndPreserveCommonInputsAndUnchangedFiles()
    {
        using var fixture = new GenerationFixture();
        Core(fixture);
        fixture.Module("Entry", "GenerateReflection = true, PublicDependencies = [\"libe.CoreObject\"],");
        var module = Path.Combine(fixture.Root, "Source", "Runtime", "Entry");
        var first = Path.Combine(module, "Public", "Nested", "Types.h");
        var second = Path.Combine(module, "Private", "Types.h");
        Directory.CreateDirectory(Path.GetDirectoryName(first)!);
        File.WriteAllText(first, """
            LIBECLASS()
            class First
            {
                GENERATED_BODY()
            };

            LIBECLASS()
            class Second
            {
                GENERATED_BODY()
            };
            """);
        File.WriteAllText(second, """
            LIBECLASS()
            class PrivateType
            {
                GENERATED_BODY()
            };
            """);
        var project = await LoadAsync(fixture);
        var configuration = project.Configurations.Single(item => item.Name == BuildConfiguration.Debug);
        var entry = ManagedProjectModel.Create(project, configuration).Single(pair => pair.Module.Id == "test.Entry");
        ManagedProjectGenerator.Generate(project);
        var directory = ManagedPaths.GeneratedDirectory(project, configuration.Name, entry);
        var firstOutput = Path.Combine(directory, "Headers", "Public", "Nested", "Types.g.cs");
        var secondOutput = Path.Combine(directory, "Headers", "Private", "Types.g.cs");
        Assert.Contains("class First", File.ReadAllText(firstOutput));
        Assert.Contains("class Second", File.ReadAllText(firstOutput));
        Assert.DoesNotContain("PrivateType", File.ReadAllText(firstOutput));
        Assert.Contains("class PrivateType", File.ReadAllText(secondOutput));
        Assert.True(File.Exists(Path.Combine(directory, "ModuleIdentity.g.cs")));
        Assert.True(File.Exists(Path.Combine(directory, "CompilationDefaults.g.cs")));

        var legacy = Path.Combine(directory, "ReflectedClasses.g.cs");
        File.WriteAllText(legacy, "invalid legacy output");
        var other = Path.Combine(directory, "Fixture.g.cs");
        File.WriteAllText(other, "// Other generator-owned input.");
        File.SetLastWriteTimeUtc(secondOutput, new DateTime(2001, 1, 1, 0, 0, 0, DateTimeKind.Utc));
        var timestamp = File.GetLastWriteTimeUtc(secondOutput);
        await ManagedBuilder.PlanAsync(project, configuration, configuration.Modules.Values, CancellationToken.None);
        Assert.False(File.Exists(legacy));
        Assert.Equal(timestamp, File.GetLastWriteTimeUtc(secondOutput));

        // A changed header only rewrites its own generated class file.
        File.WriteAllText(first, File.ReadAllText(first).Replace("class First", "class Renamed"));
        project = await EvaluatedProject.LoadAsync(fixture.ManifestPath, "Test", Platform, Architecture);
        configuration = project.Configurations.Single(item => item.Name == BuildConfiguration.Debug);
        await ManagedBuilder.PlanAsync(project, configuration, configuration.Modules.Values, CancellationToken.None);
        Assert.Contains("class Renamed", File.ReadAllText(firstOutput));
        Assert.Equal(timestamp, File.GetLastWriteTimeUtc(secondOutput));

        var renamed = Path.Combine(Path.GetDirectoryName(first)!, "Renamed.h");
        File.Move(first, renamed);
        File.Delete(second);
        project = await EvaluatedProject.LoadAsync(fixture.ManifestPath, "Test", Platform, Architecture);
        configuration = project.Configurations.Single(item => item.Name == BuildConfiguration.Debug);
        var actions = await ManagedBuilder.PlanAsync(project, configuration, configuration.Modules.Values, CancellationToken.None);
        Assert.False(File.Exists(firstOutput));
        Assert.False(File.Exists(secondOutput));
        Assert.True(File.Exists(Path.Combine(directory, "Headers", "Public", "Nested", "Renamed.g.cs")));
        Assert.True(File.Exists(other));
        foreach (var action in actions)
        {
            await ManagedBuilder.ExecuteAsync(action, CancellationToken.None);
        }
        var binary = ManagedPaths.Binary(project, configuration.Name, entry);
        var context = new BindingLoadContext(binary);
        try
        {
            using var stream = File.OpenRead(binary);
            var assembly = context.LoadFromStream(stream);
            Assert.NotNull(assembly.GetType("Renamed"));
            Assert.NotNull(assembly.GetType("Second"));
            Assert.Null(assembly.GetType("First"));
            Assert.Null(assembly.GetType("PrivateType"));
        }
        finally
        {
            context.Unload();
        }
    }

    [Fact]
    public async Task ConflictingHeaderOutputNamesAreDiagnosed()
    {
        using var fixture = new GenerationFixture();
        Core(fixture);
        fixture.Module("Entry", "GenerateReflection = true, PublicDependencies = [\"libe.CoreObject\"],");
        var root = Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Public");
        File.WriteAllText(Path.Combine(root, "Types.h"), """
            LIBECLASS()
            class First
            {
                GENERATED_BODY()
            };
            """);
        File.WriteAllText(Path.Combine(root, "Types.hpp"), """
            LIBECLASS()
            class Second
            {
                GENERATED_BODY()
            };
            """);
        (await fixture.GenerateAsync()).AssertFailure("Binding output collision");
    }

    [Theory]
    [InlineData("Missing", "No managed type mapping for base")]
    [InlineData("libe::Unknown", "No managed type mapping for base")]
    public async Task UnmappedBaseTypesAreDiagnosedBeforeProjectWrites(string baseType, string message)
    {
        using var fixture = new GenerationFixture();
        Core(fixture);
        fixture.Module("Entry", "GenerateReflection = true, PublicDependencies = [\"libe.CoreObject\"],");
        File.WriteAllText(Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Public", "Entry.h"), $$"""
            LIBECLASS()
            class Entry : public {{baseType}}
            {
                GENERATED_BODY()
            };
            """);
        (await fixture.GenerateAsync()).AssertFailure(message);
        Assert.False(File.Exists(fixture.SolutionPath));
    }

    [Fact]
    public async Task TypeOnlyMappingsValidateTheManagedProviderWithoutInventingConverters()
    {
        using var fixture = new GenerationFixture();
        Core(fixture, """
            BindingMappings =
            [
                new()
                {
                    NativeType = "example::Missing",
                    ManagedType = "Example.Missing",
                    ProviderModule = "libe.CoreObject",
                    NativeHeader = "CoreObject.h",
                },
            ],
            """);
        fixture.Module("Entry", "PublicDependencies = [\"libe.CoreObject\"],");
        var project = await LoadAsync(fixture);
        var configuration = project.Configurations[0];
        var actions = await ManagedBuilder.PlanAsync(project, configuration, configuration.Modules.Values, CancellationToken.None);
        var action = actions.Single(item => item.AssemblyName == "libe.Core");
        var error = await Assert.ThrowsAsync<InvalidOperationException>(() => ManagedBuilder.ExecuteAsync(action, CancellationToken.None));
        Assert.Contains("Manual binding type Example.Missing", error.Message);
        Assert.False(File.Exists(action.Output));
        Assert.False(File.Exists(action.StatePath));
    }

    [Theory]
    [InlineData("libe::WeakPtr<libe::Object>", "", "No callable value mapping")]
    [InlineData("libe::SharedPtr<double>", "", "No Object mapping")]
    [InlineData("libe::SharedRef<const libe::Object>", "", "No Object mapping")]
    [InlineData("double", "", "No callable value mapping")]
    [InlineData("game::Value", "", "No callable value mapping")]
    [InlineData("game::Value", "typeOnly", "complete value converters")]
    [InlineData("game::Value", "noSize", "BoundarySize")]
    [InlineData("game::Value", "noReturn", "ReturnValue")]
    [InlineData("game::Value", "cleanup", "resource cleanup")]
    public async Task UnsupportedValueMappingsAreDiagnosedAtTheFunction(string valueType, string kind, string message)
    {
        using var fixture = new GenerationFixture();
        var valueMapping = kind.Length == 0 ? "" : """
            new()
            {
                NativeType = "game::Value",
                ManagedType = "Example.Value",
                ProviderModule = "libe.CoreObject",
                NativeHeader = "Value.h",
            CONVERTERS
            },
            """.Replace("CONVERTERS", kind == "typeOnly" ? "" : $$"""
                NativeBoundaryType = "WireValue",
                ManagedBoundaryType = "Example.WireValue",
                NativeToBoundary = "ToWire",
                NativeFromBoundary = "FromWire",
                ManagedToBoundary = "Example.Convert.ToWire",
                ManagedFromBoundary = "Example.Convert.FromWire",
                BoundarySize = {{(kind == "noSize" ? 0 : 4)}},
                Forms = BindingValueForms.Value{{(kind == "noReturn" ? "" : " | BindingValueForms.ReturnValue")}},
                {{(kind == "cleanup" ? "NativeCleanup = \"FreeWire\"," : "")}}
                """);
        Core(fixture, $$"""
            BindingMappings =
            [
                new()
                {
                    NativeType = "libe::Object",
                    ManagedType = "libe.Object",
                    ProviderModule = "libe.CoreObject",
                    NativeHeader = "Object.h",
                    IsObject = true,
                },
                {{valueMapping}}
            ],
            """);
        fixture.Module("Entry", "GenerateReflection = true, PublicDependencies = [\"libe.CoreObject\"],");
        File.WriteAllText(Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Public", "Entry.h"), $$"""
            LIBECLASS()
            class Entry : public libe::Object
            {
                GENERATED_BODY()
            public:
                LIBEFUNCTION() {{valueType}} Echo({{valueType}} value);
            };
            """);
        var result = await fixture.GenerateAsync();
        result.AssertFailure(message);
        result.AssertFailure("Public/Entry.h:6:");
    }

    [Fact]
    public async Task MemberBindingsRequireObjectAncestry()
    {
        using var fixture = new GenerationFixture();
        Core(fixture);
        fixture.Module("Entry", "GenerateReflection = true, PublicDependencies = [\"libe.CoreObject\"],");
        File.WriteAllText(Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Public", "Entry.h"), """
            LIBECLASS()
            class Entry
            {
                GENERATED_BODY()
            public:
                LIBEFUNCTION() void Execute();
            };
            """);
        var result = await fixture.GenerateAsync();
        result.AssertFailure("Public/Entry.h:6:");
        result.AssertFailure("Object-derived class");
        Assert.False(File.Exists(fixture.SolutionPath));
    }

    [Theory]
    [InlineData("final", "int", "Cannot override final")]
    [InlineData("", "float", "Inherited virtual overloads")]
    public async Task UnsupportedVirtualInheritanceIsDiagnosed(string qualifier, string parameter, string error)
    {
        using var fixture = new GenerationFixture();
        Core(fixture, """
            BindingMappings =
            [
                new()
                {
                    NativeType = "libe::Object",
                    ManagedType = "libe.Object",
                    ProviderModule = "libe.CoreObject",
                    NativeHeader = "CoreObject.h",
                    IsObject = true,
                },
            ],
            """);
        fixture.Module("Entry", "GenerateReflection = true, PublicDependencies = [\"libe.CoreObject\"],");
        File.WriteAllText(Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Public", "Entry.h"), $$"""
            namespace game
            {
                LIBECLASS()
                class Base : public libe::Object
                {
                    GENERATED_BODY()
                public:
                    LIBEFUNCTION()
                    virtual int Execute(int value) {{qualifier}};
                };

                LIBECLASS()
                class Derived : public Base
                {
                    GENERATED_BODY()
                public:
                    LIBEFUNCTION()
                    virtual int Execute({{parameter}} value);
                };
            }
            """);
        (await fixture.GenerateAsync()).AssertFailure(error);
        Assert.False(File.Exists(fixture.SolutionPath));
    }

    [Fact]
    public async Task GeneratedManagedNameCollisionsAreDiagnosed()
    {
        using var fixture = new GenerationFixture();
        Core(fixture);
        fixture.Module("Entry", "GenerateReflection = true, PublicDependencies = [\"libe.CoreObject\"],");
        File.WriteAllText(Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Public", "Entry.h"), """
            namespace game
            {
                LIBECLASS()
                class Player
                {
                    GENERATED_BODY()
                };
            }
            namespace Game
            {
                LIBECLASS()
                class Player
                {
                    GENERATED_BODY()
                };
            }
            """);
        (await fixture.GenerateAsync()).AssertFailure("Managed type name collision");
        Assert.False(File.Exists(fixture.SolutionPath));
    }

}
