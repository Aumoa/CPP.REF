using System.Globalization;
using System.IO.Compression;
using System.Text.RegularExpressions;
using BuildTool.Execution;
using BuildTool.Installations;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;

namespace BuildTool.Tests;

public sealed class NativeBuildTests
{
    private sealed class AndroidNdkFactAttribute : FactAttribute
    {
        public AndroidNdkFactAttribute(bool package = false)
        {
            if (string.IsNullOrWhiteSpace(Environment.GetEnvironmentVariable("NDK_HOME")))
            {
                Skip = "Set NDK_HOME to run the Android cross-build test.";
            }
            else if (package && (Environment.GetEnvironmentVariable("ANDROID_HOME") is not { } sdk ||
                !File.Exists(Path.Combine(sdk, "platforms", "android-36", "android.jar")) ||
                !Directory.Exists(Path.Combine(sdk, "build-tools", "36.0.0")) ||
                !Directory.Exists(Environment.GetEnvironmentVariable("JAVA_HOME"))))
            {
                Skip = "Android APK tests require SDK 36, Build Tools 36.0.0 and JAVA_HOME.";
            }
        }
    }

    [AndroidNdkFact]
    public async Task AndroidNdkLinksAnArm64ExecutableFromAnArchive()
    {
        // Keep the fixture's spaces and non-ASCII characters through response files and depfiles.
        using var fixture = new GenerationFixture();
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        var library = fixture.Module("Library");
        var entry = fixture.Module("Entry", "PrivateDependencies = [\"test.Library\"],");
        File.WriteAllText(Path.Combine(Path.GetDirectoryName(library)!, "Private", "Library.cpp"), """
            #include <android/api-level.h>

            static_assert(__ANDROID_API__ == 26);

            int Probe()
            {
                return 0;
            }
            """);
        File.WriteAllText(Path.Combine(Path.GetDirectoryName(entry)!, "Private", "Entry.cpp"), """
            int Probe();

            int main()
            {
                return Probe();
            }
            """);

        var project = await EvaluatedProject.LoadAsync(fixture.WriteDefinitions(), "Test", "Android", "arm64");
        Task<BuildResult> Build() => NativeBuilder.ExecuteAsync(project, BuildConfiguration.Debug, "build",
            "default", null, 2, default, TextWriter.Null);
        await Build();
        var path = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", "Android", "arm64", "Debug", "test.Entry", "test.Entry");
        using (var reader = new BinaryReader(File.OpenRead(path)))
        {
            Assert.Equal(0x464c457fu, reader.ReadUInt32());
            reader.BaseStream.Position = 18;
            Assert.Equal(183, reader.ReadUInt16()); // ELF e_machine = EM_AARCH64
        }

        Assert.Equal(new BuildResult(0, 0, 0), await Build());
    }

    [AndroidNdkFact(package: true)]
    public async Task AndroidPackagePublishesOnlySignedActivityAndPreservesItOnMissingExport()
    {
        using var fixture = new GenerationFixture();
        fixture.Manifest["owner"] = "Game";
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "WindowedExecutable";
        var entry = fixture.Module("Entry", "SystemLibraries = [\"android\"],");
        var source = Path.Combine(Path.GetDirectoryName(entry)!, "Private", "Entry.cpp");
        File.WriteAllText(source, """
            #include <android/native_activity.h>

            extern "C" void ANativeActivity_onCreate(ANativeActivity* activity, void*, size_t)
            {
                ANativeActivity_finish(activity);
            }
            """);
        var project = await EvaluatedProject.LoadAsync(fixture.WriteDefinitions(), "Test", "Android", "arm64");
        Task<BuildResult> Package() => NativeBuilder.ExecuteAsync(project, BuildConfiguration.Development,
            "package", "default", null, 2, default, TextWriter.Null);

        await Package();
        var directory = Path.Combine(fixture.Root, "Artifacts", "Packages", "Test", "Android", "arm64", "Development");
        var apk = Assert.Single(Directory.GetFiles(directory));
        Assert.Equal("Test-development.apk", Path.GetFileName(apk));
        using (var archive = ZipFile.OpenRead(apk))
        {
            Assert.NotNull(archive.GetEntry("AndroidManifest.xml"));
            var library = Assert.Single(archive.Entries, item => item.FullName == "lib/arm64-v8a/libmain.so");
            Assert.Equal(library.Length, library.CompressedLength);
        }

        var published = File.ReadAllBytes(apk);
        File.WriteAllText(source, """
            int main()
            {
                return 0;
            }
            """);
        var failure = await Assert.ThrowsAsync<InvalidOperationException>(() => Package());
        Assert.Contains("ANativeActivity_onCreate", failure.Message);
        Assert.Equal(published, File.ReadAllBytes(apk));
    }

    [Fact]
    public void RuntimeAssetPathsStayInsideTheOwningAssetsDirectory()
    {
        using var fixture = new GenerationFixture();
        var assets = Path.Combine(fixture.Root, "Assets");
        var config = Path.Combine(assets, "Config");
        Directory.CreateDirectory(config);
        var settings = Path.Combine(config, "settings.txt");
        File.WriteAllText(settings, "runtime settings");

        var module = Path.Combine(fixture.Root, "Source", "Entry");
        var resolved = NativeBuilder.ResolveRuntimeAsset(fixture.Root, module, "test.Entry", "Config/settings.txt");
        var legacy = NativeBuilder.ResolveRuntimeAsset(fixture.Root, module, "test.Entry", "../../Assets/Config/settings.txt");
        Assert.Equal(resolved, legacy);
        Assert.Equal((settings, Path.Combine("Assets", "Config", "settings.txt")), resolved);
        string[] invalidPaths =
        [
            settings, "C:settings.txt", "Config/../settings.txt", "Config/.. /settings.txt",
            "../Assets/Config/settings.txt", "../../Assets/Config/../settings.txt", "../../Other/Config/settings.txt",
        ];
        foreach (var invalid in invalidPaths)
        {
            Assert.Throws<InvalidOperationException>(() => NativeBuilder.ResolveRuntimeAsset(fixture.Root, module, "test.Entry", invalid));
        }

        var nested = Path.Combine(config, "Nested.libeproj");
        File.WriteAllText(nested, "{}");
        var failure = Assert.Throws<InvalidOperationException>(
            () => NativeBuilder.ResolveRuntimeAsset(fixture.Root, module, "test.Entry", "Config/settings.txt"));
        Assert.Contains("nested project", failure.Message);
        File.Delete(nested);

        using var otherProject = new GenerationFixture();
        var otherAssets = Path.Combine(otherProject.Root, "Assets");
        Directory.CreateDirectory(otherAssets);
        File.WriteAllText(Path.Combine(otherAssets, "other.txt"), "other project");
        var link = Path.Combine(assets, "Link");
        if (OperatingSystem.IsWindows())
        {
            using var junction = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("cmd.exe")
            {
                Arguments = $"/d /c mklink /j \"{link}\" \"{otherAssets}\"",
                UseShellExecute = false,
                CreateNoWindow = true,
            })!;
            junction.WaitForExit();
            Assert.Equal(0, junction.ExitCode);
        }
        else
        {
            Directory.CreateSymbolicLink(link, otherAssets);
        }
        try
        {
            var linked = Assert.Throws<InvalidOperationException>(
                () => NativeBuilder.ResolveRuntimeAsset(fixture.Root, module, "test.Entry", "Link/other.txt"));
            Assert.Contains("crosses a link", linked.Message);
        }
        finally
        {
            Directory.Delete(link);
        }
    }

    [Fact]
    public async Task ReleaseServerArchivesMatchingSymbolsBeforeReplacingPackage()
    {
        if (!OperatingSystem.IsWindows() && !OperatingSystem.IsLinux())
        {
            return;
        }

        using var fixture = new GenerationFixture(shortPath: true);
        fixture.Manifest["owner"] = "Game";
        var target = fixture.Targets["Targets/Test.Target.json"];
        target["outputKind"] = "Executable";
        target["type"] = "Server";
        using var engine = new GenerationFixture(shortPath: true);
        var support = engine.Module("Support", """RuntimeAssets = ["Licenses/engine.txt"],""");
        var nestedModule = Path.Combine(engine.Root, "Source", "Runtime", "Packages", "Common", "Support");
        var publicHeaders = Directory.CreateDirectory(Path.Combine(nestedModule, "Public")).FullName;
        var privateSources = Directory.CreateDirectory(Path.Combine(nestedModule, "Private")).FullName;
        var originalModule = Path.GetDirectoryName(support)!;
        File.Move(support, Path.Combine(nestedModule, "Support.Module.cs"));
        File.Move(Path.Combine(originalModule, "Public", "Support.h"), Path.Combine(publicHeaders, "Support.h"));
        File.Move(Path.Combine(originalModule, "Private", "Support.cpp"), Path.Combine(privateSources, "Support.cpp"));
        var licenses = Directory.CreateDirectory(Path.Combine(engine.Root, "Assets", "Licenses")).FullName;
        File.WriteAllText(Path.Combine(licenses, "engine.txt"), "engine license");

        var entry = fixture.Module("Entry", """
            RuntimeAssets = ["../../../Assets/Config/settings.txt"],
            PrivateDependencies = ["test.Support"],
            """);
        var config = Path.Combine(fixture.Root, "Assets", "Config");
        Directory.CreateDirectory(config);
        File.WriteAllText(Path.Combine(config, "settings.txt"), "runtime settings");
        var source = Path.Combine(Path.GetDirectoryName(entry)!, "Private", "Entry.cpp");
        File.WriteAllText(source, """
            int main()
            {
                return 0;
            }
            """);
        var platform = OperatingSystem.IsWindows() ? "Windows" : "Linux";
        var project = await EvaluatedProject.LoadAsync(fixture.WriteDefinitions(), "Test", platform, "x64",
            enginePath: engine.WriteDefinitions());
        Task<BuildResult> Package(string? output = null) => NativeBuilder.ExecuteAsync(project,
            BuildConfiguration.Release, "package", "default", null, 2, default, TextWriter.Null, output);
        var artifacts = Path.Combine(fixture.Root, "Artifacts");
        var partition = Path.Combine("Test", platform, "x64", "Release");
        var package = Path.Combine(artifacts, "Packages", partition);
        var symbols = Path.Combine(artifacts, "Symbols", partition);
        var binary = "test.Entry/test.Entry" + (OperatingSystem.IsWindows() ? ".exe" : "");
        var debug = "test.Entry/test.Entry" + (OperatingSystem.IsWindows() ? ".pdb" : ".debug");
        await Package();
        var archive = Assert.Single(Directory.GetDirectories(symbols));
        var manifest = File.ReadAllText(Path.Combine(archive, "manifest.json"));
        Assert.Equal(ActionCache.Hash(manifest), Path.GetFileName(archive));
        using var json = System.Text.Json.JsonDocument.Parse(manifest);
        string Hash(string path) => Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(path)));
        var deployed = Path.Combine(package, binary);
        var original = Path.Combine(artifacts, "Bin", partition, binary);
        Assert.Equal(Hash(deployed), json.RootElement.GetProperty("Package").GetProperty(binary).GetString());
        Assert.Equal(Hash(Path.Combine(archive, debug)), json.RootElement.GetProperty("Symbols").GetProperty(debug).GetString());
        Assert.False(File.Exists(Path.Combine(package, debug)));
        if (OperatingSystem.IsLinux())
        {
            Assert.True(new FileInfo(deployed).Length < new FileInfo(original).Length);
        }

        var custom = Path.Combine(artifacts, "Custom output");
        Assert.Equal(0, (await Package(custom)).Linked);
        Assert.Equal(Hash(deployed), Hash(Path.Combine(custom, binary)));
        Assert.Equal("runtime settings", File.ReadAllText(Path.Combine(custom, "test.Entry", "Assets", "Config", "settings.txt")));
        Assert.Equal("engine license", File.ReadAllText(Path.Combine(custom, "test.Entry", "Assets", "Licenses", "engine.txt")));
        Assert.Equal(archive, Assert.Single(Directory.GetDirectories(symbols)));

        // A damaged archive must not silently accompany a newly published package.
        var marker = Path.Combine(package, "previous.txt");
        File.WriteAllText(marker, "previous");
        File.AppendAllText(Path.Combine(archive, debug), "broken");
        await Assert.ThrowsAsync<InvalidDataException>(() => Package());
        Assert.True(File.Exists(marker));
        Assert.Equal(archive, Assert.Single(Directory.GetDirectories(symbols)));
    }

    [Fact]
    public async Task WindowsGameModulePublishesIndependentBuildsAndKeepsLastGoodVersion()
    {
        if (!OperatingSystem.IsWindows())
        {
            return;
        }

        using var fixture = new GenerationFixture(shortPath: true);
        fixture.Manifest["owner"] = "Game";
        var editor = fixture.Module("Entry", role: "Editor");
        var game = fixture.Module("Game");
        var target = fixture.Targets["Targets/Test.Target.json"];
        target["outputKind"] = "Executable";
        target["additionalModules"] = new System.Text.Json.Nodes.JsonArray("test.Game");
        target["nativeGameModule"] = "test.Game";
        var editorSource = Path.Combine(Path.GetDirectoryName(editor)!, "Private", "Entry.cpp");
        File.WriteAllText(editorSource, """
            #include <Windows.h>

            #if !LIBE_NATIVE_GAME_HOST
            #error The editor must export the runtime ABI.
            #endif
            extern "C" __declspec(dllexport) int GetRuntimeValue()
            {
                return 40;
            }

            int wmain(int argc, wchar_t** argv)
            {
                for (int index = 1; index < argc; ++index)
                {
                    const auto module = LoadLibraryW(argv[index]);
                    if (module == nullptr)
                    {
                        return 1;
                    }
                    const auto getValue = reinterpret_cast<int (*)()>(GetProcAddress(module, "GetGameValue"));
                    if (getValue == nullptr || getValue() != 40 + index || !FreeLibrary(module))
                    {
                        return 2;
                    }
                }
                return 0;
            }
            """);
        var gameSource = Path.Combine(Path.GetDirectoryName(game)!, "Private", "Game.cpp");
        void WriteGame(int value) => File.WriteAllText(gameSource, $$"""
            #ifdef LIBE_NATIVE_GAME_HOST
            #error The game module must import the runtime ABI.
            #endif
            extern "C" int GetRuntimeValue();
            extern "C" __declspec(dllexport) int GetGameValue()
            {
                return GetRuntimeValue() + {{value}};
            }
            """);

        WriteGame(1);
        var project = await EvaluatedProject.LoadAsync(fixture.WriteDefinitions(), "Test", "Windows", "x64");
        Task<BuildResult> Build(string? module = null, string operation = "build") =>
            NativeBuilder.ExecuteAsync(project, BuildConfiguration.Development, operation, "default", module, 2, default, TextWriter.Null);
        await Assert.ThrowsAsync<InvalidOperationException>(() => Build("test.Game"));
        Assert.Equal(new BuildResult(2, 0, 2), await Build());

        var bin = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", "Windows", "x64", "Development");
        var publication = Path.Combine(bin, "NativeGame", "test.Game");
        var pointer = Path.Combine(publication, "current.txt");
        BuildTool.Generation.VisualStudioGenerator.Generate(project);
        Assert.All(fixture.Project("Game").Descendants(GenerationFixture.Ns + "NMakeOutput"),
            element => Assert.EndsWith(Path.Combine("NativeGame", "test.Game", "current.txt"), element.Value, StringComparison.OrdinalIgnoreCase));
        string ReadPublishedDll() => Path.Combine(publication, File.ReadAllText(pointer).Trim());
        var first = ReadPublishedDll();
        var executable = Path.Combine(bin, "test.Entry", "test.Entry.exe");
        var hostHash = (await ActionCache.SnapshotAsync([executable], default))[executable];
        Assert.Equal(hostHash, File.ReadAllText(Path.Combine(Path.GetDirectoryName(first)!, "host.sha256")).Trim());

        var header = Path.Combine(Path.GetDirectoryName(editor)!, "Public", "Entry.h");
        var original = File.ReadAllText(header);
        var timestamp = File.GetLastWriteTimeUtc(header);
        File.WriteAllText(header, original + "struct ChangedLayout { double Value; };\n");
        File.SetLastWriteTimeUtc(header, timestamp);
        WriteGame(2);
        var mismatch = await Assert.ThrowsAsync<InvalidOperationException>(() => Build("test.Game"));
        Assert.Contains("rebuild the full editor target", mismatch.Message);
        Assert.Equal(first, ReadPublishedDll());
        File.WriteAllText(header, original);
        Assert.Equal(new BuildResult(1, 0, 1), await Build("test.Game"));
        var second = ReadPublishedDll();
        Assert.NotEqual(first, second);
        Assert.Equal(new BuildResult(0, 0, 0), await Build("test.Game"));
        Assert.Equal(second, ReadPublishedDll());
        Assert.Equal(hostHash, (await ActionCache.SnapshotAsync([executable], default))[executable]);
        await new NativeCommand(executable, [first, second], fixture.Root, new Dictionary<string, string>()).RunAsync(default);

        File.WriteAllText(gameSource, """
            extern "C" int MissingRuntimeValue();
            extern "C" __declspec(dllexport) int GetGameValue()
            {
                return MissingRuntimeValue();
            }
            """);
        await Assert.ThrowsAsync<NativeBuildFailedException>(() => Build("test.Game"));
        Assert.Equal(second, ReadPublishedDll());
        await new NativeCommand(executable, [first, second], fixture.Root, new Dictionary<string, string>()).RunAsync(default);

        WriteGame(2);
        using (File.OpenRead(first))
        {
            Assert.Equal(new BuildResult(1, 0, 1), await Build("test.Game"));
            Assert.True(File.Exists(first));
            Assert.True(File.Exists(Path.ChangeExtension(first, ".pdb")));
            Assert.True(File.Exists(second));
        }
        var recovered = ReadPublishedDll();
        File.Delete(Path.ChangeExtension(recovered, ".pdb"));
        Assert.Equal(new BuildResult(0, 0, 1), await Build("test.Game"));
        var republished = ReadPublishedDll();
        Assert.NotEqual(recovered, republished);
        Assert.False(Directory.Exists(Path.GetDirectoryName(first)));
        Assert.False(Directory.Exists(Path.GetDirectoryName(second)));
        Assert.True(File.Exists(recovered));
        Assert.True(File.Exists(Path.ChangeExtension(republished, ".pdb")));

        Assert.Equal(new BuildResult(0, 0, 0), await Build("test.Game", "clean"));
        Assert.Equal(republished, ReadPublishedDll());
        Assert.Equal(new BuildResult(1, 0, 1), await Build("test.Game", "rebuild"));
        Assert.NotEqual(republished, ReadPublishedDll());
        Assert.Equal(hostHash, (await ActionCache.SnapshotAsync([executable], default))[executable]);
    }

    [Fact]
    public async Task DebugGameUsesOneNativeAbiAcrossEngineAndGame()
    {
        using var engine = new GenerationFixture();
        var engineRule = engine.Module("Engine", """
            PrivateDefinitions = [$"RULE_{context.Configuration}", $"TARGET_{context.TargetConfiguration}"],
            """);
        engine.Targets["Targets/Test.Target.json"]["entryModule"] = "test.Engine";
        var engineManifest = engine.WriteDefinitions();
        var engineModule = Path.GetDirectoryName(engineRule)!;
        File.WriteAllText(Path.Combine(engineModule, "Public", "Engine.h"), """
            #pragma once
            #include <vector>
            std::vector<int> MakeValues();
            """);
        File.WriteAllText(Path.Combine(engineModule, "Private", "Engine.cpp"), """
            #include "Engine.h"
            #if !LIBE_BUILD_DEVELOPMENT || !LIBE_BUILD_DEBUG_GAME || !DO_CHECK || LIBE_BUILD_DEBUG || LIBE_BUILD_RELEASE
            #error Expected Development engine diagnostics
            #endif
            #if !RULE_Development || !TARGET_DebugGame || !defined(NDEBUG)
            #error Expected effective and target rule configurations and release STL
            #endif
            std::vector<int> MakeValues()
            {
                return { 41, 42 };
            }
            """);
        using var game = new GenerationFixture();
        game.Manifest["owner"] = "Game";
        var gameRule = game.Module("Entry", """
            PrivateDependencies = ["test.Engine"],
            PrivateDefinitions = [$"RULE_{context.Configuration}", $"TARGET_{context.TargetConfiguration}"],
            """);
        game.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        File.WriteAllText(Path.Combine(Path.GetDirectoryName(gameRule)!, "Private", "Entry.cpp"), """
            #include "Engine.h"
            #if !LIBE_BUILD_DEBUG || !LIBE_BUILD_DEBUG_GAME || !DO_CHECK || LIBE_BUILD_DEVELOPMENT || LIBE_BUILD_RELEASE
            #error Expected Debug game diagnostics
            #endif
            #if !RULE_Debug || !TARGET_DebugGame || !defined(NDEBUG)
            #error Expected effective and target rule configurations and release STL
            #endif
            int main()
            {
                const auto values = MakeValues();
                return values.size() == 2 && values[1] == 42 ? 0 : 1;
            }
            """);

        var platform = OperatingSystem.IsWindows() ? "Windows" : OperatingSystem.IsMacOS() ? "MacOS" : "Linux";
        var architecture = OperatingSystem.IsMacOS() ? "arm64" : "x64";
        var project = await EvaluatedProject.LoadAsync(game.WriteDefinitions(), "Test", platform, architecture,
            enginePath: engineManifest);
        var result = await NativeBuilder.ExecuteAsync(project, BuildConfiguration.DebugGame, "build", "default", null,
            2, default, TextWriter.Null);
        Assert.Equal(new BuildResult(2, 1, 1), result);
        var executable = Path.Combine(game.Root, "Artifacts", "Bin", "Test", platform, architecture,
            "DebugGame", "test.Entry", OperatingSystem.IsWindows() ? "test.Entry.exe" : "test.Entry");
        await new NativeCommand(executable, [], game.Root, new Dictionary<string, string>()).RunAsync(default);
    }

    [Fact]
    public void ParsesEscapedMakeDependenciesAndMsvcJson()
    {
        Assert.Equal(new[]
        {
            "/tmp/a b.cpp",
            "/tmp/c#d.h",
            "/tmp/$value.h",
            "/tmp/next.h"
        },
            DependencyFile.ReadMake("dependency_target: /tmp/a\\ b.cpp /tmp/c\\#d.h /tmp/$$value.h \\\n /tmp/next.h\n"));
        Assert.Equal(new[]
        {
            "C:\\SDK\\a.h",
            "C:\\Project with spaces\\b.h"
        }, DependencyFile.ReadMsvc("""
            {"Version":"1.2","Data":{"Includes":["C:\\SDK\\a.h","C:\\Project with spaces\\b.h"],"ImportedModules":[],"ImportedHeaderUnits":[]}}
            """));
        Assert.Throws<InvalidOperationException>(() => DependencyFile.ReadMake("broken"));
        Assert.Throws<InvalidOperationException>(() => DependencyFile.ReadMsvc("""
            {"Data":{"Includes":[],"ImportedModules":[{"Name":"std"}]}}
            """));
    }

    [Fact]
    public async Task CancellationTerminatesTheRunningNativeProcess()
    {
        var executable = OperatingSystem.IsWindows()
            ? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "cmd.exe") : "/bin/sleep";
        string[] arguments = OperatingSystem.IsWindows() ? ["/d", "/c", "ping -n 30 127.0.0.1 > nul"] : ["30"];
        using var cancellation = new CancellationTokenSource(TimeSpan.FromMilliseconds(200));
        var command = new NativeCommand(executable, arguments, Path.GetTempPath(), new Dictionary<string, string>());
        await Assert.ThrowsAnyAsync<OperationCanceledException>(() => command.RunAsync(cancellation.Token));
    }

    [Fact]
    public async Task DirectBuildTracksHeadersCommandsOutputsRemovalAndFailures()
    {
        const BuildConfiguration configuration = BuildConfiguration.Debug;
        using var fixture = new GenerationFixture();
        var leafRule = fixture.Module("Leaf");
        fixture.Module("Entry", "PrivateDependencies = [\"test.Leaf\"],");
        fixture.Module("Unused");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";
        var leaf = Path.GetDirectoryName(leafRule)!;
        var header = Path.Combine(leaf, "Public", "Leaf.h");
        var source = Path.Combine(leaf, "Private", "Leaf.cpp");
        var extra = Path.Combine(leaf, "Private", "Nested", "Leaf.cpp");
        Directory.CreateDirectory(Path.GetDirectoryName(extra)!);
        File.WriteAllText(header, "#pragma once\nconstexpr int kValue = 1;\nint GetValue();\n");
        File.WriteAllText(source, "#include \"Leaf.h\"\nint GetValue()\n{\n    return kValue;\n}\n");
        File.WriteAllText(extra, "int OtherValue()\n{\n    return 7;\n}\n");
        var entrySource = Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private", "Entry.cpp");
        File.WriteAllText(entrySource,
            "#include \"Leaf.h\"\nint main()\n{\n    return GetValue() == kValue ? 0 : 1;\n}\n");
        (await fixture.GenerateAsync()).AssertSuccess();
        var intDir = fixture.Project("Entry").Descendants(GenerationFixture.Ns + "PropertyGroup")
            .Single(group => group.Element(GenerationFixture.Ns + "IntDir") is not null &&
                group.Attribute("Condition")!.Value.Contains($"{configuration}|x64", StringComparison.Ordinal))
            .Element(GenerationFixture.Ns + "IntDir")!.Value;
        var ideDirectory = Path.GetFullPath(intDir.Replace("$(MSBuildThisFileDirectory)",
            Path.GetDirectoryName(fixture.ProjectPath("Entry"))! + Path.DirectorySeparatorChar).Replace('\\', Path.DirectorySeparatorChar));
        Directory.CreateDirectory(ideDirectory);
        var ideLogPath = Path.Combine(ideDirectory, "test.Entry.log");
        // Match Visual Studio's open log: native clean/rebuild must never delete IDE-owned state.
        using var ideLog = new FileStream(ideLogPath, FileMode.Create, FileAccess.ReadWrite, FileShare.ReadWrite);
        var platform = OperatingSystem.IsWindows() ? "Windows" : OperatingSystem.IsMacOS() ? "MacOS" : "Linux";
        var architecture = OperatingSystem.IsMacOS() ? "arm64" : "x64";
        var manifest = fixture.ManifestPath;
        var project = await EvaluatedProject.LoadAsync(manifest, "Test", platform, architecture);
        async Task<BuildResult> Build(string operation = "build", string? module = null)
        {
            using var output = new StringWriter(CultureInfo.InvariantCulture);
            var result = await NativeBuilder.ExecuteAsync(project, configuration, operation, "default", module, 2, CancellationToken.None, output);
            if (operation != "clean")
            {
                var log = output.ToString();
                var tasks = Regex.Matches(log, @"^\[(\d+)/(\d+)\] (Compile|Link) ([^\\/\r\n]+) \(\d+\.\d{2}s\)\r?$", RegexOptions.Multiline);
                var total = result.Compiled + result.Archived + result.Linked;
                Assert.Equal(total, tasks.Count);
                for (var i = 0; i < tasks.Count; i++)
                {
                    Assert.Equal((i + 1).ToString(CultureInfo.InvariantCulture), tasks[i].Groups[1].Value);
                    Assert.Equal(total.ToString(CultureInfo.InvariantCulture), tasks[i].Groups[2].Value);
                }

                Assert.Equal(result.Compiled, tasks.Count(task => task.Groups[3].Value == "Compile"));
                Assert.Equal(result.Archived + result.Linked, tasks.Count(task => task.Groups[3].Value == "Link"));
                Assert.DoesNotContain("Unused", log);
                Assert.Matches(@"Build complete: .* in \d+\.\d{2}s\.", log);
            }

            return result;
        }

        var concurrent = await Task.WhenAll(Build(), Build());
        Assert.Equal(3, concurrent.Sum(result => result.Compiled));
        Assert.Equal(1, concurrent.Sum(result => result.Archived));
        Assert.Equal(1, concurrent.Sum(result => result.Linked));
        var partition = Path.Combine("Test", platform, architecture, configuration.ToString());
        var binaries = Path.Combine(fixture.Root, "Artifacts", "Bin", partition);
        Assert.False(Directory.Exists(Path.Combine(binaries, "test.Unused")));
        var executable = Path.Combine(binaries, "test.Entry", "test.Entry" + (OperatingSystem.IsWindows() ? ".exe" : ""));
        await new NativeCommand(executable, [], fixture.Root, new Dictionary<string, string>()).RunAsync(CancellationToken.None);

        Assert.Equal(new BuildResult(0, 0, 0), await Build(module: "test.Leaf"));
        Assert.Equal(new BuildResult(0, 0, 0), await Build());
        var timestamp = File.GetLastWriteTimeUtc(header);
        File.WriteAllText(header, File.ReadAllText(header).Replace("kValue = 1", "kValue = 2"));
        File.SetLastWriteTimeUtc(header, timestamp);
        Assert.Equal(new BuildResult(2, 1, 1), await Build());
        File.AppendAllText(Path.Combine(fixture.Root, "Source", "Runtime", "Unused", "Public", "Unused.h"), "// unrelated content\n");
        Assert.Equal(new BuildResult(0, 0, 0), await Build());

        File.WriteAllText(leafRule, File.ReadAllText(leafRule).Replace("Role = ModuleRole.Runtime,", "Role = ModuleRole.Runtime,\n        PrivateDefinitions = [\"CHANGED_FLAG\"],"));
        project = await EvaluatedProject.LoadAsync(manifest, "Test", platform, architecture);
        Assert.Equal(2, (await Build()).Compiled);

        var objectRoot = Path.Combine(fixture.Root, "Artifacts", "Obj", partition);
        var objectExtension = OperatingSystem.IsWindows() ? ".obj" : ".o";
        var objects = Directory.GetFiles(Path.Combine(objectRoot, "test.Leaf"), "*" + objectExtension, SearchOption.AllDirectories);
        Assert.Equal(2, objects.Length);
        Assert.NotEqual(Path.GetFileName(objects[0]), Path.GetFileName(objects[1]));
        File.WriteAllText(objects[0], "corrupt object");
        Assert.Equal(1, (await Build()).Compiled);

        var original = File.ReadAllText(source);
        var originalExtra = File.ReadAllText(extra);
        File.WriteAllText(source, "#error MissingLeafDefinition\n");
        File.WriteAllText(extra, "#error MissingNestedLeafDefinition\n");
        File.AppendAllText(entrySource, "// recompile the independent entry object\n");
        using (var output = new StringWriter(CultureInfo.InvariantCulture))
        using (var error = new StringWriter(CultureInfo.InvariantCulture))
        {
            var exitCode = await Program.RunAsync(
            [
                "build", "--project", manifest, "--target", "Test", "--platform", platform,
                "--architecture", architecture, "--configuration", configuration.ToString(), "--jobs", "1",
            ], output, error, CancellationToken.None);
            Assert.Equal(1, exitCode);
            Assert.Contains("MissingLeafDefinition", error.ToString());
            Assert.Contains("MissingNestedLeafDefinition", error.ToString());
            Assert.Contains("1 compiled, 0 archived, 0 linked", output.ToString());
            Assert.Contains("2 failed, 2 skipped", output.ToString());
        }

        File.WriteAllText(source, original);
        File.WriteAllText(extra, originalExtra);
        Assert.Equal(new BuildResult(2, 1, 1), await Build());

        File.Delete(extra);
        project = await EvaluatedProject.LoadAsync(manifest, "Test", platform, architecture);
        await Build();
        var installation = await Installation.DiscoverAsync(platform, "default", CancellationToken.None);
        var archive = Path.Combine(binaries, "test.Leaf", installation.BinaryName("test.Leaf", false));
        var archiveTool = OperatingSystem.IsMacOS() ? "/usr/bin/ar" : installation.Tools[1];
        var list = new NativeCommand(archiveTool, OperatingSystem.IsWindows() ? ["/NOLOGO", "/LIST", archive] : ["t", archive],
            fixture.Root, installation.Environment);
        var members = (await list.RunAsync(CancellationToken.None)).Split('\n',
            StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        Assert.Single(members, member => member.EndsWith(objectExtension, StringComparison.OrdinalIgnoreCase));

        File.Delete(executable);
        Assert.Equal(new BuildResult(0, 0, 1), await Build());
        Assert.Equal(new BuildResult(0, 0, 0), await Build());
        var state = Directory.GetFiles(Path.Combine(objectRoot, "test.Entry"), "*.state.json", SearchOption.AllDirectories).Single();
        File.WriteAllText(state, "{}");
        Assert.Equal(1, (await Build()).Compiled);

        Assert.Equal(new BuildResult(0, 0, 0), await Build("clean"));
        Assert.False(Directory.Exists(binaries));
        Assert.False(Directory.Exists(objectRoot));
        Assert.True(File.Exists(ideLogPath));
        Assert.Equal(new BuildResult(1, 1, 0), await Build(module: "test.Leaf"));
        Assert.False(File.Exists(executable));
        Assert.Equal(new BuildResult(2, 1, 1), await Build("rebuild"));
        Assert.True(File.Exists(ideLogPath));
    }
}
