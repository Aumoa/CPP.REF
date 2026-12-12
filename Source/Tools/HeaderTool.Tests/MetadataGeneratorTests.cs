using HeaderTool;
using Xunit;

namespace HeaderTool.Tests;

public sealed class MetadataGeneratorTests
{
    [Fact]
    public void ParsesReflectedClassNameNamespaceBaseAndBodyMarker()
    {
        const string source = """
            namespace libe::render
            {
                // LIBECLASS() class Ignored {};
                LIBECLASS()
                class LIBE_RENDER_API SpriteActor final : public Object
                {
                    GENERATED_BODY()

                public:
                    const char* Text = R"tag({ LIBECLASS() " })tag";
                };
            }
            """;

        var types = MetadataGenerator.ParseHeader(source, "Public/SpriteActor.h");

        var type = Assert.Single(types);
        Assert.Equal("SpriteActor", type.Name);
        Assert.True(type.IsFinal);
        Assert.Equal("libe::render::SpriteActor", type.QualifiedName);
        Assert.Equal("libe::render::Object", type.BaseType);
        Assert.Equal("Public/SpriteActor.h", type.Source);
        Assert.Equal(4, type.Line);
    }

    [Fact]
    public void QualifiesAnExplicitBaseAndAllowsClassesWithoutBase()
    {
        const string source = """
            namespace libe
            {
                LIBECLASS()
                class Child : public core::Object
                {
                    GENERATED_BODY()
                };

                LIBECLASS()
                struct Value
                {
                    GENERATED_BODY()
                };
            }
            """;

        var types = MetadataGenerator.ParseHeader(source, "Types.h");

        Assert.Equal("core::Object", types[0].BaseType);
        Assert.Null(types[1].BaseType);
    }

    [Fact]
    public void IgnoresPreprocessorDirectivesBeforeReflectedDeclarations()
    {
        const string source = """
            #include "Something.generated.h"
            #define IGNORE_ME \
                LIBECLASS() class NotADeclaration {};
            LIBECLASS()
            class Real
            {
                GENERATED_BODY()
            };
            """;

        var type = Assert.Single(MetadataGenerator.ParseHeader(source, "Real.h"));

        Assert.Equal("Real", type.Name);
        Assert.Equal(4, type.Line);
    }

    [Fact]
    public void ParsesNestedAndGlobalNamespacesAndRejectsAnonymousNamespaces()
    {
        const string source = """
            namespace alpha
            {
                namespace beta
                {
                    LIBECLASS()
                    class Nested
                    {
                        GENERATED_BODY()
                    };
                }
            }

            LIBECLASS()
            struct Global
            {
                GENERATED_BODY()
            };
            """;

        var types = MetadataGenerator.ParseHeader(source, "Types.h");

        Assert.Equal("alpha::beta::Nested", types[0].QualifiedName);
        Assert.Equal("Global", types[1].QualifiedName);
        var exception = Assert.Throws<InvalidOperationException>(() =>
            MetadataGenerator.ParseHeader("namespace { LIBECLASS() class Hidden { GENERATED_BODY() }; }", "Hidden.h"));
        Assert.Contains("anonymous namespaces", exception.Message, StringComparison.OrdinalIgnoreCase);
    }

    [Theory]
    [InlineData("LIBECLASS() class MissingBody { };", "exactly one GENERATED_BODY")]
    [InlineData("LIBECLASS() class DuplicateBody { GENERATED_BODY() GENERATED_BODY() };", "exactly one GENERATED_BODY")]
    [InlineData("LIBECLASS() class ForwardOnly;", "forward declarations")]
    [InlineData("template<class T> LIBECLASS() class Generic { GENERATED_BODY() };", "Template reflected classes")]
    [InlineData("LIBECLASS() class Multiple : public A, public B { GENERATED_BODY() };", "Multiple direct base")]
    public void RejectsUnsupportedOrMalformedReflectedDeclarations(string source, string expectedMessage)
    {
        var exception = Assert.Throws<InvalidOperationException>(() =>
            MetadataGenerator.ParseHeader(source, "Broken.h"));

        Assert.Contains(expectedMessage, exception.Message, StringComparison.OrdinalIgnoreCase);
    }

    [Fact]
    public async Task WritesStableModuleMetadataBeneathArtifacts()
    {
        using var fixture = new Fixture();
        fixture.Write("TestEngine.libeproj", "{}");
        fixture.Write("Source/Runtime/Engine/Public/Actor.h", """
            namespace libe
            {
                LIBECLASS()
                class Actor : Object
                {
                    GENERATED_BODY()
                };
            }
            """);

        var first = await MetadataGenerator.GenerateAsync(fixture.Root, "libe.Engine", Path.Combine(fixture.Root, "Source/Runtime/Engine"));
        var firstTimestamp = File.GetLastWriteTimeUtc(first.Path);
        var second = await MetadataGenerator.GenerateAsync(fixture.Root, "libe.Engine", Path.Combine(fixture.Root, "Source/Runtime/Engine"));

        Assert.Equal(first.Path, second.Path);
        Assert.Equal(firstTimestamp, File.GetLastWriteTimeUtc(second.Path));
        Assert.Equal(Path.Combine(fixture.Root, "Artifacts", "Generated", "Reflection", "libe", "Engine", "TypeMetadata.json"), second.Path);
        Assert.Equal("libe::Actor", Assert.Single(second.Metadata.Types).QualifiedName);
        Assert.Contains("\"schemaVersion\": 1", await File.ReadAllTextAsync(second.Path));
    }

    [Fact]
    public async Task RejectsModuleDirectoriesOutsideTheProject()
    {
        using var fixture = new Fixture();
        using var outsideFixture = new Fixture();
        fixture.Write("TestEngine.libeproj", "{}");
        var exception = await Assert.ThrowsAsync<InvalidOperationException>(() =>
            MetadataGenerator.GenerateAsync(fixture.Root, "libe.Engine", outsideFixture.Root));

        Assert.Contains("inside the project root", exception.Message, StringComparison.OrdinalIgnoreCase);
    }

    [Fact]
    public void ParsesSerializedFieldsSeparatelyFromAccessorProperties()
    {
        const string source = """
            LIBECLASS()
            class Example : public Object
            {
                GENERATED_BODY()
            public:
                LIBEFUNCTION(Property)
                int GetCount() const;
            protected:
                LIBEPROPERTY(FormerlySerializedAs = "m_total")
                int32_t m_count = Compute(1, 2);
            private:
                LIBEPROPERTY()
                String m_name{};
                struct Internal
                {
                    int Ignored;
                };
            };
            """;
        var type = Assert.Single(MetadataGenerator.ParseHeader(source, "Example.h"));
        Assert.Equal(
        [
            "m_count",
            "m_name",
        ], type.Fields.Select(field => field.Name));
        Assert.Equal("m_total", type.Fields[0].FormerlySerializedAs);
        foreach (var invalid in new[] { "m_name", "m_count", "not a name", "" })
        {
            Assert.Throws<InvalidOperationException>(() => MetadataGenerator.ParseHeader(
                source.Replace("m_total", invalid), "Example.h"));
        }
        Assert.Equal("protected", type.Fields[0].Access);
        Assert.Equal("int32_t", type.Fields[0].Type);
        Assert.Equal("Count", Assert.Single(type.Functions).PropertyName);
        Assert.Throws<InvalidOperationException>(() => MetadataGenerator.ParseHeader(
            source.Replace("int32_t m_count = Compute(1, 2)", "static int32_t m_count"), "Example.h"));
        Assert.Throws<InvalidOperationException>(() => MetadataGenerator.ParseHeader(
            source.Replace("int32_t m_count = Compute(1, 2)", "int32_t* m_count"), "Example.h"));
        var value = Assert.Single(MetadataGenerator.ParseHeader("""
            namespace game
            {
                LIBESTRUCT()
                struct Settings
                {
                    GENERATED_BODY()
                    LIBEPROPERTY()
                    int Count = 3;
                    float NativeOnly = 4;
                };
            }
            """, "Settings.h"));
        Assert.True(value.IsValueType);
        Assert.Equal("Count", Assert.Single(value.Fields).Name);
        Assert.Throws<InvalidOperationException>(() => MetadataGenerator.ParseHeader("""
            LIBESTRUCT()
            struct Derived : public Settings
            {
                GENERATED_BODY()
            };
            """, "Settings.h"));
    }

    private sealed class Fixture : IDisposable
    {
        public string Root { get; } = Path.Combine(Path.GetTempPath(), "libe-header-tool-" + Guid.NewGuid().ToString("N"));

        public Fixture()
        {
            Directory.CreateDirectory(Root);
        }

        public string Write(string relativePath, string contents)
        {
            var path = Path.Combine(Root, relativePath);
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllText(path, contents);
            return path;
        }

        public void Dispose()
        {
            var relative = Path.GetRelativePath(Path.GetTempPath(), Root);
            if (Path.IsPathRooted(relative) || relative == "." || relative == ".." ||
                relative.StartsWith(".." + Path.DirectorySeparatorChar, StringComparison.Ordinal))
            {
                throw new InvalidOperationException("Fixture escaped the temporary directory.");
            }

            Directory.Delete(Root, recursive: true);
        }
    }
}
