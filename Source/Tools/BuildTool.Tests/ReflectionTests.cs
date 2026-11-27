using BuildTool.Execution;
using BuildTool.Installations;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using Xunit;

namespace BuildTool.Tests;

public sealed class ReflectionTests
{
    [Fact]
    public async Task ReflectionRequiresCoreObjectDependency()
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.Module("Entry", "GenerateReflection = true, PublicDependencies = [\"libe.Core\"],");
        (await fixture.GenerateAsync()).AssertFailure("does not depend on libe.CoreObject");
    }

    [Fact]
    public async Task ReflectionAcceptsTransitiveCoreObjectDependency()
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        fixture.Module("Bridge", "PrivateDependencies = [\"libe.CoreObject\"],");
        fixture.Module("Entry", "GenerateReflection = true, PrivateDependencies = [\"test.Bridge\"],");
        var header = Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Public", "Entry.h");
        File.WriteAllText(header, """
            #pragma once
            #include "ReflectionMacros.h"
            #include "Entry.generated.h"
            LIBECLASS()
            struct EntryType
            {
                GENERATED_BODY()
            };
            """);
        var platform = OperatingSystem.IsWindows() ? "Windows" : "Linux";
        (await fixture.GenerateAsync("Test", "--platform", platform)).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(Path.Combine(fixture.Root, "libe.project.json"), "Test", platform, "x64");
        await NativeBuilder.ExecuteAsync(project, BuildConfiguration.Debug, "build", "default", null, 2, CancellationToken.None);
    }

    [Fact]
    public async Task GeneratedTypeMetadataSupportsNamespacesAndVirtualDispatch()
    {
        using var fixture = new GenerationFixture();
        fixture.CopyEngineRuntime();
        File.WriteAllText(Path.Combine(fixture.Root, "Source", "Runtime", "CoreObject", "Public", "CoreExtra.h"), """
            #pragma once
            #include "ReflectionMacros.h"
            #include "CoreExtra.generated.h"

            namespace libe
            {
                LIBECLASS()
                struct CoreExtra
                {
                    GENERATED_BODY()
                };
            }
            """);
        fixture.Module("Types", "GenerateReflection = true, PublicDependencies = [\"libe.CoreObject\"],");
        fixture.Module("Entry", "PrivateDependencies = [\"test.Types\"],");
        fixture.Targets["Targets/Test.Target.json"]["outputKind"] = "Executable";

        var module = Path.Combine(fixture.Root, "Source", "Runtime", "Types");
        File.Delete(Path.Combine(module, "Private", "Types.cpp"));
        File.WriteAllText(Path.Combine(module, "Public", "Types.h"), """
            #pragma once
            #include "Object.h"
            #include "ReflectionMacros.h"
            #include "Types.generated.h"

            namespace sample::nested
            {
                LIBECLASS()
                class Widget : public libe::Object
                {
                    GENERATED_BODY()

                public:
                    Widget() = default;
                };
            }

            LIBECLASS()
            class Child : public sample::nested::Widget
            {
                GENERATED_BODY()
            };

            LIBECLASS()
            struct GlobalValue
            {
                GENERATED_BODY()
            };
            """);
        var extraHeader = Path.Combine(module, "Private", "Extra.h");
        File.WriteAllText(extraHeader, """
            #pragma once
            #include "ReflectionMacros.h"
            #include "Extra.generated.h"

            LIBECLASS()
            struct 색상
            {
                GENERATED_BODY()
            };
            """);
        File.WriteAllText(Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private", "Entry.cpp"), """
            #include "Types.h"
            #include <stdexcept>
            #include <type_traits>
            #include <utility>

            static_assert(std::is_same_v<decltype(std::declval<const libe::Type&>().GetName()), const libe::String&>);
            static_assert(std::is_same_v<decltype(std::declval<const libe::Assembly&>().GetName()), const libe::String&>);

            class Derived : public sample::nested::Widget
            {
            };

            int main()
            {
                sample::nested::Widget widget;
                const libe::Object& object = widget;
                const auto* type = object.GetType();
                if (type != sample::nested::Widget::StaticType() ||
                    type->GetNamespace().View() != u"sample::nested" ||
                    type->GetName().View() != u"Widget" ||
                    type->GetFullName().View() != u"sample::nested::Widget")
                {
                    throw std::runtime_error("Incorrect generated type metadata.");
                }

                if (type->GetBaseType() != libe::Object::StaticType() ||
                    Child::StaticType()->GetBaseType() != type ||
                    libe::Object::StaticType()->GetBaseType() != nullptr ||
                    GlobalValue::StaticType()->GetBaseType() != nullptr)
                {
                    throw std::runtime_error("Incorrect base type metadata.");
                }

                constexpr bool expectExtra = true;
                const auto* assembly = type->GetAssembly();
                const auto types = assembly->GetTypes();
                bool hasWidget = false;
                bool hasGlobal = false;
                bool hasExtra = false;
                for (const auto* member : types)
                {
                    if (member->GetAssembly() != assembly)
                    {
                        throw std::runtime_error("Incorrect type assembly.");
                    }

                    hasWidget |= member == type;
                    hasGlobal |= member == GlobalValue::StaticType();
                    hasExtra |= member->GetFullName().View() == u"색상";
                }

                if (assembly->GetName().View() != u"test.Types" || assembly != type->GetAssembly() ||
                    !hasWidget || !hasGlobal || hasExtra != expectExtra || types.size() != (expectExtra ? 4u : 3u))
                {
                    throw std::runtime_error("Incomplete assembly type list.");
                }

                const auto* coreAssembly = libe::Object::StaticType()->GetAssembly();
                const auto coreTypes = coreAssembly->GetTypes();
                if (coreAssembly->GetName().View() != u"libe.CoreObject" || coreTypes.size() != 2 ||
                    coreTypes[0] != libe::Object::StaticType() ||
                    coreTypes[1]->GetFullName().View() != u"libe::CoreExtra" ||
                    coreTypes[1]->GetAssembly() != coreAssembly)
                {
                    throw std::runtime_error("Incorrect root assembly.");
                }

                Derived derived;
                if (derived.GetType() != type || libe::Object::StaticType()->GetFullName().View() != u"libe::Object" ||
                    GlobalValue().GetType()->GetNamespace().View() != u"" ||
                    GlobalValue::StaticType()->GetFullName().View() != u"GlobalValue")
                {
                    throw std::runtime_error("Incorrect root or inherited type metadata.");
                }

                return 0;
            }
            """);

        var platform = OperatingSystem.IsWindows() ? "Windows" : "Linux";
        (await fixture.GenerateAsync("Test", "--platform", platform)).AssertSuccess();
        var project = await EvaluatedProject.LoadAsync(Path.Combine(fixture.Root, "libe.project.json"), "Test", platform, "x64");
        await NativeBuilder.ExecuteAsync(project, BuildConfiguration.Debug, "build", "default", null, 2, CancellationToken.None);
        var installation = await Installation.DiscoverAsync(platform, "default", CancellationToken.None);
        var binary = Path.Combine(fixture.Root, "Artifacts", "Bin", "Test", platform, "x64", "Debug", "test.Entry",
            installation.BinaryName("test.Entry", true));
        var command = new NativeCommand(binary, [], fixture.Root, new Dictionary<string, string>());
        await command.RunAsync(CancellationToken.None);

        var generatedDirectory = Path.Combine(fixture.Root, "Artifacts", "Generated", "Reflection", "Test",
            platform, "x64", "Debug", "test.Types");
        var generatedHeader = Path.Combine(generatedDirectory, "Types.generated.h");
        var generatedSource = Path.Combine(generatedDirectory, "Types.gen.cpp");
        var headerContents = await File.ReadAllTextAsync(generatedHeader);
        var sourceContents = await File.ReadAllTextAsync(generatedSource);
        var headerTimestamp = File.GetLastWriteTimeUtc(generatedHeader);
        var noChanges = await NativeBuilder.ExecuteAsync(project, BuildConfiguration.Debug, "build", "default", null, 2, CancellationToken.None);
        Assert.Equal(0, noChanges.Compiled);
        Assert.Equal(0, noChanges.Archived);
        Assert.Equal(0, noChanges.Linked);
        Assert.Equal(headerTimestamp, File.GetLastWriteTimeUtc(generatedHeader));

        File.Delete(generatedHeader);
        File.Delete(generatedSource);
        await NativeBuilder.ExecuteAsync(project, BuildConfiguration.Debug, "build", "default", null, 2, CancellationToken.None);
        Assert.Equal(headerContents, await File.ReadAllTextAsync(generatedHeader));
        Assert.Equal(sourceContents, await File.ReadAllTextAsync(generatedSource));

        var header = Path.Combine(module, "Public", "Types.h");
        await File.WriteAllTextAsync(header, (await File.ReadAllTextAsync(header)).Replace(
            "sample::nested", "sample::renamed", StringComparison.Ordinal));
        var entry = Path.Combine(fixture.Root, "Source", "Runtime", "Entry", "Private", "Entry.cpp");
        await File.WriteAllTextAsync(entry, (await File.ReadAllTextAsync(entry)).Replace(
            "sample::nested", "sample::renamed", StringComparison.Ordinal));
        var changed = await NativeBuilder.ExecuteAsync(project, BuildConfiguration.Debug, "build", "default", null, 2, CancellationToken.None);
        Assert.True(changed.Compiled > 0);
        Assert.True(changed.Archived > 0);
        Assert.Equal(1, changed.Linked);
        Assert.Contains("sample::renamed::Widget", await File.ReadAllTextAsync(generatedSource));
        await command.RunAsync(CancellationToken.None);

        File.Delete(extraHeader);
        await File.WriteAllTextAsync(entry, (await File.ReadAllTextAsync(entry)).Replace(
            "expectExtra = true", "expectExtra = false", StringComparison.Ordinal));
        var removed = await NativeBuilder.ExecuteAsync(project, BuildConfiguration.Debug, "build", "default", null, 2, CancellationToken.None);
        Assert.False(File.Exists(Path.Combine(generatedDirectory, "Extra.generated.h")));
        Assert.False(File.Exists(Path.Combine(generatedDirectory, "Extra.gen.cpp")));
        Assert.True(removed.Archived > 0);
        Assert.Equal(1, removed.Linked);
        await command.RunAsync(CancellationToken.None);
    }
}
