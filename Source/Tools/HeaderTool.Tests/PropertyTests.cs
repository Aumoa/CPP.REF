using HeaderTool;
using Xunit;

namespace HeaderTool.Tests;

public sealed class PropertyTests
{
    private static ManagedClassDefinition Parse(string body)
    {
        var type = Assert.Single(MetadataGenerator.ParseHeader("""
            LIBECLASS()
            class Example : public Object
            {
                GENERATED_BODY()
            """ + "\n" + body + "\n};", "Public/Example.h"));
        return new(type.QualifiedName, "Example", "libe.Object", false, true, type.Source)
        {
            Functions = type.Functions,
        };
    }

    [Fact]
    public void FactoriesIncludeHeadersThroughConfiguredPublicAndPrivateRoots()
    {
        var directory = Path.GetFullPath(Path.Combine("Artifacts", "Tests", "long path 한글"));
        var types = new[]
        {
            new ManagedClassDefinition("PublicType", "PublicType", "libe.Object", false, true, "Api/Nested/PublicType.h"),
            new ManagedClassDefinition("PrivateType", "PrivateType", "libe.Object", false, true, "Internal/PrivateType.h"),
        };
        var source = ObjectBindingGenerator.GenerateFactories(types, directory, "GetFactories",
            [Path.Combine(directory, "Api"), Path.Combine(directory, "Internal")]);

        Assert.Contains("#include \"Nested/PublicType.h\"", source);
        Assert.Contains("#include \"PrivateType.h\"", source);
        Assert.DoesNotContain("../", source);
    }

    [Fact]
    public void InfersNamesAndKeepsEachAccessorVisibility()
    {
        var type = Parse("""
            protected:
                LIBEFUNCTION(Property)
                bool IsActiveSelf() const;
            public:
                LIBEFUNCTION(Property)
                void SetActiveSelf(bool enabled);
                LIBEFUNCTION(Property, Name=DisplayName)
                int GetScriptDisplayName() const;
                LIBEFUNCTION(Name = DisplayName, Property)
                void SetScriptDisplayName(int value);
                LIBEFUNCTION()
                int GetOrdinaryFunction() const;
                LIBEFUNCTION(Name=ReadValue)
                int ReadNativeValue() const;
            """);
        var properties = PropertyModel.Create(type);
        var active = Assert.Single(properties, property => property.Name == "ActiveSelf");
        Assert.Equal("public", active.Access);
        Assert.Equal("protected", active.Getter!.Access);
        Assert.Equal("public", active.Setter!.Access);
        Assert.Equal("bool", active.Type);
        Assert.Equal("DisplayName", properties[1].Name);
        Assert.NotNull(properties[1].Setter);
        var source = CSharpGenerator.Generate([type]);
        Assert.Contains("public bool ActiveSelf", source);
        Assert.Contains("protected get", source);
        Assert.Contains("public int GetOrdinaryFunction()", source);
        Assert.Contains("public int ReadValue()", source);
        Assert.DoesNotContain("public int ReadNativeValue()", source);
        Assert.DoesNotContain("public bool IsActiveSelf()", source);
    }

    [Theory]
    [InlineData("public: LIBEFUNCTION(Property) bool IsValue(); LIBEFUNCTION(Property) bool GetValue();", "Multiple getters")]
    [InlineData("public: LIBEFUNCTION(Property) int GetValue(); LIBEFUNCTION(Property) void SetValue(float value);", "types must match")]
    [InlineData("public: LIBEFUNCTION(Property) void GetValue();", "Expected Is")]
    [InlineData("public: LIBEFUNCTION(Property) int IsValue();", "must return bool")]
    [InlineData("public: LIBEFUNCTION(Property) int SetValue(int value);", "Expected Is")]
    [InlineData("public: LIBEFUNCTION(Property) void SetValue(int a, int b);", "Expected Is")]
    [InlineData("public: LIBEFUNCTION(Property) bool Enable();", "Is/Get/Set")]
    [InlineData("public: LIBEFUNCTION(Property) int GetValue(); LIBEFUNCTION() void Value();", "conflicts")]
    [InlineData("public: LIBEFUNCTION(Property) int GetValue(); LIBEFUNCTION(Name=Value) void Read();", "conflicts")]
    [InlineData("public: LIBEFUNCTION(Property) int GetExample();", "conflicts")]
    [InlineData("public: LIBEFUNCTION(Property) bool GetIsAlive();", "conflicts")]
    [InlineData("public: LIBEFUNCTION(Property) void SetValue(int a); LIBEFUNCTION(Property) void SetValue(float b);", "Overloaded")]
    public void DiagnosesUnrepresentablePropertiesAtTheirDeclarations(string body, string message)
    {
        var error = Assert.Throws<InvalidOperationException>(() => PropertyModel.Create(Parse(body)));
        Assert.Contains("Public/Example.h:", error.Message);
        Assert.Contains(message, error.Message);
    }

    [Fact]
    public void ManglesFullBindingContractsWithoutDependingOnAccessorPresentation()
    {
        var getter = Parse("public: LIBEFUNCTION(Property) int GetValue() const;").Functions.Single();
        var ordinary = getter with
        {
            PropertyName = null,
            ManagedNameOverride = "ReadValue",
            Access = "private",
        };
        var name = getter.GetBindingName("game::Example");
        Assert.Matches("^LibeFn_[a-f0-9]{64}$", name);
        Assert.Equal(name, ordinary.GetBindingName("game::Example"));
        Assert.NotEqual(name, getter.GetBindingName("other::Example"));
        Assert.NotEqual(name, (getter with
        {
            IsConst = false,
        }).GetBindingName("game::Example"));
        Assert.NotEqual(name, (getter with
        {
            ReturnType = "float",
        }).GetBindingName("game::Example"));

        var conversion = new ValueConversion("Game.Value", "Wire", "Game.Wire", "ToWire", "FromWire",
            "Game.ToWire", "Game.FromWire", "Wire.h", 4, "contract1");
        var mapped = getter with
        {
            ReturnConversion = conversion,
        };
        Assert.NotEqual(mapped.GetBindingName("game::Example"), (mapped with
        {
            ReturnConversion = conversion with
            {
                ContractId = "contract2",
            },
        }).GetBindingName("game::Example"));

        var source = CSharpGenerator.Generate([new("game::Example", "Game.Example", "libe.Object", false, true)
        {
            Functions = [getter],
        }]);
        Assert.Contains("LibeGeneratedNativeCalls.InvokeNativeFunction(this, global::Game.Example.s_" + name, source);
        Assert.Contains("file static class LibeGeneratedNativeCalls", source);
    }

    [Theory]
    [InlineData("Property, DisplayName", "Unknown LIBEFUNCTION attribute")]
    [InlineData("Property=true", "takes no value")]
    [InlineData("Name", "Name=<identifier>")]
    [InlineData("Name=42", "Name=<identifier>")]
    [InlineData("Name=First, Name=Second", "Duplicate LIBEFUNCTION attribute Name")]
    [InlineData("Property, Property", "Duplicate LIBEFUNCTION attribute Property")]
    [InlineData("Property,", "Expected a comma followed")]
    [InlineData("Name=GetType", "conflicts with the managed Object API")]
    public void RejectsInvalidFunctionAnnotationArguments(string attributes, string message)
    {
        var error = Assert.Throws<InvalidOperationException>(() => Parse($"public: LIBEFUNCTION({attributes}) int GetValue();"));
        Assert.Contains("Public/Example.h:", error.Message);
        Assert.Contains(message, error.Message);
    }

    [Fact]
    public void RejectsOrdinaryMethodsWithTheSameExposedName()
    {
        var type = Parse("public: LIBEFUNCTION(Name=Read) int NativeRead(); LIBEFUNCTION() int Read();");
        var error = Assert.Throws<InvalidOperationException>(() => CSharpGenerator.Generate([type]));
        Assert.Contains("Public/Example.h:", error.Message);
        Assert.Contains("name Read conflicts", error.Message);
    }
}
