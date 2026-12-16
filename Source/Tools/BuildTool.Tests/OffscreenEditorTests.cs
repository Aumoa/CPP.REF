using BuildTool.Execution;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using System.Text.Json.Nodes;
using Xunit;
using Xunit.Abstractions;

namespace BuildTool.Tests;

public sealed class OffscreenEditorTests(ITestOutputHelper output)
{
    private const int Width = 1281;
    private const int Height = 720;

    [DesktopFact]
    [Trait("Category", "Graphics")]
    public async Task EditorWorkspaceHandlesInputAndRendersViews()
    {
        // Generated binding response-file paths are deeper than those of the small build fixtures.
        using var fixture = new GenerationFixture(shortPath: true);
        using var game = new GenerationFixture(shortPath: true);
        fixture.CopyEngineRuntime();
        var editor = fixture.CopyEngineEditor("EditorEngine");

        // Use the external game graph and the normal archive link path for registration.
        fixture.Targets["Targets/Test.Target.json"] = GenerationFixture.Target("Core", "libe.Core");
        game.Manifest["owner"] = "Game";
        var target = game.Targets["Targets/Test.Target.json"];
        target["outputKind"] = "Executable";
        target["entryModule"] = "libe.EditorEngine";
        target["scriptEntryPoint"] = "libe.EditorStartup";
        target["additionalModules"] = new JsonArray("test.PlayProbe", "test.Persistence", "test.SceneComponents", "test.GameScripts");
        target["managedGameModule"] = "test.GameScripts";
        await File.WriteAllTextAsync(Path.Combine(game.Root, "Events.json"), """
            { "Progress": { "Count": "int", "Ratio": "float", "Ready": "bool" } }
            """);
        var gameScriptRule = game.Module("GameScripts", """
            SceneEventContract = "../../../Events.json",
            PublicDependencies = ["libe.Engine"],
            ManagedReferences = ["libe.Engine"],
            """);
        var gameScriptDirectory = Path.GetDirectoryName(gameScriptRule)!;
        File.Delete(Path.Combine(gameScriptDirectory, "Private", "GameScripts.cpp"));
        File.Delete(Path.Combine(gameScriptDirectory, "Public", "GameScripts.h"));
        Directory.CreateDirectory(Path.Combine(gameScriptDirectory, "Scripts"));
        var gameScript = """
            using libe;

            namespace ReloadProbe;

            public sealed class Receiver : SceneEventActor
            {
                public override void BeginPlay()
                {
                    Listen<libe.Events.Progress>(value =>
                    {
                        if (Name == "Received" || value != new libe.Events.Progress(17, 0.375f, true))
                        {
                            throw new InvalidOperationException("Duplicate or incorrect scene event.");
                        }
                        Name = "Received";
                        Console.WriteLine("Received one typed event.");
                    });
                }
            }

            public sealed class ReloadActor : Actor
            {
                private const int Version = 1;
                private const string CallbackKey = "libe.reload-probe.callback";
                private static int s_plays;
                private int m_clicks;

                [Property]
                private int Speed { get; set; } = 4;

                public override void BeginPlay()
                {
                    if (Name == "Author")
                    {
                        Name = "Unsaved Script Actor";
                        Speed = 31;
                        return;
                    }

                    if (++s_plays != 1 || Speed != 31 || WorldPosition != new Vector3f(2, 3, 4) ||
                        AppDomain.CurrentDomain.GetData(CallbackKey) is not null)
                    {
                        throw new InvalidOperationException("Play reused state or lost unsaved scene values.");
                    }
                    AppDomain.CurrentDomain.SetData(CallbackKey, (Action)OnInput);
                    ((Action)AppDomain.CurrentDomain.GetData(CallbackKey)!)();
                    if (m_clicks != 1)
                    {
                        throw new InvalidOperationException("Play called its input callback more than once.");
                    }
                    Console.WriteLine($"Managed Play version {Version} reset static state and restored edit values.");
                }

                private void OnInput() => ++m_clicks;

                public override void EndPlay()
                {
                    AppDomain.CurrentDomain.SetData(CallbackKey, null);
                    Console.WriteLine($"Managed Play version {Version} released its callback.");
                }
            }
            """;
        await File.WriteAllTextAsync(Path.Combine(gameScriptDirectory, "Scripts", "ReloadActor.cs"), gameScript);
        var scriptVariants = Path.Combine(game.Root, "Artifacts", "ScriptVariants");
        Directory.CreateDirectory(scriptVariants);
        await File.WriteAllTextAsync(Path.Combine(scriptVariants, "Next.txt"),
            gameScript.Replace("Version = 1", "Version = 2", StringComparison.Ordinal)
                .Replace("Progress(17", "Progress(19", StringComparison.Ordinal));
        var refreshHeader = Path.Combine(game.Root, "Source", "Runtime", "Live", "Private", "LiveComponent.h");
        if (OperatingSystem.IsWindows())
        {
            target["additionalModules"]!.AsArray().Add("test.Live");
            target["nativeGameModule"] = "test.Live";
            game.Module("Live", """
                SceneEventContract = "../../../Events.json",
                PrivateDependencies = ["libe.Engine"],
                GenerateReflection = true,
                """);
            await File.WriteAllTextAsync(refreshHeader, """
                #pragma once

                #include "Component.h"
                #include "LiveComponent.generated.h"

                namespace refresh_probe
                {
                    LIBECLASS()
                    class LiveComponent final : public libe::Component
                    {
                        GENERATED_BODY()

                    public:
                        virtual void Tick(float deltaTime) override;

                    private:
                        LIBEPROPERTY()
                        float m_speed = 7.25f;
                    };
                }
                """);
            await File.WriteAllTextAsync(Path.ChangeExtension(refreshHeader, ".cpp"), """
                #include "LiveComponent.h"
                #include "AnimationClip.h"
                #include "Scene.h"
                #include "SceneEvents.generated.h"
                #include "Log.h"
                #include "Actor.h"
                #include "HeightField.h"
                #include "StaticMeshComponent.h"
                #include <fstream>
                #include <stdexcept>

                extern "C" __declspec(dllexport) void LibeBeforeNativeGameUnload() noexcept
                {
                    libe::Log::Info(u"Game module retired", u"Live");
                    std::ofstream("Artifacts/UnloadCount", std::ios::binary | std::ios::app).put('x');
                }

                void refresh_probe::LiveComponent::Tick(float deltaTime)
                {
                    if (GetOwner()->GetName() == libe::String(u"Producer"))
                    {
                        SetTickEnabled(false);
                        if (GetOwner()->GetScene()->Publish(libe::events::Progress{17, 0.375f, true}) != 1)
                        {
                            throw std::runtime_error("Expected exactly one script receiver.");
                        }
                        return;
                    }

                    // Use multiple previously unexported methods across the host boundary.
                    const auto clip = libe::MakeShared<libe::AnimationClip>("", u8"Probe", "", 2.5f, true,
                        std::vector<libe::AnimationTrack>{});
                    if (clip->GetName() != u8"Probe" || clip->GetDuration() != 2.5f || !clip->IsLooping())
                    {
                        throw std::logic_error("Invalid clip values in the live game module.");
                    }

                    // The editor host has no direct HeightField call to retain this archive member.
                    const libe::HeightField heightField;
                    if (heightField.GetPlan() != nullptr)
                    {
                        throw std::logic_error("A fresh height field has a plan.");
                    }

                    auto mesh = GetOwner()->GetComponent<libe::StaticMeshComponent>();
                    if (mesh && mesh->GetMaterial())
                    {
                        const auto material = mesh->GetMaterial();
                        const auto& shader = material->GetShader();
                        if (!shader->GetProperties().empty())
                        {
                            auto values = material->GetValues();
                            values[0][0] += deltaTime * m_speed;
                            mesh->SetMaterial(libe::MakeShared<libe::Material>(std::string(), material->GetName(),
                                shader, values, material->GetReflectance()));
                        }
                    }
                }
                """);
        }
        var componentRule = game.Module("SceneComponents", """
            PublicDependencies = ["libe.Engine"],
            GenerateReflection = true,
            """);
        await File.WriteAllTextAsync(Path.Combine(Path.GetDirectoryName(componentRule)!, "Public", "ZoneComponent.h"), """
            #pragma once

            #include "AssetRef.h"
            #include "Component.h"
            #include "Scene.h"
            #include "ZoneComponent.generated.h"

            namespace scene_probe
            {
                LIBECLASS()
                class ZoneComponent final : public libe::Component
                {
                    GENERATED_BODY()

                private:
                    LIBEPROPERTY()
                    float m_radius = 2.0f;
                };

                LIBESTRUCT(NativeOnly)
                struct ZoneConfig
                {
                    GENERATED_BODY()

                public:
                    LIBEPROPERTY()
                    int32_t Count = 0;
                    LIBEPROPERTY()
                    libe::AssetRef<libe::DataAsset> Next;
                    LIBEPROPERTY()
                    libe::AssetRef<libe::Material> Surface;
                };

                LIBECLASS()
                class ZoneMaterialLoader final : public libe::Component
                {
                    GENERATED_BODY()

                public:
                    virtual void Tick(float) override
                    {
                        if (m_material && !Loaded)
                        {
                            Loaded = GetOwner()->GetScene()->LoadAsset(m_material);
                        }
                    }

                    libe::SharedPtr<libe::Material> Loaded = nullptr;
                    const libe::SharedPtr<libe::Material>& GetEager() const noexcept
                    {
                        return m_eager;
                    }

                    const libe::AssetRef<libe::DataAsset>& GetConfig() const noexcept
                    {
                        return m_config;
                    }

                private:
                    LIBEPROPERTY()
                    libe::AssetRef<libe::Material> m_material;
                    LIBEPROPERTY()
                    libe::SharedPtr<libe::Material> m_eager = nullptr;
                    LIBEPROPERTY()
                    libe::AssetRef<libe::DataAsset> m_config;
                };
            }
            """);
        var probeRule = game.Module("PlayProbe", """
            PrivateDependencies = ["libe.EditorEngine"],
            ManagedReferences = ["libe.EditorEngine", "libe.Engine"],
            LinkWholeArchive = true,
            """, role: "Editor");
        File.Copy(Path.Combine(editor, "Tests", "ExternalPlaySession.cpp"),
            Path.Combine(Path.GetDirectoryName(probeRule)!, "Private", "PlayProbe.cpp"), overwrite: true);
        var probeScripts = Path.Combine(Path.GetDirectoryName(probeRule)!, "Scripts");
        Directory.CreateDirectory(probeScripts);
        await File.WriteAllTextAsync(Path.Combine(probeScripts, "InspectorProbe.cs"), """
            using libe;

            namespace InspectorProbe;

            public sealed class InspectorActor : Actor
            {
                public InspectorActor()
                {
                    AddComponent<MovementComponent>();
                    AddComponent<InspectorComponent>();
                }

                public override void OnPointerPressed(Vector3f nearPoint, Vector3f farPoint)
                {
                    var component = GetComponent<InspectorComponent>()!;
                    if (nearPoint.X < 0)
                    {
                        component.ChangeFieldsOutsideHistory();
                    }
                    else
                    {
                        component.VerifyReplay((int)nearPoint.X);
                    }
                }
            }

            public sealed class InspectorComponent : Component
            {
                [Property]
                private string m_note = "original";

                internal string Note => m_note;

                [Property]
                private AmountWithUnit Amount
                {
                    get => m_amount;
                    set
                    {
                        m_amount = value;
                        TickEnabled = value.Value != 0;
                        RelatedAmount = value.Value * (value.Unit == "meters" ? 2 : 3);
                        m_note = "original";
                        Console.WriteLine($"Inspector amount: {value.Value} {value.Unit}");
                    }
                }

                private AmountWithUnit m_amount = new(0, "meters");

                [Property]
                private int RelatedAmount { get; set; }

                internal void ChangeFieldsOutsideHistory()
                {
                    m_note = "an independent edit";
                    m_amount = m_amount with { Unit = "tiles" };
                }

                internal void VerifyReplay(int expected)
                {
                    if (m_note != "an independent edit" || m_amount != new AmountWithUnit(expected, "tiles") ||
                        RelatedAmount != 2 * expected)
                    {
                        throw new InvalidOperationException("Managed Undo did not preserve independent fields and restore setter changes.");
                    }
                }
            }

            public readonly record struct AmountWithUnit(int Value, string Unit);

            internal sealed class AmountDrawer : ManagedPropertyDrawer<AmountWithUnit>
            {
                public override void Build(ComponentInspectorLayout layout, string label, Func<AmountWithUnit> read,
                    Action<AmountWithUnit> write)
                {
                    Console.WriteLine("External property drawer built.");
                    layout.AddProperty(label, () => read().Value, value => write(read() with { Value = value }));
                }
            }

            [CustomComponentInspector(typeof(InspectorComponent))]
            internal sealed class InspectorLayout : ComponentInspector
            {
                public override void Build(ComponentInspectorLayout layout)
                {
                    layout.AddHeading("External Inspector");
                    layout.DrawDefault();
                    Console.WriteLine($"External component Inspector built. Note: {((InspectorComponent)layout.Target).Note}");
                }
            }
            """);
        var persistenceRule = game.Module("Persistence", """
            PrivateDependencies = ["libe.Engine"],
            ManagedReferences = ["libe.Engine"],
            """);
        var persistenceScripts = Path.Combine(Path.GetDirectoryName(persistenceRule)!, "Scripts");
        Directory.CreateDirectory(persistenceScripts);
        await File.WriteAllTextAsync(Path.Combine(persistenceScripts, "PersistenceProbe.cs"), """
            using libe;

            namespace ScenePropertyProbe;

            public enum DriveMode : ushort
            {
                Idle = 0,
                Active = 32769,
            }

            public struct DriveSettings
            {
                [Property]
                public float Gain;

                [Property]
                public DriveMode Mode;

                public int RuntimeOnly;
            }

            public abstract class PersistenceActorBase : Actor
            {
                [Property]
                private int m_priority = 1;

                protected void AuthorPriority() => m_priority = -123;
                protected bool HasAuthoredPriority() => m_priority == -123;
            }

            public sealed class PersistenceActor : PersistenceActorBase
            {
                [Property]
                private bool Enabled { get; set; }

                [Property]
                private string Label { get; set; } = "default";

                [Property]
                private DriveSettings Settings { get; set; } = new()
                {
                    RuntimeOnly = 7,
                };

                public override void BeginPlay()
                {
                    if (Name == "Authoring")
                    {
                        Name = "Managed State";
                        AuthorPriority();
                        Enabled = true;
                        Label = "한글\0\ud800";
                        Settings = new()
                        {
                            Gain = 1.375f,
                            Mode = DriveMode.Active,
                            RuntimeOnly = 90,
                        };
                        return;
                    }

                    if (Parent is not { } parent || parent.Name != "Hierarchy Parent" || parent.ChildCount != 1 ||
                        parent.GetChild(0) != this || WorldPosition != new Vector3f(2, 3, 4))
                    {
                        throw new InvalidOperationException("Managed scene hierarchy did not restore correctly.");
                    }
                    if (!HasAuthoredPriority() || !Enabled || Label != "한글\0\ud800" ||
                        Settings.Gain != 1.375f || Settings.Mode != DriveMode.Active || Settings.RuntimeOnly != 7)
                    {
                        throw new InvalidOperationException("Managed scene properties did not restore correctly.");
                    }
                    Console.WriteLine("Managed scene properties restored.");
                }
            }
            """);

        File.Copy(Path.Combine(editor, "Tests", "GameViewportProbe.cs"),
            Path.Combine(editor, "Scripts", "GameViewportProbe.cs"));
        var startup = Path.Combine(editor, "Scripts", "EditorStartup.cs");
        var startupText = await File.ReadAllTextAsync(startup);
        await File.WriteAllTextAsync(startup, startupText.Replace(
            "        workspace.SetScriptActorFactory(factory);",
            "        factory.RegisterForPlayerStartup();\n        workspace.SetScriptActorFactory(factory);",
            StringComparison.Ordinal).Replace(
            "        workspace.Install(",
            """
                    var rememberedContent = new ColorBlock();
                    rememberedContent.SetSize(64, 48);
                    rememberedContent.SetColor(1, 0, 1, 1);
                    var overflow = new ColorBlock();
                    overflow.SetSize(64, 1200);
                    overflow.SetColor(0, 0, 1, 1);
                    var rememberedScroll = new ScrollBox();
                    rememberedScroll.AddChild(rememberedContent);
                    rememberedScroll.AddChild(overflow);
                    outliner.RegisterWindow("test.remembered", "Remembered", new LayoutRestoreProbe(), rememberedScroll);
                    workspace.Install(
            """,
            StringComparison.Ordinal));
        await File.WriteAllTextAsync(Path.Combine(editor, "Scripts", "LayoutRestoreProbe.cs"), """
            namespace libe;

            internal sealed class LayoutRestoreProbe : EditorWindow
            {
                public override void OnOpen()
                {
                    Console.WriteLine("Remembered editor window opened.");
                }

                public override void OnClose()
                {
                    Console.WriteLine("Remembered editor window closed.");
                }
            }
            """);

        // Supply a console driver in place of Launch's platform entry point.
        var launchRule = Path.Combine(fixture.Root, "Source", "Runtime", "Launch", "Launch.Module.cs");
        var rule = await File.ReadAllTextAsync(launchRule);
        var begin = rule.IndexOf("        SourceDirectories =", StringComparison.Ordinal);
        var end = rule.IndexOf("        PrivateDefinitions =", StringComparison.Ordinal);
        Assert.True(begin >= 0 && end > begin);
        await File.WriteAllTextAsync(launchRule, rule[..begin] + "        SourceDirectories = [\"Private\"],\n" + rule[end..]);
        var verifyPhysics = Environment.GetEnvironmentVariable("LIBE_TEST_PIE_PHYSICS") == "1";
        var editorRule = Path.Combine(editor, "EditorEngine.Module.cs");
        var editorDefinition = await File.ReadAllTextAsync(editorRule);
        if (verifyPhysics)
        {
            File.Copy(Path.Combine(fixture.Root, "Source", "Runtime", "Physics", "Tests", "PhysicsQueriesTests.cpp"),
                Path.Combine(editor, "Private", "PhysicsQueriesTests.cpp"));
            editorDefinition = editorDefinition.Replace("PrivateDependencies = [", "PrivateDependencies = [\"libe.Physics\", ",
                StringComparison.Ordinal);
        }
        await File.WriteAllTextAsync(editorRule, editorDefinition.Replace("        PrivateDependencies =",
            $"        PrivateDefinitions = [\"LIBE_TEST_PIE_PHYSICS={(verifyPhysics ? 1 : 0)}\"],\n        PrivateDependencies =",
            StringComparison.Ordinal));
        File.Copy(Path.Combine(editor, "Tests", "OffscreenEditor.cpp"), Path.Combine(editor, "Private", "Main.cpp"));

        var materialDirectory = Path.Combine(fixture.Root, "Artifacts", "MaterialOffscreen");
        var sceneId = await WriteSurfaceFixture(fixture.Root, materialDirectory);
        var engineManifest = fixture.WriteDefinitions();
        var manifest = game.WriteDefinitions();
        var platform = OperatingSystem.IsWindows() ? "Windows" : OperatingSystem.IsMacOS() ? "MacOS" : "Linux";
        var architecture = OperatingSystem.IsMacOS() ? "arm64" : "x64";
        var project = await EvaluatedProject.LoadAsync(manifest, "Test", platform, architecture, enginePath: engineManifest);
        var executableDirectory = Path.Combine(game.Root, "Artifacts", "Bin", "Test", platform, architecture, "Debug",
            "libe.EditorEngine");
        // Simulate artifacts left by an earlier build that included the Toon module.
        const string toonDescriptor = "TexturedToon.shader.libeasset";
        var toonAsset = Path.Combine(executableDirectory, "Assets", "BuiltIn", "Shaders", toonDescriptor);
        var toonBinary = Path.Combine(executableDirectory, "Shaders", "e3974ad7-8872-45f4-a822-a24ab3411b15.bin");
        Directory.CreateDirectory(Path.GetDirectoryName(toonAsset)!);
        Directory.CreateDirectory(Path.GetDirectoryName(toonBinary)!);
        await File.WriteAllTextAsync(toonAsset, "");
        await File.WriteAllTextAsync(toonAsset + ".meta", "");
        await File.WriteAllTextAsync(toonBinary, "");

        using (var buildTimeout = new CancellationTokenSource(TimeSpan.FromMinutes(verifyPhysics ? 10 : 4)))
        {
            await NativeBuilder.ExecuteAsync(project, BuildConfiguration.Debug, "build", "default", null, 4, buildTimeout.Token);
        }
        using var timeout = new CancellationTokenSource(TimeSpan.FromMinutes(4));
        Assert.False(File.Exists(toonAsset));
        Assert.False(File.Exists(toonAsset + ".meta"));
        Assert.False(File.Exists(toonBinary));
        var binary = Path.Combine(executableDirectory, OperatingSystem.IsWindows() ? "libe.EditorEngine.exe" : "libe.EditorEngine");

        var runDirectory = Path.Combine(fixture.Root, "Artifacts", "OffscreenEditor");
        Directory.CreateDirectory(runDirectory);
        await File.WriteAllTextAsync(Path.Combine(runDirectory, "Game.libeproj"), """
            { "schemaVersion": 3, "name": "Offscreen", "owner": "Game" }
            """, timeout.Token);
        var environment = new Dictionary<string, string>();
        foreach (var name in new[] { "DOTNET_ROOT", "VK_INSTANCE_LAYERS", "VK_LAYER_ENABLES", "VK_ICD_FILENAMES",
            "VK_DRIVER_FILES", "MTL_DEBUG_LAYER" })
        {
            if (Environment.GetEnvironmentVariable(name) is { } value)
            {
                environment[name] = value;
            }
        }

        async Task<string> Run(string directory, params string[] arguments)
        {
            var result = await new NativeCommand(binary, arguments, directory, environment).RunAsync(timeout.Token);
            output.WriteLine(result);
            Assert.DoesNotContain("Validation Error", result, StringComparison.OrdinalIgnoreCase);
            Assert.DoesNotContain("VUID-", result, StringComparison.Ordinal);
            Assert.DoesNotContain("SYNC-HAZARD", result, StringComparison.Ordinal);
            Assert.DoesNotContain("failed assertion", result, StringComparison.OrdinalIgnoreCase);
            return result;
        }

        if (OperatingSystem.IsWindows())
        {
            var source = await File.ReadAllTextAsync(refreshHeader, timeout.Token);
            await File.WriteAllTextAsync(refreshHeader, source.Replace("float m_speed = 7.25f;", """
                    float m_added = 13.0f;
                    LIBEPROPERTY(FormerlySerializedAs = "m_speed")
                    float m_moveSpeed = 1.0f;
                """, StringComparison.Ordinal), timeout.Token);
            var implementation = Path.ChangeExtension(refreshHeader, ".cpp");
            var code = await File.ReadAllTextAsync(implementation, timeout.Token);
            await File.WriteAllTextAsync(implementation, code.Replace("m_speed", "m_moveSpeed", StringComparison.Ordinal)
                .Replace("auto mesh =", "m_moveSpeed += m_added * deltaTime;\n    auto mesh =", StringComparison.Ordinal), timeout.Token);
            await Run(game.Root, manifest, "refresh");
            var log = await File.ReadAllTextAsync(Path.Combine(game.Root, "Artifacts", "Editor", "Refresh.log"), timeout.Token);
            Assert.Contains("Building test.Live", log);
            Assert.Contains("1 linked", log);
        }

        var scriptResult = await Run(game.Root, manifest, "managed-refresh");
        if (OperatingSystem.IsWindows())
        {
            Assert.Equal(5, scriptResult.Split('\n').Count(line => line.Trim() == "Received one typed event."));
        }
        Assert.Equal(4, scriptResult.Split('\n').Count(line => line.Trim() == "Managed Play version 1 reset static state and restored edit values."));
        Assert.Equal(4, scriptResult.Split('\n').Count(line => line.Trim() == "Managed Play version 1 released its callback."));
        Assert.Contains("Managed Play version 2 reset static state and restored edit values.", scriptResult);
        Assert.Contains("Managed Play version 2 released its callback.", scriptResult);

        var workspaceResult = await Run(runDirectory);
        Assert.Contains("External component Inspector built.", workspaceResult);
        Assert.Contains("External property drawer built.", workspaceResult);
        Assert.Contains("Inspector amount: 20 meters", workspaceResult);
        Assert.Contains("Inspector amount: 0 meters", workspaceResult);
        Assert.Contains("Managed scene properties restored.", workspaceResult);
        Assert.Contains("Play In Editor stopped after Game View input failed: PIE probe input failure", workspaceResult);
        Assert.Contains("Play In Editor stopped after simulation tick failed: PIE probe tick failure", workspaceResult);
        var probeEvents = workspaceResult.Split('\n').Select(line => line.Trim())
            .Where(line => line.StartsWith("PIE session ", StringComparison.Ordinal));
        Assert.Equal(
            ["PIE session started", "PIE session received click", "PIE session stopped with live scene",
                "PIE session started", "PIE session stopped with live scene",
                "PIE session started", "PIE session stopped with live scene",
                "PIE session started", "PIE session stopped with live scene"],
            probeEvents);
        await VerifyWorkspace(runDirectory, timeout.Token);

        var saved = Path.Combine(runDirectory, "Assets", "Scenes", "RoundTrip.libeasset");
        var renamed = Path.Combine(runDirectory, "Assets", "Scenes", "RenamedScene.libeasset");
        File.Move(saved, renamed);
        File.Move(saved + ".meta", renamed + ".meta");
        // Exercise the real C# package compiler against the native scene reader, without another process/build.
        await File.WriteAllTextAsync(renamed + ".expected", await File.ReadAllTextAsync(renamed), timeout.Token);
        var targetModules = project.Configurations.Single(configuration => configuration.Name == BuildConfiguration.Debug).Modules;
        var archiveSchemas = ArchiveSchemaCatalog.ForTarget(targetModules.Values);
        var managedSchemas = ManagedSceneSchemas.Read(
            [Path.Combine(ManagedPaths.OutputDirectory(project, "Debug"), "test.Persistence.dll")]);
        var managedScene = Path.Combine(runDirectory, "Persistence", "State.libeasset");
        Assert.Contains("scriptProperties:", await File.ReadAllTextAsync(managedScene, timeout.Token));
        var cookedManagedScene = BinaryAssetDocument.Compile(managedScene, "Scene", archiveSchemas, managedSchemas: managedSchemas);
        Assert.Equal("LSC5"u8.ToArray(), cookedManagedScene[..4]);
        await File.WriteAllBytesAsync(managedScene, cookedManagedScene, timeout.Token);
        var scriptSceneResult = await Run(runDirectory, "Game.libeproj", "restore-script");
        Assert.Contains("Managed scene properties restored.", scriptSceneResult);
        var missingComponent = Assert.Throws<InvalidDataException>(() => BinaryAssetDocument.Compile(renamed, "Scene",
            ArchiveSchemaCatalog.ForTarget(targetModules.Remove("test.SceneComponents").Values)));
        Assert.Contains("scene_probe::ZoneComponent", missingComponent.Message);
        Assert.Contains("test.SceneComponents", missingComponent.Message);
        var cookedScene = BinaryAssetDocument.Compile(renamed, "Scene", archiveSchemas);
        Assert.Equal("LSC6"u8.ToArray(), cookedScene[..4]);
        await File.WriteAllBytesAsync(renamed, cookedScene, timeout.Token);
        await new NativeCommand(binary, ["Game.libeproj", "restore"], runDirectory, environment).RunAsync(timeout.Token);

        File.Delete(renamed);
        File.Delete(renamed + ".meta");
        await new NativeCommand(binary, ["Game.libeproj", "missing"], runDirectory, environment).RunAsync(timeout.Token);

        var state = Path.Combine(materialDirectory, "Artifacts", "Editor");
        Directory.CreateDirectory(state);
        await File.WriteAllTextAsync(Path.Combine(state, $"Game.{platform}.last-scene"), sceneId, timeout.Token);
        foreach (var asset in Directory.EnumerateFiles(Path.Combine(materialDirectory, "Assets"), "*.libeasset"))
        {
            if (File.ReadAllText(asset + ".meta").Contains("type: Material", StringComparison.Ordinal))
            {
                await File.WriteAllBytesAsync(asset, BinaryAssetDocument.Compile(asset, "Material", archiveSchemas,
                    guid => File.ReadAllBytes(Path.Combine(Path.GetDirectoryName(binary)!, "Shaders", guid + ".bin"))), timeout.Token);
            }
        }
        await Run(materialDirectory, "Game.libeproj", "materials");

        var layoutDirectory = Path.Combine(fixture.Root, "Artifacts", "LayoutRestore");
        var layoutState = Path.Combine(layoutDirectory, "Artifacts", "Editor");
        Directory.CreateDirectory(layoutState);
        await File.WriteAllTextAsync(Path.Combine(layoutDirectory, "Game.libeproj"), """
            { "schemaVersion": 3, "name": "Offscreen", "owner": "Game" }
            """, timeout.Token);
        static string Id(string value) => string.Concat(value.Select(unit => ((ushort)unit).ToString("x4"))) + "\n";
        await File.WriteAllTextAsync(Path.Combine(layoutState, $"Game.{platform}.layout"),
            "libe-dock-layout-2 0\nS 1 0.31 140 444\nT 4 0\n" +
            Id("test.remembered") + Id("libe.script-example") + Id("libe.outliner") + Id("libe.project") +
            "S 1 0.64 220 216\nT 1 0\n" + Id("libe.game-view") + "T 1 0\n" + Id("libe.properties"), timeout.Token);
        var restoredLayout = await Run(layoutDirectory, "Game.libeproj", "layout");
        var callbacks = restoredLayout.Split('\n');
        Assert.Single(callbacks, line => line.Trim() == "Remembered editor window opened.");
        Assert.Single(callbacks, line => line.Trim() == "Remembered editor window closed.");
        Assert.DoesNotContain("Could not restore", restoredLayout, StringComparison.Ordinal);
        var layoutFrame = await ReadCapture(layoutDirectory, "layout-restored", Width, Height, timeout.Token);
        Assert.True(layoutFrame.TryGetSplitters(out var restoredHandles) && restoredHandles.Left > Width * 0.30f &&
            restoredHandles.Left < Width * 0.32f, "The saved splitter ratio was replaced by the default layout.");
        var contentPixel = (40 * Width + 12) * 3;
        Assert.Equal(new byte[] { 255, 0, 255 }, layoutFrame.Pixels[contentPixel..(contentPixel + 3)]);

        await VerifyDeferredAssetPackageAsync(fixture, game, engineManifest, manifest, platform, architecture, Run);
    }

    private async Task VerifyDeferredAssetPackageAsync(GenerationFixture engine, GenerationFixture game,
        string engineManifest, string gameManifest, string platform, string architecture, Func<string, string[], Task<string>> runEditor)
    {
        const string sceneId = "ab7b2fd2-b709-4017-a774-dd2251e3bac5";
        const string materialId = "1e48834d-1e64-400e-b42e-cdfbafe9bf48";
        const string eagerId = "c0756797-af9d-4021-86cc-37dc1a9118ec";
        const string profileId = "1fe4c44e-4a22-42fc-98a8-a86f38d2f3da";
        const string unusedId = "1d1af06f-cc45-41d2-83f8-d13826f451d5";
        const string rootId = "50783abf-561d-4602-9d93-bbcf2aed38da";
        const string leafId = "a2fca4d7-a8d3-479d-90d4-4c874699a2ed";
        const string leafMaterialId = "3200eb74-63f4-4493-b37c-62767509bf81";
        const string shaderId = "0d559df5-ff39-40e0-b746-c610b4c0a5e9";
        var assets = Path.Combine(game.Root, "Assets");
        Directory.CreateDirectory(assets);
        await WriteAssetAsync(Path.Combine(assets, "Deferred.libeasset"), materialId, "Material", $$"""
            version: 1
            shader: {{shaderId}}
            roughness: 0.625
            """);
        await WriteAssetAsync(Path.Combine(assets, "Eager.libeasset"), eagerId, "Material", $$"""
            version: 1
            shader: {{shaderId}}
            roughness: 0.375
            """);
        await WriteAssetAsync(Path.Combine(assets, "Profile.libeasset"), profileId, "Material", $$"""
            version: 1
            shader: {{shaderId}}
            roughness: 0.25
            """);
        await WriteAssetAsync(Path.Combine(assets, "Unused.libeasset"), unusedId, "Material", $$"""
            version: 1
            shader: {{shaderId}}
            """);
        await WriteAssetAsync(Path.Combine(assets, "NestedOnly.libeasset"), leafMaterialId, "Material", $$"""
            version: 1
            shader: {{shaderId}}
            roughness: 0.125
            """);
        await WriteAssetAsync(Path.Combine(assets, "DataRoot.libeasset"), rootId, "DataAsset", $$"""
            version: 1
            schema: scene_probe::ZoneConfig
            properties:
              Count: 9
              Next: {$asset: {type: DataAsset, guid: "{{leafId}}"} }
            """);
        await WriteAssetAsync(Path.Combine(assets, "DataLeaf.libeasset"), leafId, "DataAsset", $$"""
            version: 1
            schema: scene_probe::ZoneConfig
            properties:
              Count: 17
              Next: {$asset: {type: DataAsset, guid: "{{rootId}}"} }
              Surface: {$asset: {type: Material, guid: "{{leafMaterialId}}"} }
            """);
        var scene = Path.Combine(assets, "DeferredScene.libeasset");
        await WriteAssetAsync(scene, sceneId, "Scene", """
            version: 5
            actors:
              - name: Deferred Loader
                active: true
                tick: false
                position: [0, 0, 0]
                rotation: [0, 0, 0, 1]
                scale: [1, 1, 1]
                components:
                  - type: "scene_probe::ZoneMaterialLoader"
                    module: "test.SceneComponents"
                    properties: {"libe::Component": {m_isTickEnabled: false}}
            """);
        var settings = Path.Combine(game.Root, "ProjectSettings");
        Directory.CreateDirectory(settings);
        var buildSettings = Path.Combine(settings, "BuildSettings.yaml");
        await File.WriteAllTextAsync(buildSettings, $$"""
            version: 2
            scenes: [{{sceneId}}]
            additionalAssets:
              OtherPlayer:
                - $asset: {type: Material, guid: {{unusedId}}}
            """);
        var editorSettings = Path.Combine(game.Root, "Artifacts", "Editor");
        Directory.CreateDirectory(editorSettings);
        await File.WriteAllTextAsync(Path.Combine(editorSettings, $"TestEngine.{platform}.last-scene"), sceneId);
        Assert.Contains("Editor saved Material and DataAsset reference fields.",
            await runEditor(game.Root, [gameManifest, "asset-ref"]));
        var savedScene = await File.ReadAllTextAsync(scene);
        Assert.Contains(materialId, savedScene);
        Assert.Contains(eagerId, savedScene);
        Assert.Contains(rootId, savedScene);
        Assert.DoesNotContain(leafId, savedScene);
        Assert.DoesNotContain(leafMaterialId, savedScene);
        Assert.DoesNotContain(profileId, savedScene);
        var savedSettings = await File.ReadAllTextAsync(buildSettings);
        Assert.Contains(profileId, savedSettings);
        Assert.Contains(unusedId, savedSettings);

        // The fixture uses the real player session and a console main without initializing a window.
        var launch = Path.Combine(engine.Root, "Source", "Runtime", "Launch");
        var launchRule = Path.Combine(launch, "Launch.Module.cs");
        await File.WriteAllTextAsync(launchRule, (await File.ReadAllTextAsync(launchRule)).Replace(
            "LinkWholeArchive = true,", "LinkWholeArchive = context.Target != \"Pkg\",", StringComparison.Ordinal));
        var module = game.Module("DeferredAssetPlayer", """
            PrivateDependencies = ["libe.Launch", "libe.Engine", "test.SceneComponents", "test.GameScripts", "libe.ManagedHost"],
            ManagedReferences = ["libe.Engine", "test.GameScripts"],
            SceneEventContract = "../../../Events.json",
            """);
        var sourceDirectory = Path.Combine(Path.GetDirectoryName(module)!, "Private");
        File.Copy(Path.Combine(launch, "Private", "PlayerSession.h"), Path.Combine(sourceDirectory, "PlayerSession.h"));
        var scripts = Directory.CreateDirectory(Path.Combine(Path.GetDirectoryName(module)!, "Scripts"));
        await File.WriteAllTextAsync(Path.Combine(scripts.FullName, "Startup.cs"), """
            public static class Startup
            {
                public static void Start()
                {
                    new libe.SceneActorFactory().RegisterForPlayerStartup();
                }
            }
            """);
        await File.WriteAllTextAsync(Path.Combine(sourceDirectory, "DeferredAssetPlayer.cpp"), $$"""
            #include "PlayerSession.h"
            #include "ManagedHost.h"
            #include "ScriptActorFactory.h"
            #include "SceneEvents.generated.h"
            #include "AssetRegistry.h"
            #include "PlatformProcess.h"
            #include "ZoneComponent.h"
            #include <fstream>
            #include <iostream>

            extern "C" const libe::NativeObjectApi* LibeGetObjectBindingApi() noexcept;

            int32_t RunPlayer(void*, const char*) noexcept
            {
                try
                {
                    const auto factory = libe::ScriptActorFactory::TakePlayerStartupFactory();
                    const auto events = libe::MakeShared<libe::Scene>();
                    const auto receiver = factory->Construct(libe::String(u"ReloadProbe.Receiver, test.GameScripts"));
                    events->AddActor(receiver);
                    events->BeginPlay();
                    if (events->Publish(libe::events::Progress{19, 0.375f, true}) != 1 ||
                        receiver->GetName() != libe::String(u"Received"))
                    {
                        throw std::runtime_error("Missing packaged scene event.");
                    }
                    events->EndPlay();
                    const auto root = libe::PlatformProcess::GetExecutablePath().parent_path();
                    libe::Engine engine;
                    libe::PlayerSession player;
                    player.Start(engine, {}, root);
                    const auto scene = engine.GetScene();
                    if (!scene)
                    {
                        throw std::runtime_error("The package did not load the scene.");
                    }
                    const auto actor = scene->FindActorByName(libe::ScriptText{libe::String(u"Deferred Loader")});
                    const auto component = actor ? actor->GetComponent<scene_probe::ZoneMaterialLoader>() : nullptr;
                    if (!component || component->Loaded)
                    {
                        throw std::runtime_error("The scene did not restore the component without loading its Material.");
                    }

                    const auto& eager = component->GetEager();
                    if (!eager || eager->GetGuid() != "{{eagerId}}" ||
                        eager->GetShader()->GetGuid() != "{{shaderId}}" || eager->GetReflectance().Roughness != 0.375f)
                    {
                        throw std::runtime_error("The shared Material was not restored when opening the scene.");
                    }

                    // Startup saw an invalid asset payload. Restore valid cooked bytes only after startup.
                    std::filesystem::copy_file(root / "Deferred.payload",
                        root / "GameContent/Assets/Game/Deferred.libeasset", std::filesystem::copy_options::overwrite_existing);
                    actor->SetTickEnabled(true);
                    component->SetTickEnabled(true);
                    scene->Tick(0.125f);
                    if (!component->Loaded || component->Loaded->GetGuid() != "{{materialId}}" ||
                        component->Loaded->GetShader()->GetGuid() != "{{shaderId}}" ||
                        component->Loaded->GetReflectance().Roughness != 0.625f)
                    {
                        throw std::runtime_error("The first demand tick did not load the selected cooked Material.");
                    }
                    const auto additional = scene->GetAssets()->LoadMaterial("{{profileId}}");
                    if (additional->GetReflectance().Roughness != 0.25f || additional->GetShader()->GetGuid() != "{{shaderId}}")
                    {
                        throw std::runtime_error("Could not load the Material included only through Additional Assets.");
                    }
                    std::filesystem::copy_file(root / "Data.payload", root / "GameContent/Assets/Game/DataRoot.libeasset",
                        std::filesystem::copy_options::overwrite_existing);
                    const auto config = scene->LoadAsset(component->GetConfig()).Read<scene_probe::ZoneConfig>();
                    auto leaf = scene->LoadAsset(config.Next).Read<scene_probe::ZoneConfig>();
                    const auto material = scene->LoadAsset(leaf.Surface);
                    if (config.Count != 9 || leaf.Count != 17 || leaf.Next != component->GetConfig() ||
                        material->GetGuid() != "{{leafMaterialId}}" || material->GetReflectance().Roughness != 0.125f)
                    {
                        throw std::runtime_error("Could not load the recursive data asset dependencies.");
                    }

                    const auto savedData = root / "RoundTrip.libeasset";
                    {
                        std::ofstream file(savedData, std::ios::binary);
                        file << libe::DataAsset::From(leaf).ToYaml();
                    }
                    const auto roundTrip = libe::DataAsset::Load(savedData).Read<scene_probe::ZoneConfig>();
                    if (roundTrip.Count != leaf.Count || roundTrip.Next != leaf.Next || roundTrip.Surface != leaf.Surface)
                    {
                        throw std::runtime_error("The serialized data asset did not preserve its properties.");
                    }
                    std::cout << "Isolated player loaded the recursive DataAssets and their Material.\n";
                    std::cout << "Isolated player restored the shared Material at startup and loaded the deferred Material on demand.\n";
                    std::cout << "Isolated player loaded the Additional Assets Material from its selected target.\n";
                    return 0;
                }
                catch (const std::exception& error)
                {
                    std::cerr << error.what() << '\n';
                    return 1;
                }
            }

            int main()
            {
                return libe::RunManagedApplication(libe::GetManagedApplicationDesc(), *LibeGetObjectBindingApi(),
                    RunPlayer, nullptr);
            }
            """);
        game.Targets["Targets/Pkg.Target.json"] = GenerationFixture.Target("Pkg", "test.DeferredAssetPlayer");
        game.Targets["Targets/Pkg.Target.json"]["scriptEntryPoint"] = "Startup";
        game.Targets["Targets/Pkg.Target.json"]["outputKind"] = "Executable";
        game.WriteDefinitions();

        using var deployment = new GenerationFixture(shortPath: true);
        var package = Path.Combine(deployment.Root, "package");
        using var timeout = new CancellationTokenSource(TimeSpan.FromMinutes(8));
        using var log = new StringWriter();
        var exitCode = await Program.RunAsync(
            ["package", "--project", gameManifest, "--engine", engineManifest, "--target", "Pkg",
             "--platform", platform, "--architecture", architecture, "--configuration", "Development", "--jobs", "6",
             "--output", package], log, log, timeout.Token);
        Assert.True(exitCode == 0, log.ToString());
        output.WriteLine(log.ToString());

        var relocated = Path.Combine(deployment.Root, "relocated");
        Directory.Move(package, relocated);
        var executableRoot = Path.Combine(relocated, "test.DeferredAssetPlayer");
        var content = Path.Combine(executableRoot, "GameContent", "Assets");
        var cooked = Assert.Single(Directory.GetFiles(content, "Deferred.libeasset", SearchOption.AllDirectories));
        Assert.True(File.Exists(cooked + ".meta"));
        Assert.Single(Directory.GetFiles(content, "Eager.libeasset", SearchOption.AllDirectories));
        Assert.Single(Directory.GetFiles(content, "Profile.libeasset", SearchOption.AllDirectories));
        var data = Assert.Single(Directory.GetFiles(content, "DataRoot.libeasset", SearchOption.AllDirectories));
        Assert.Single(Directory.GetFiles(content, "DataLeaf.libeasset", SearchOption.AllDirectories));
        Assert.Single(Directory.GetFiles(content, "NestedOnly.libeasset", SearchOption.AllDirectories));
        File.Copy(data, Path.Combine(executableRoot, "Data.payload"));
        await File.WriteAllTextAsync(data, "Invalid before first demand", timeout.Token);
        Assert.Empty(Directory.GetFiles(content, "Unused.libeasset*", SearchOption.AllDirectories));
        Assert.True(File.Exists(Path.Combine(executableRoot, "Shaders", shaderId + ".bin")));
        Assert.Equal("LMT4"u8.ToArray(), (await File.ReadAllBytesAsync(cooked, timeout.Token))[..4]);
        Assert.Equal("LSC6"u8.ToArray(), (await File.ReadAllBytesAsync(Path.Combine(content, "Game", "DeferredScene.libeasset"),
            timeout.Token))[..4]);
        File.Copy(cooked, Path.Combine(executableRoot, "Deferred.payload"));
        await File.WriteAllTextAsync(cooked, "Invalid before the demand tick", timeout.Token);

        var hiddenGame = game.Root + ".offline";
        var hiddenEngine = engine.Root + ".offline";
        Directory.Move(game.Root, hiddenGame);
        try
        {
            Directory.Move(engine.Root, hiddenEngine);
            try
            {
                var binaryName = OperatingSystem.IsWindows() ? "test.DeferredAssetPlayer.exe" : "test.DeferredAssetPlayer";
                var result = await new NativeCommand(Path.Combine(executableRoot, binaryName), [], deployment.Root,
                    new Dictionary<string, string>()).RunAsync(timeout.Token);
                output.WriteLine(result);
                Assert.Single(result.Split('\n'), line => line.Trim() == "Received one typed event.");
                Assert.Contains("Isolated player restored the shared Material at startup and loaded the deferred Material on demand.", result);
                Assert.Contains("Isolated player loaded the Additional Assets Material from its selected target.", result);
                Assert.Contains("Isolated player loaded the recursive DataAssets and their Material.", result);
            }
            finally
            {
                Directory.Move(hiddenEngine, engine.Root);
            }
        }
        finally
        {
            Directory.Move(hiddenGame, game.Root);
        }
    }

    private static async Task<string> WriteSurfaceFixture(string engineDirectory, string projectDirectory)
    {
        const string shader = "f0e3d1ed-aac1-4697-bf23-3713a3ed392f";
        const string scene = "2ec8b34e-c079-4fc0-9a8a-eb6b870da136";
        const string box = "149344ad-a87f-45c9-bdf5-56beae41e9f6";
        var assets = Path.Combine(projectDirectory, "Assets");
        Directory.CreateDirectory(assets);
        await File.WriteAllTextAsync(Path.Combine(projectDirectory, "Game.libeproj"), """
            { "schemaVersion": 3, "name": "Offscreen", "owner": "Game" }
            """);
        var shaders = Path.Combine(engineDirectory, "Assets", "Shaders");
        await File.WriteAllTextAsync(Path.Combine(shaders, "TestSurface.hlsl"), """
            SurfaceOutput EvaluateSurface(SurfaceInput input, MaterialParameters material)
            {
                const SurfaceOutput surface = { material.Tint.rgb * material.Gain, input.WorldNormal };
                return surface;
            }

            float2 EvaluateReflection(SurfaceInput input, MaterialParameters material, float2 defaults)
            {
                return defaults;
            }
            """);
        var descriptor = """
            {
                "version": 1,
                "name": "Test Surface",
                "domain": "OpaqueSurface",
                "source": "TestSurface.hlsl",
                "entry": "EvaluateSurface",
                "reflectionEntry": "EvaluateReflection",
                "properties": {
                    "Tint": { "type": "Color", "default": [1, 1, 1, 1] },
                    "Gain": { "type": "Float", "default": 1 }
                }
            }
            """;
        await WriteAssetAsync(Path.Combine(shaders, "TestSurface.shader.libeasset"), shader, "Shader", descriptor, jsonMetadata: true);
        // The standalone editor opens an external asset root. It must resolve the source asset by GUID as well.
        await WriteAssetAsync(Path.Combine(assets, "TestSurface.shader.libeasset"), shader, "Shader", descriptor, jsonMetadata: true);

        var builtInShaders = Path.Combine(engineDirectory, "Assets", "BuiltIn", "Shaders");
        await File.WriteAllTextAsync(Path.Combine(builtInShaders, "UvProbe.hlsl"), """
            float4 EvaluateTransparency(SurfaceInput input, MaterialParameters material)
            {
                return float4(input.Uv, 0.0, 1.0);
            }
            """);
        await WriteAssetAsync(Path.Combine(builtInShaders, "UvProbe.shader.libeasset"),
            "ca8c8002-c38e-4890-bd3b-390397e7a712", "Shader", """
            {
                "version": 1,
                "name": "UV Probe",
                "domain": "TranslucentSurface",
                "shadingModel": "Unlit",
                "source": "UvProbe.hlsl",
                "entry": "EvaluateTransparency",
                "properties": {}
            }
            """, jsonMetadata: true);

        await File.WriteAllTextAsync(Path.Combine(builtInShaders, "SceneProbe.hlsl"), """
            float4 EvaluateTransparency(SurfaceInput input, MaterialParameters material)
            {
                const SceneSample here = SampleOpaqueScene(input, input.ScreenUv);
                const SceneSample center = SampleOpaqueScene(input, float2(0.5, 0.5));
                const SceneSample outside = SampleOpaqueScene(input, float2(-0.5, 0.5));
                if (outside.Valid || outside.Depth != -1.0 || abs(input.SurfaceDepth - 3.0) > 0.01 ||
                    !center.Valid || abs(center.Depth - 4.0) > 0.01)
                {
                    return float4(1, 0, 1, 1);
                }
                if (here.Valid)
                {
                    return float4(here.Color, 1);
                }
                return input.ScreenUv.y > 0.5 ? float4(center.Color, 1) : float4(0, 1, 0, 1);
            }
            """);
        await WriteAssetAsync(Path.Combine(builtInShaders, "SceneProbe.shader.libeasset"),
            "62f8bc14-3d9b-412b-91ac-cdfcaa2957af", "Shader", """
            {
                "version": 1,
                "name": "Opaque Scene Probe",
                "domain": "TranslucentSurface",
                "shadingModel": "Unlit",
                "samplesOpaqueScene": true,
                "source": "SceneProbe.hlsl",
                "entry": "EvaluateTransparency",
                "properties": {}
            }
            """, jsonMetadata: true);

        await File.WriteAllTextAsync(Path.Combine(builtInShaders, "MirrorProbe.hlsl"), """
            float4 EvaluateTransparency(SurfaceInput input, MaterialParameters material)
            {
                const float3 normal = normalize(float3(material.Tilt, 0.0, 0.41421356));
                if (material.Transmission != 0.0)
                {
                    const SceneTransmission transmit = SampleSceneTransmission(input, normal, 0.41421356);
                    if (!transmit.Valid)
                        return float4(0, 0, 1, 1);
                    if (material.Transmission == 2.0)
                        return transmit.Distance < 0.0 ? float4(0, 1, 0, 1) : float4(1, 0, 1, 1);
                    if (transmit.Distance <= 0.0)
                        return float4(1, 0, 1, 1);
                    return float4(transmit.Radiance, 1);
                }
                const SceneReflection hit = SampleSceneReflection(input, normal, 0.1);
                return float4(lerp(float3(0, 0, 1), hit.Radiance, hit.Confidence), material.Opacity);
            }

            float4 ShadeMirrorHit(SecondarySurfaceInput hit, MaterialParameters material)
            {
                return float4(1, 1, 0, 1);
            }
            """);
        await WriteAssetAsync(Path.Combine(builtInShaders, "MirrorProbe.shader.libeasset"),
            "a089a019-202f-4fce-8775-afa1b77f60ab", "Shader", """
            {
                "version": 1,
                "name": "Reflection Probe",
                "domain": "TranslucentSurface",
                "shadingModel": "Unlit",
                "samplesOpaqueScene": true,
                "source": "MirrorProbe.hlsl",
                "entry": "EvaluateTransparency",
                "secondaryRayEntry": "ShadeMirrorHit",
                "properties": {
                    "Tilt": { "type": "Float", "default": 1 },
                    "Transmission": { "type": "Float", "default": 0 },
                    "Opacity": { "type": "Float", "default": 0.75 }
                }
            }
            """, jsonMetadata: true);

        await File.WriteAllTextAsync(Path.Combine(builtInShaders, "OffsetProbe.hlsl"), """
            float3 Offset(float2 uv, MaterialParameters material)
            {
                const float slope = (2 * uv.x - 1) * material.Slope;
                return material.Shift.xyz + (material.Shift.w == 0 ? float3(0, slope, 0) : float3(0, 0, slope));
            }
            #define ViewOffset(uv, material) (Offset(uv, material) + 0.001 * Pass.Rows[0].xyz)

            float4 EvaluateTransparency(SurfaceInput input, MaterialParameters material)
            {
                if (material.Shift.w != 0)
                    return material.Shift.w < 0 ? float4(0, 0, 1, 1) : float4(1, 0, 0, 1);
                return abs(input.SurfaceDepth - 2.0) < 0.01 ? float4(0, 1, 0, 1) : float4(1, 0, 0, 1);
            }
            """);
        await File.WriteAllTextAsync(Path.Combine(builtInShaders, "ExtendedOffsetProbe.hlsl"), """
            #include "OffsetProbe.hlsl"

            float3 OffsetExtended(float2 uv, VertexOffsetParameters material)
            {
                const float slope = (2 * uv.x - 1) * material.Slope;
                return material.Shift.xyz + (material.Shift.w == 0 ? float3(0, slope, 0) : float3(0, 0, slope));
            }

            float4 EvaluateExtendedTransparency(SurfaceInput input, MaterialParameters material)
            {
                const float4 color = EvaluateTransparency(input, material);
                return color.g > 0.5 ? material.ProbeColor : color;
            }

            float4 ShadeOffsetHit(SecondarySurfaceInput hit, MaterialParameters material)
            {
                if (abs(hit.WorldPosition.y) > 0.08 || hit.Uv.x < 0.08 || hit.Uv.x > 0.92 || hit.RayDirection.x > -0.6)
                    return float4(1, 0, 1, 1);
                return material.ProbeColor;
            }
            """);
        await WriteAssetAsync(Path.Combine(builtInShaders, "OffsetProbe.shader.libeasset"),
            "42995028-3013-4981-9fab-b1dc61cc41ce", "Shader", """
            {
                "version": 1,
                "name": "Vertex Offset Probe",
                "domain": "TranslucentSurface",
                "shadingModel": "Unlit",
                "samplesOpaqueScene": true,
                "source": "ExtendedOffsetProbe.hlsl",
                "vertexOffsetEntry": "OffsetExtended",
                "vertexOffsetProperties": ["Shift", "Slope"],
                "animationPreviewTimeProperty": "Slope",
                "entry": "EvaluateExtendedTransparency",
                "secondaryRayEntry": "ShadeOffsetHit",
                "properties": {
                    "ProbeScalar": { "type": "Float", "default": 2 },
                    "ProbeVector": { "type": "Float2", "default": [0.2, 0.3] },
                    "Shift": { "type": "Float4", "default": [0, 0, 0, 0] },
                    "Slope": { "type": "Float", "default": 0 },
                    "ProbeColor": { "type": "Color", "default": [0, 1, 0, 1] }
                }
            }
            """, jsonMetadata: true);
        await WriteAssetAsync(Path.Combine(builtInShaders, "ViewOffsetProbe.shader.libeasset"),
            "f4731b42-466d-44e8-a768-2ef3a05f71ed", "Shader", """
            {
                "version": 1,
                "name": "View-dependent Vertex Offset Probe",
                "domain": "TranslucentSurface",
                "shadingModel": "Unlit",
                "samplesOpaqueScene": true,
                "source": "OffsetProbe.hlsl",
                "vertexOffsetEntry": "ViewOffset",
                "entry": "EvaluateTransparency",
                "properties": {
                    "Shift": { "type": "Color", "default": [0, 0, 0, 0] },
                    "Slope": { "type": "Float", "default": 0 }
                }
            }
            """, jsonMetadata: true);

        await File.WriteAllTextAsync(Path.Combine(builtInShaders, "OpaqueSceneOverlayProbe.hlsl"), """
            #define ViewOffset(uv, material) (0.01 * Pass.Rows[0].xyz)

            float4 EvaluateOverlay(SurfaceInput input, MaterialParameters material)
            {
                const SceneSample scene = SampleOpaqueScene(input, input.ScreenUv);
                return scene.Valid ? float4(0, scene.Color.r, 0, 1) : 0;
            }
            """);
        await WriteAssetAsync(Path.Combine(builtInShaders, "OpaqueSceneOverlayProbe.shader.libeasset"),
            "859d063e-ae64-43a4-b850-477336d77330", "Shader", """
            {
                "version": 1,
                "name": "Opaque Scene Overlay Probe",
                "domain": "OpaqueSceneOverlay",
                "shadingModel": "Unlit",
                "samplesOpaqueScene": true,
                "source": "OpaqueSceneOverlayProbe.hlsl",
                "vertexOffsetEntry": "ViewOffset",
                "entry": "EvaluateOverlay",
                "properties": {}
            }
            """, jsonMetadata: true);

        await File.WriteAllTextAsync(Path.Combine(builtInShaders, "RaySurface.hlsl"), """
            SurfaceOutput EvaluateSurface(SurfaceInput input, MaterialParameters material)
            {
                const SurfaceOutput surface = { material.Tint.grb * material.Gain, input.WorldNormal };
                return surface;
            }
            """);
        await WriteAssetAsync(Path.Combine(builtInShaders, "RaySurface.shader.libeasset"),
            "d9805022-4f22-4dd6-b52e-ef11a7a33d74", "Shader", """
            {
                "version": 1,
                "name": "Ray Surface",
                "domain": "OpaqueSurface",
                "shadingModel": "Unlit",
                "samplesBaseColorTexture": true,
                "source": "RaySurface.hlsl",
                "entry": "EvaluateSurface",
                "properties": {
                    "Tint": { "type": "Color", "default": [1, 1, 1, 1] },
                    "Gain": { "type": "Float", "default": 1 }
                }
            }
            """, jsonMetadata: true);

        var sceneText = """
            version: 1
            actors:
              - name: Camera
                active: true
                tick: false
                position: [0, 1.6, 5]
                rotation: [-0.08715574, 0, 0, 0.9961947]
                scale: [1, 1, 1]
                components:
                  - type: Camera
                    tick: false
                    settings: {projection: Perspective, fov: 0.85, height: 10, near: 0.1, far: 1000}
            """ + "\n";
        foreach (var (name, id, color, position) in new[]
        {
            ("Rose", "c6a81be6-ee3f-46ef-94db-120d4d1821eb", "[0.88, 0.055, 0.36, 1]", "-1.05"),
            ("Lime", "2fb854a5-c2f8-4585-bfdd-739d5ef47ab4", "[0.12, 0.8, 0.055, 1]", "1.05"),
        })
        {
            await WriteAssetAsync(Path.Combine(assets, name + ".libeasset"), id, "Material", $$"""
                version: 1
                shader: "{{shader}}"
                properties:
                  Tint: {{color}}
                """);
            sceneText += $$"""
                  - name: "{{name}} Box"
                    active: true
                    tick: false
                    position: [{{position}}, 0.5, 0]
                    rotation: [0, 0, 0, 1]
                    scale: [1, 1, 1]
                    components:
                      - type: StaticMesh
                        tick: false
                        settings: {mesh: "{{box}}", material: "{{id}}"}
                """ + "\n";
        }

        await WriteAssetAsync(Path.Combine(assets, "MaterialScene.libeasset"), scene, "Scene", sceneText);
        return scene;
    }

    private static async Task WriteAssetAsync(string path, string id, string type, string contents, bool jsonMetadata = false)
    {
        await File.WriteAllTextAsync(path, contents);
        await File.WriteAllTextAsync(path + ".meta", jsonMetadata
            ? $$"""{"version": 1, "guid": "{{id}}", "type": "{{type}}"}"""
            : $"version: 1\nguid: {id}\ntype: {type}\n");
    }

    private static async Task VerifyWorkspace(string directory, CancellationToken cancellationToken)
    {
        Task<EditorSmokeTest.WindowCapture> Read(string name) =>
            ReadCapture(directory, name, Width, Height, cancellationToken);

        var before = await Read("before");
        Assert.True(before.HasDefaultPaneWidths(), "The default pane widths changed.");
        Assert.True(before.HasCameraWorkspace(hasCameraActor: true), "The Game View camera did not draw.");
        Assert.True(before.HasOutlinerSceneHeader(), "The untitled scene heading was missing.");
        Assert.True(before.HasOutlinerActorAt(2) && before.HasStaticMeshBox(), "The added Box was missing from the workspace.");

        var scene = await Read("scene-view");
        Assert.True(scene.HasCameraWorkspace(hasCameraActor: true, sceneView: true), "Scene View did not draw.");
        Assert.True(scene.HasStaticMeshBox(), "The Box was missing from Scene View.");
        Assert.True(scene.TryGetGroundOrigin(out var originX), "Scene View is missing the grid origin or axes.");
        var preview = await Read("gizmo-preview");
        var cancelled = await Read("gizmo-cancelled");
        var committed = await Read("gizmo-committed");
        Assert.True(preview.IsOutlinerRowSelected(2) && preview.HasActorInspector(isActive: true),
            "Picking the Box did not propagate selection to Outliner and Properties.");
        Assert.False(cancelled.HasSamePositionText(preview), "Properties did not display the restored position after Escape.");
        Assert.True(committed.HasSamePositionText(preview), "Properties did not display the committed position after release.");

        var strafed = await Read("scene-view-strafed");
        Assert.True(strafed.TryGetGroundOrigin(out var movedX) && movedX < originX - 20,
            "Strafing the Scene View camera did not move the ground origin to the left.");
        var look = await Read("scene-view-look");
        Assert.True(look.HasCameraWorkspace(hasCameraActor: true, sceneView: true), "Scene View did not draw after mouse look.");
        Assert.True(Enumerable.Range(1, 5).Count(column =>
        {
            var x = column / 6.0;
            return Math.Abs(look.GetViewportBrightness(x, 0.18) - strafed.GetViewportBrightness(x, 0.18)) > 22;
        }) >= 2, "Mouse look did not change the Scene View sky.");
        var game = await Read("game-view");
        Assert.True(game.HasCameraWorkspace(hasCameraActor: true), "Game View did not draw after switching back.");
        Assert.Equal(before.GetViewportBrightness(0.5, 0.35), game.GetViewportBrightness(0.5, 0.35));
        Assert.True(game.HasStaticMeshBox(), "The Scene View controls affected the Game View camera.");

        var renamed = await Read("actor-renamed");
        Assert.True(renamed.HasActorInspector(isActive: true) && renamed.GetActorNameWidth() > before.GetActorNameWidth() + 15,
            "The renamed camera was not shown in the Outliner and Properties.");
        var inactive = await Read("actor-inactive");
        Assert.True(inactive.HasActorInspector(isActive: false) && inactive.GetActorNameWidth() == renamed.GetActorNameWidth(),
            "The camera edit was not cancelled or its disabled state was not shown.");
        Assert.True(inactive.HasCameraWorkspace(hasCameraActor: true, hasActiveCamera: false),
            "Disabling the camera did not show the no-camera view.");
        Assert.True((await Read("actor-active")).HasCameraWorkspace(hasCameraActor: true), "Re-enabling the camera did not restore Game View.");
        Assert.False((await Read("box-inactive")).HasStaticMeshBox(), "The disabled Box was still visible.");
        Assert.True((await Read("box-active")).HasStaticMeshBox(), "Re-enabling the Box did not restore its mesh.");

        Assert.True((await Read("menu")).HasOutlinerMenuAt(24, 92), "Right-clicking the Box did not open the Outliner menu.");
        var after = await Read("after");
        Assert.True(after.HasCameraWorkspace(hasCameraActor: true), "Deleting the Box interfered with the Game View camera.");
        Assert.False(after.HasOutlinerActorAt(1), "The deleted Box was still in the Outliner.");
        Assert.False(after.HasStaticMeshBox(), "The deleted Box was still rendered in the Game View.");

        var boxAdded = await Read("box-added");
        Assert.True(boxAdded.HasOutlinerActorAt(1) && boxAdded.HasActorInspector(isActive: true), "The created Box was not shown and selected.");

        var cameraAdded = await Read("camera-added");
        Assert.True(cameraAdded.HasOutlinerActorAt(1) && cameraAdded.HasActorInspector(isActive: true), "The new camera was not shown and selected.");
        var fallback = await Read("camera-fallback");
        Assert.True(fallback.HasOutlinerActorAt(0) && !fallback.HasOutlinerActorAt(1), "The old camera was still in the Outliner.");
        Assert.True(fallback.HasCameraWorkspace(hasCameraActor: true), "Game View did not render from the replacement camera.");
        Assert.True((await Read("no-camera")).HasCameraWorkspace(hasCameraActor: false), "The empty scene did not show the no-camera view.");

        Assert.True(before.TryGetSplitters(out var initial));
        var reordered = await Read("tab-reordered");
        var viewportLeft = initial.Left + EditorSmokeTest.WindowCapture.SplitterWidth;
        Assert.True(reordered.HasActiveTabAt(viewportLeft + 120) && !reordered.HasActiveTabAt(viewportLeft + 8),
            "The dragged tab did not become active in its new position.");
        Assert.True((await Read("left-splitter")).TryGetSplitters(out var left));
        Assert.InRange(left.Left - initial.Left, 63, 65);
        Assert.True((await Read("right-splitter")).TryGetSplitters(out var right));
        Assert.Equal(left.Left, right.Left);
        Assert.InRange(left.Right - right.Right, 51, 53);
        var small = await ReadCapture(directory, "small", 640, 480, cancellationToken);
        Assert.True(small.TryGetSplitters(out var compact));
        Assert.True(small.Width - compact.Right - EditorSmokeTest.WindowCapture.SplitterWidth >= 216,
            "The Properties pane shrank below its minimum width.");
    }

    private static async Task<EditorSmokeTest.WindowCapture> ReadCapture(string directory, string name,
        int width, int height, CancellationToken cancellationToken)
    {
        var rgba = await File.ReadAllBytesAsync(Path.Combine(directory, name + ".rgba"), cancellationToken);
        Assert.Equal(width * height * 4, rgba.Length);
        var rgb = new byte[width * height * 3];
        for (var pixel = 0; pixel < width * height; ++pixel)
        {
            rgba.AsSpan(pixel * 4, 3).CopyTo(rgb.AsSpan(pixel * 3, 3));
        }

        return new EditorSmokeTest.WindowCapture(width, height, rgb);
    }

    private sealed class DesktopFactAttribute : FactAttribute
    {
        public DesktopFactAttribute()
        {
            if (!OperatingSystem.IsWindows() && !OperatingSystem.IsLinux() && !OperatingSystem.IsMacOS())
            {
                Skip = "Requires a supported desktop graphics backend.";
            }
        }
    }
}
