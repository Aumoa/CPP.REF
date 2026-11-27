using HeaderTool;
using Xunit;

namespace HeaderTool.Tests;

public sealed class FunctionParserTests
{
    [Fact]
    public void ParsesOnlyAnnotatedClassMembersAndKeepsTheirSourceLocations()
    {
        const string source = """
            namespace libe
            {
                LIBECLASS()
                class Sample : public Object
                {
                    GENERATED_BODY()

                public:
                    // LIBEFUNCTION() void IgnoredComment();
                    void Unmarked();
                    LIBEFUNCTION()
                    virtual void Execute() const noexcept = 0;
                    LIBEFUNCTION()
                    void Inline()
                    {
                        if (true)
                        {
                            Execute();
                        }
                    }
                protected:
                    void Internal();
                };
            }
            """;
        var type = Assert.Single(MetadataGenerator.ParseHeader(source, "Public/Sample.h"));
        Assert.Collection(type.Functions,
            method =>
            {
                Assert.Equal("Execute", method.Name);
                Assert.Equal(11, method.Line);
                Assert.True(method.IsConst);
                Assert.True(method.IsVirtual);
                Assert.True(method.IsNoexcept);
                Assert.True(method.IsPureVirtual);
            },
            method =>
            {
                Assert.Equal("Inline", method.Name);
                Assert.False(method.IsConst);
                Assert.False(method.IsVirtual);
            });
    }

    [Fact]
    public void PreservesOverrideAndFinalQualifiers()
    {
        var type = Assert.Single(MetadataGenerator.ParseHeader("""
            LIBECLASS()
            class Sample
            {
                GENERATED_BODY()
            public:
                LIBEFUNCTION() void First() override;
                LIBEFUNCTION() virtual int Second() const noexcept final;
            };
            """, "Sample.h"));
        Assert.True(type.Functions[0].IsVirtual);
        Assert.True(type.Functions[0].IsOverride);
        Assert.False(type.Functions[0].IsFinal);
        Assert.True(type.Functions[1].IsVirtual);
        Assert.True(type.Functions[1].IsFinal);
        Assert.True(type.Functions[1].IsNoexcept);
        Assert.False(type.Functions[1].IsPureVirtual);
    }

    [Fact]
    public void ParsesScalarSignaturesAndAssignsCollisionFreeNamesToUnnamedParameters()
    {
        var type = Assert.Single(MetadataGenerator.ParseHeader("""
            LIBECLASS()
            struct Sample
            {
                GENERATED_BODY()
                LIBEFUNCTION()
                int Mix(const int count, float const scale, bool enabled) const noexcept;
                LIBEFUNCTION()
                float Echo(float);
                LIBEFUNCTION()
                bool Test(bool arg1, int, int arg1Value);
                LIBEFUNCTION()
                void Empty(void);
            };
            """, "Sample.h"));
        Assert.Equal("int", type.Functions[0].ReturnType);
        Assert.True(type.Functions[0].IsConst);
        Assert.Equal(new[] { "int", "float", "bool" }, type.Functions[0].Parameters.Select(parameter => parameter.Type));
        Assert.Equal(new[] { "count", "scale", "enabled" }, type.Functions[0].Parameters.Select(parameter => parameter.Name));
        Assert.Equal("float", type.Functions[1].ReturnType);
        Assert.Equal("arg0", Assert.Single(type.Functions[1].Parameters).Name);
        Assert.Equal("bool", type.Functions[2].ReturnType);
        Assert.Equal(new[] { "arg1", "arg1ValueValue", "arg1Value" }, type.Functions[2].Parameters.Select(parameter => parameter.Name));
        Assert.Empty(type.Functions[3].Parameters);
    }

    [Fact]
    public void ParsesQualifiedMappedValuesAndConstReferencesWithoutInventingTheirMappings()
    {
        var type = Assert.Single(MetadataGenerator.ParseHeader("""
            LIBECLASS()
            struct Sample
            {
                GENERATED_BODY()
                LIBEFUNCTION()
                libe::Vector3f Offset(const ::libe::Vector3f& position, float scale);
            };
            """, "Sample.h"));
        var function = Assert.Single(type.Functions);
        Assert.Equal("libe::Vector3f", function.ReturnType);
        Assert.Equal("const ::libe::Vector3f&", function.Parameters[0].Type);
    }

    [Fact]
    public void ParsesObjectSmartPointersWithoutExpandingGeneralTemplates()
    {
        var type = Assert.Single(MetadataGenerator.ParseHeader("""
            LIBECLASS()
            struct Example
            {
                GENERATED_BODY()
                LIBEFUNCTION()
                libe::SharedRef<Node> Pass(const ::libe::SharedPtr<Node>& value, SharedRef<Node> required);
            };
            """, "Example.h"));
        var function = Assert.Single(type.Functions);
        Assert.Equal("libe::SharedRef<Node>", function.ReturnType);
        Assert.Equal("const ::libe::SharedPtr<Node>&", function.Parameters[0].Type);
        Assert.Equal("SharedRef<Node>", function.Parameters[1].Type);
    }

    [Theory]
    [InlineData("void Set(libe::SharedPtr<Node>& value);")]
    [InlineData("const libe::SharedRef<Node>& Ref();")]
    [InlineData("void Set(int& value);")]
    [InlineData("void Set(float* value);")]
    [InlineData("void Set(bool value = true);")]
    [InlineData("void Set(int values[]);")]
    [InlineData("void Set(int value, ...);")]
    [InlineData("void Set(int value,);")]
    [InlineData("void Set(int value, bool value);")]
    [InlineData("int& Value();")]
    [InlineData("static void Static();")]
    [InlineData("template<class T> void Generic();")]
    [InlineData("void Ref() &;")]
    [InlineData("void Conditional() noexcept(true);")]
    [InlineData("void Removed() = delete;")]
    [InlineData("void Dispose();")]
    [InlineData("void RetainNativeObject();")]
    [InlineData("void ReceiveNativeObject();")]
    [InlineData("void Execute(); LIBEFUNCTION() void Execute() const;")]
    public void RejectsUnsupportedAnnotatedSignatures(string declaration)
    {
        var error = Assert.Throws<InvalidOperationException>(() => MetadataGenerator.ParseHeader($$"""
            LIBECLASS()
            class Sample
            {
                GENERATED_BODY()
            public:
                LIBEFUNCTION() {{declaration}}
            };
            """, "Public/Sample.h"));
        Assert.Contains("Public/Sample.h:6:", error.Message);
        Assert.Contains("LIBEFUNCTION", error.Message);
    }

    [Theory]
    [InlineData("private")]
    [InlineData("protected")]
    public void RejectsNonPublicFunctions(string access)
    {
        var error = Assert.Throws<InvalidOperationException>(() => MetadataGenerator.ParseHeader($$"""
            LIBECLASS()
            class Sample
            {
                GENERATED_BODY()
            {{access}}:
                LIBEFUNCTION() void Execute();
            };
            """, "Sample.h"));
        Assert.Contains("public instance", error.Message);
    }

    [Fact]
    public void RejectsMarkersOutsideReflectedClassScope()
    {
        var error = Assert.Throws<InvalidOperationException>(() =>
            MetadataGenerator.ParseHeader("LIBEFUNCTION() void Free();", "Free.h"));
        Assert.Contains("Free.h:1:", error.Message);
        Assert.Contains("reflected class scope", error.Message);
    }
}
