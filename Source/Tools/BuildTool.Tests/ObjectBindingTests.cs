using System.Reflection;
using System.Runtime.InteropServices;
using System.Runtime.Loader;
using BuildTool.Execution;
using BuildTool.ProjectModel;
using BuildTool.Rules;
using BuildTool.Installations;
using Xunit;

namespace BuildTool.Tests;

public sealed class ObjectBindingTests
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate nint GetApi();

    private sealed class ScriptContext(string directory) : AssemblyLoadContext(isCollectible: true)
    {
        protected override Assembly? Load(AssemblyName name)
        {
            var path = Path.Combine(directory, name.Name + ".dll");
            if (!File.Exists(path))
            {
                return null;
            }
            using var stream = File.OpenRead(path);
            return LoadFromStream(stream);
        }
    }

    [Theory]
    [InlineData(BuildConfiguration.Debug)]
    [InlineData(BuildConfiguration.Release)]
    public async Task GeneratedConstructorsCreateAndReleaseRealNativeObjects(BuildConfiguration name)
    {
        using var fixture = new GenerationFixture(shortPath: true);
        fixture.CopyEngineRuntime();
        var valuesRule = fixture.Module("Values", """
            GenerateReflection = true,
            PublicDependencies = ["libe.CoreObject", "libe.Numerics"],
            BindingMappings =
            [
                new()
                {
                    NativeType = "game::Manual",
                    ManagedType = "Example.Manual",
                    ProviderModule = "test.Values",
                    NativeHeader = "Manual.h",
                    IsObject = true,
                    InputFiles = ["Public/Manual.h", "Scripts/Manual.cs"],
                },
                new()
                {
                    NativeType = "game::Payload",
                    ManagedType = "Example.Payload",
                    ProviderModule = "test.Values",
                    NativeHeader = "PayloadBinding.h",
                    NativeBoundaryType = "game::PayloadWire",
                    ManagedBoundaryType = "Example.PayloadWire",
                    BoundarySize = 8,
                    NativeToBoundary = "game::ToWire",
                    NativeFromBoundary = "game::FromWire",
                    ManagedToBoundary = "Example.PayloadConverter.ToWire",
                    ManagedFromBoundary = "Example.PayloadConverter.FromWire",
                    Forms = BindingValueForms.Value | BindingValueForms.ReadOnlyReference | BindingValueForms.ReturnValue,
                    InputFiles = ["Public/PayloadBinding.h", "Scripts/Payload.cs"],
                },
            ],
            """);
        var valuesDirectory = Path.GetDirectoryName(valuesRule)!;
        File.WriteAllText(Path.Combine(valuesDirectory, "Public", "Manual.h"), """
            #pragma once
            #include "Object.h"
            #include "ReflectionMacros.h"
            #include "Manual.generated.h"
            namespace game
            {
                LIBECLASS()
                class Manual final : public libe::Object
                {
                    GENERATED_BODY()
                public:
                    Manual() = default;
                };
            }
            """);
        Directory.CreateDirectory(Path.Combine(valuesDirectory, "Scripts"));
        File.WriteAllText(Path.Combine(valuesDirectory, "Scripts", "Manual.cs"), """
            namespace Example;
            public sealed class Manual : global::libe.Object
            {
                public Manual() : base("game::Manual")
                {
                }

                private Manual(global::libe.NativeObjectReference reference) : base(reference)
                {
                }

                [global::System.Runtime.CompilerServices.ModuleInitializer]
                internal static void Register()
                {
                    global::libe.NativeObjectRuntime.RegisterType(typeof(Manual), "game::Manual", static reference => new Manual(reference));
                }
            }
            """);
        File.WriteAllText(Path.Combine(valuesDirectory, "Public", "Values.h"), """
            #pragma once
            #include <type_traits>
            namespace game
            {
                struct alignas(64) Payload
                {
                    int Count;
                    float Position;
                };

                template<class ArchiveType>
                void SerializeArchive(ArchiveType& archive, Payload& value)
                {
                    archive.Field(0, value.Count);
                    archive.Field(1, value.Position);
                }

                template<class Builder>
                void DescribeArchive(Builder& builder, std::type_identity<Payload>)
                {
                    builder.Name("game::Payload");
                    builder.template Field<int>("Count");
                    builder.template Field<float>("Position");
                }
            }
            """);
        File.WriteAllText(Path.Combine(valuesDirectory, "Public", "PayloadBinding.h"), """
            #pragma once
            #include "Values.h"
            #include <stdexcept>

            namespace game
            {
                struct PayloadWire
                {
                    float Position;
                    int Count;
                };

                inline Payload FromWire(PayloadWire value)
                {
                    if (value.Count == -757)
                    {
                        throw std::runtime_error("native input conversion failed");
                    }
                    return Payload
                    {
                        .Count = value.Count - 20,
                        .Position = (value.Position - 100) * 2,
                    };
                }

                inline PayloadWire ToWire(const Payload& value)
                {
                    if (value.Count == 99)
                    {
                        throw std::runtime_error("native output conversion failed");
                    }
                    return PayloadWire
                    {
                        .Position = value.Position / 2 + 100,
                        .Count = value.Count + 20,
                    };
                }
            }
            """);
        Directory.CreateDirectory(Path.Combine(valuesDirectory, "Scripts"));
        File.WriteAllText(Path.Combine(valuesDirectory, "Scripts", "Payload.cs"), """
            using System.Runtime.InteropServices;
            namespace Example;

            public readonly record struct Payload(float Position, int Count);

            [StructLayout(LayoutKind.Sequential, Pack = 4)]
            public struct PayloadWire
            {
                public float Position;
                public int Count;
            }

            public static class PayloadConverter
            {
                public static PayloadWire ToWire(Payload value)
                {
                    if (value.Count == int.MinValue)
                    {
                        throw new ArgumentException("managed input conversion failed");
                    }
                    return new PayloadWire
                    {
                        Position = value.Position + 100,
                        Count = value.Count + 20,
                    };
                }

                public static Payload FromWire(PayloadWire value)
                {
                    if (value.Count == 78)
                    {
                        throw new ArgumentException("managed output conversion failed");
                    }
                    return new Payload(value.Position - 100, value.Count - 20);
                }
            }
            """);
        fixture.Module("Base", "GenerateReflection = true, PublicDependencies = [\"libe.CoreObject\", \"libe.Numerics\", \"test.Values\"],");
        var baseDirectory = Path.Combine(fixture.Root, "Source", "Runtime", "Base");
        File.WriteAllText(Path.Combine(valuesDirectory, "Public", "SampleKind.h"), """
            #pragma once
            #include "ReflectionMacros.h"
            #include <cstdint>

            namespace game
            {
                LIBEENUM()
                enum class SampleKind : std::int16_t
                {
                    Negative = -0x12,
                    Next,
                    Alias = Next,
                    Default = 0,
                };
            }
            """);
        File.WriteAllText(Path.Combine(valuesDirectory, "Public", "StructValues.h"), """
            #pragma once
            #include "SampleKind.h"
            #include "Values.h"
            #include "Vector.h"
            #include "NumericsArchive.h"
            #include "StructValues.generated.h"
            namespace game
            {
                LIBESTRUCT()
                struct InnerValue
                {
                    GENERATED_BODY()
                    LIBEPROPERTY()
                    float Weight = 2;
                    int NativeOnly = 73;
                };

                LIBESTRUCT()
                struct SampleValue
                {
                    GENERATED_BODY()
                    LIBEPROPERTY()
                    InnerValue Part;
                    LIBEPROPERTY()
                    SampleKind Kind = SampleKind::Default;
                    LIBEPROPERTY()
                    libe::Vector3f Position;
                    LIBEPROPERTY()
                    Payload Manual
                    {
                    };
                    LIBEPROPERTY()
                    bool Enabled = false;
                private:
                    LIBEPROPERTY()
                    int m_secret = 17;
                public:
                    int GetSecret() const
                    {
                        return m_secret;
                    }
                };
            }
            """);
        File.WriteAllText(Path.Combine(valuesDirectory, "Scripts", "SampleValue.cs"), """
            namespace Game;
            public partial struct SampleValue
            {
                public void SetSecret(int value)
                {
                    m_secret = value;
                }
            }
            """);
        File.WriteAllText(Path.Combine(baseDirectory, "Public", "Base.h"), """
            #pragma once
            #include "Object.h"
            #include "ReflectionMacros.h"
            #include "Transform.h"
            #include "Color.h"
            #include "Values.h"
            #include "SharedRef.h"
            #include "Manual.h"
            #include <stdexcept>
            #include "ScriptText.h"
            #include "StructValues.h"
            #include "BasicArchive.h"
            #include "BinarySerializer.h"
            #include "NumericsArchive.h"
            #include "Threading/Tasks/CancellationToken.h"
            #include "Threading/Tasks/TaskScheduler.h"
            #include "Base.generated.h"

            namespace bindings::test
            {
                static_assert(libe::Colorf() == libe::Colorf::Transparent());
                static_assert(libe::Color<double>(1, 2, 3).A == 1);
                static_assert(libe::Colorf::Lerp(libe::Colorf::Black(), libe::Colorf::White(), 2).R == 2);
                static_assert((libe::Colorf(2, 3, 4, 0.5f) * libe::Colorf(3, 2, 1, 0.5f)).ToArray()[3] == 0.25f);
                static_assert(libe::Colorf(libe::Vector4f(1, 2, 3, 4)).ToVector()[2] == 3);

                LIBECLASS()
                class Base : public libe::Object
                {
                    GENERATED_BODY()

                public:
                    Base();
                    virtual ~Base() noexcept override;

                    LIBEFUNCTION()
                    virtual game::SampleValue EchoSample(const game::SampleValue& value)
                    {
                        if (value.Part.NativeOnly != 73 || value.GetSecret() != 17)
                        {
                            throw std::logic_error("Struct wire included hidden state or lost a private field.");
                        }
                        auto result = value;
                        result.Part.NativeOnly = 999;
                        result.Part.Weight += 3;
                        result.Position[1] += 7;
                        result.Manual.Count += 2;
                        result.Enabled = !result.Enabled;
                        return result;
                    }

                    LIBEFUNCTION()
                    game::SampleValue InvokeSample(game::SampleValue value)
                    {
                        return EchoSample(value);
                    }

                    LIBEFUNCTION()
                    game::SampleKind AdvanceKind(const game::SampleKind& value) const
                    {
                        bool hasEnum = false;
                        for (const auto* type : game::SampleValue::StaticType()->GetAssembly()->GetTypes())
                        {
                            if (type->GetFullName() == libe::String(u"game::SampleKind"))
                            {
                                hasEnum = type->IsEnum() && type->IsValueType() && !type->CanCreateInstance();
                            }
                        }
                        if (!hasEnum)
                        {
                            throw std::logic_error("Missing native enum metadata.");
                        }
                        return value == game::SampleKind::Negative ? game::SampleKind::Alias : value;
                    }

                    LIBEFUNCTION(Property)
                    game::SampleValue GetSample() const
                    {
                        return m_sample;
                    }

                    LIBEFUNCTION(Property)
                    void SetSample(const game::SampleValue& value)
                    {
                        m_sample = value;
                    }

                    LIBEFUNCTION()
                    bool RoundTripSample()
                    {
                        libe::BinaryWriter writer;
                        Serialize(writer);
                        const auto expected = m_sample;
                        m_sample = {};
                        libe::BinaryReader reader(writer.GetSerializer().GetData());
                        // The containing Object schema and nested struct schema share one payload header.
                        Serialize(reader);
                        return expected.Part.Weight == m_sample.Part.Weight &&
                            expected.Kind == m_sample.Kind &&
                            expected.Position == m_sample.Position &&
                            expected.Manual.Count == m_sample.Manual.Count &&
                            expected.Enabled == m_sample.Enabled && m_sample.GetSecret() == 17;
                    }

                private:
                    LIBEPROPERTY()
                    game::SampleValue m_sample;
                public:

                    LIBEFUNCTION()
                    libe::SharedPtr<Base> EchoObject(libe::SharedPtr<Base> value) const
                    {
                        return value;
                    }

                    LIBEFUNCTION()
                    libe::Task<libe::SharedPtr<Base>> EchoObjectAsync(libe::SharedPtr<Base> value,
                        libe::CancellationToken token = {})
                    {
                        token.ThrowIfCancellationRequested();
                        co_return value;
                    }

                    LIBEFUNCTION()
                    libe::Task<game::Payload> EchoPayloadAsync(game::Payload value)
                    {
                        co_return value;
                    }

                    LIBEFUNCTION()
                    libe::Task<> WaitAsync(libe::CancellationToken token = {})
                    {
                        token.ThrowIfCancellationRequested();
                        co_await m_asyncGate.GetTask();
                        token.ThrowIfCancellationRequested();
                    }

                    LIBEFUNCTION()
                    libe::Task<int> ReadAsync(bool fail)
                    {
                        const auto value = co_await m_asyncGate.GetTask();
                        if (fail)
                        {
                            throw std::logic_error("asynchronous native failure");
                        }
                        co_return value;
                    }

                    LIBEFUNCTION()
                    void ReleaseAsyncGate()
                    {
                        libe::TaskScheduler scheduler(1);
                        (void)scheduler.Run([this]
                        {
                            m_asyncGate.TrySetResult(37);
                        });
                    }

                    LIBEFUNCTION()
                    libe::SharedRef<Base> EchoReference(const libe::SharedRef<Base>& value) const
                    {
                        return value;
                    }

                    LIBEFUNCTION(Property)
                    libe::SharedPtr<Base> GetStored() const
                    {
                        return m_stored;
                    }

                    LIBEFUNCTION(Property)
                    void SetStored(const libe::SharedPtr<Base>& value)
                    {
                        m_stored = value;
                    }

                    LIBEFUNCTION()
                    virtual bool AcceptText(const libe::ScriptText& value)
                    {
                        return value.Value.View() == std::u16string_view(u"한글\0끝", 4);
                    }

                    LIBEFUNCTION(Property, Name=Name)
                    libe::String GetScriptName() const
                    {
                        return m_name;
                    }

                    LIBEFUNCTION(Property, Name=Name)
                    void SetScriptName(const libe::ScriptText& value)
                    {
                        m_name = value.Value;
                    }

                    LIBEFUNCTION()
                    virtual libe::String GetCaption()
                    {
                        return TEXT("native caption");
                    }

                    LIBEFUNCTION()
                    libe::String InvokeCaption()
                    {
                        return GetCaption();
                    }

                    LIBEFUNCTION()
                    libe::String ReadManagedIdentity() const
                    {
                        const auto* type = GetManagedType();
                        return type == nullptr ? libe::String() : type->GetQualifiedName();
                    }

                    LIBEFUNCTION()
                    bool SharesManagedIdentity(const libe::SharedRef<Base>& other) const
                    {
                        return GetManagedType() != nullptr && GetManagedType() == other->GetManagedType() &&
                            GetType() == Base::StaticType();
                    }

                    LIBEFUNCTION()
                    bool InvokeText(const libe::ScriptText& value)
                    {
                        return AcceptText(value);
                    }

                    LIBEFUNCTION()
                    libe::SharedRef<Base> SelfReference()
                    {
                        return AsRef();
                    }

                    LIBEFUNCTION()
                    libe::SharedPtr<libe::Object> EchoRoot(libe::SharedPtr<libe::Object> value)
                    {
                        return value;
                    }

                    LIBEFUNCTION()
                    libe::SharedRef<game::Manual> MakeManual()
                    {
                        return libe::MakeShared<game::Manual>();
                    }

                    LIBEFUNCTION()
                    libe::SharedPtr<Base> DestroyAndReturn(libe::SharedPtr<Base> value)
                    {
                        value.Destroy();
                        return value;
                    }


                    LIBEFUNCTION()
                    void Mark();

                    LIBEFUNCTION()
                    virtual void Virtual();

                    LIBEFUNCTION()
                    void InvokeVirtual()
                    {
                        Virtual();
                    }

                    LIBEFUNCTION()
                    virtual float Adjust(float value)
                    {
                        return value * 2.0f;
                    }

                    LIBEFUNCTION()
                    virtual libe::Vector3f ShiftVector(const libe::Vector3f& value, float scale, int count, bool enabled) const
                    {
                        return enabled ? value * scale + libe::Vector3f(static_cast<float>(count)) : value;
                    }

                    LIBEFUNCTION()
                    libe::Vector3f InvokeShiftVector(libe::Vector3f value, float scale, int count, bool enabled) const
                    {
                        return ShiftVector(value, scale, count, enabled);
                    }

                    LIBEFUNCTION()
                    virtual game::Payload AdjustPayload(int mode, const game::Payload& value, float scale, bool enabled) const
                    {
                        return game::Payload
                        {
                            .Count = value.Count + mode,
                            .Position = enabled ? value.Position * scale : value.Position,
                        };
                    }

                    LIBEFUNCTION()
                    int ProbePayload(int mode) const
                    {
                        const game::Payload value
                        {
                            .Count = mode == 1 ? 99 : mode == 2 ? 58 : 3,
                            .Position = 6,
                        };
                        return AdjustPayload(mode, value, 2, true).Count;
                    }

                    LIBEFUNCTION()
                    virtual libe::Transformf AdjustPose(libe::Transformf value, libe::Quaternionf rotation) const
                    {
                        value.Rotation = rotation;
                        return value;
                    }

                    LIBEFUNCTION()
                    libe::Transformf InvokePose(libe::Transformf value, libe::Quaternionf rotation) const
                    {
                        return AdjustPose(value, rotation);
                    }

                    LIBEFUNCTION()
                    virtual void ObserveVector(libe::Vector3f value)
                    {
                        m_value = static_cast<int>(value[0]);
                    }

                    LIBEFUNCTION()
                    void InvokeObserve(libe::Vector3f value)
                    {
                        ObserveVector(value);
                    }

                    LIBEFUNCTION()
                    float InvokeAdjust(float value)
                    {
                        return Adjust(value);
                    }

                    LIBEFUNCTION()
                    virtual bool Toggle(bool value)
                    {
                        return !value;
                    }

                    LIBEFUNCTION()
                    bool InvokeToggle(bool value)
                    {
                        return Toggle(value);
                    }

                    LIBEFUNCTION()
                    int InvokeCalculate(int value)
                    {
                        return Calculate(value, 2.0f, false);
                    }

                    LIBEFUNCTION()
                    int InvokeStoredCalculate(int value)
                    {
                        return m_stored->Calculate(value, 2.0f, false);
                    }

                    LIBEFUNCTION()
                    bool CatchNativeFailure()
                    {
                        try
                        {
                            Calculate(-456, 1.0f, false);
                        }
                        catch (const std::runtime_error& error)
                        {
                            return std::string_view(error.what()) == "scalar method failure";
                        }
                        return false;
                    }

                    LIBEFUNCTION()
                    void Fail() const;

                    void Fail()
                    {
                        throw std::runtime_error("wrong unmarked overload");
                    }

                    LIBEFUNCTION()
                    libe::Vector3f SelfDestroy(libe::Vector3f value);

                    LIBEFUNCTION()
                    game::Payload EchoPayload(const game::Payload& value) const
                    {
                        return game::Payload
                        {
                            .Count = value.Count + 3,
                            .Position = value.Position + 2,
                        };
                    }

                    LIBEFUNCTION()
                    libe::Vector3f EchoVector(libe::Vector3f value) const noexcept
                    {
                        return value;
                    }

                    LIBEFUNCTION()
                    libe::Vector3f Offset(const libe::Vector3f& value, float scale, int count, bool enabled) const
                    {
                        return enabled ? value * scale + libe::Vector3f(static_cast<float>(count)) : value;
                    }

                    LIBEFUNCTION()
                    libe::Vector3f FailVector(libe::Vector3f)
                    {
                        throw std::runtime_error("mapped method failure");
                    }

                    LIBEFUNCTION()
                    libe::Vector2f EchoVector2f(libe::Vector2f value) const noexcept
                    {
                        return value;
                    }

                    LIBEFUNCTION()
                    libe::Vector4f EchoVector4f(libe::Vector4f value) const noexcept
                    {
                        return value;
                    }

                    LIBEFUNCTION()
                    libe::Colorf EchoColor(const libe::Colorf& value) const noexcept
                    {
                        return value;
                    }

                    LIBEFUNCTION()
                    libe::Colorf DecodeColor(libe::Colorf value) const noexcept
                    {
                        return libe::Colorf::FromSrgb(value);
                    }

                    LIBEFUNCTION()
                    libe::Quaternionf EchoQuaternionf(libe::Quaternionf value) const noexcept
                    {
                        return value;
                    }

                    LIBEFUNCTION()
                    libe::Matrix2x2f EchoMatrix2x2f(libe::Matrix2x2f value) const noexcept
                    {
                        return value;
                    }

                    LIBEFUNCTION()
                    libe::Matrix3x2f EchoMatrix3x2f(libe::Matrix3x2f value) const noexcept
                    {
                        return value;
                    }

                    LIBEFUNCTION()
                    libe::Matrix3x3f EchoMatrix3x3f(libe::Matrix3x3f value) const noexcept
                    {
                        return value;
                    }

                    LIBEFUNCTION()
                    libe::Matrix4x4f EchoMatrix4x4f(libe::Matrix4x4f value) const noexcept
                    {
                        return value;
                    }

                    LIBEFUNCTION()
                    libe::Transformf EchoTransformf(libe::Transformf value) const noexcept
                    {
                        return value;
                    }


                    LIBEFUNCTION()
                    int CheckGcLifetime() const;

                    LIBEFUNCTION()
                    int CheckArgumentGc(libe::SharedRef<Base> value) const;

                    LIBEFUNCTION()
                    bool DestroyArgument(libe::SharedRef<Base> value) const;

                    LIBEFUNCTION(Name=EchoInt)
                    int EchoNativeInt(int value) const noexcept
                    {
                        return value;
                    }

                    LIBEFUNCTION()
                    float EchoFloat(float value) const noexcept
                    {
                        return value;
                    }

                    LIBEFUNCTION()
                    bool Not(bool value) const noexcept
                    {
                        return !value;
                    }

                    LIBEFUNCTION()
                    void SetValue(const int value, float const factor, bool enabled)
                    {
                        m_value = enabled ? value + static_cast<int>(factor) : 0;
                    }

                    LIBEFUNCTION()
                    int GetValue() const noexcept
                    {
                        return m_value;
                    }

                    LIBEFUNCTION(Name=Evaluate)
                    virtual int Calculate(int value, float scale, bool negate) const
                    {
                        return static_cast<int>(value * scale) * (negate ? -1 : 1);
                    }

                    LIBEFUNCTION()
                    int FailWithValue(int code)
                    {
                        throw std::runtime_error(code == -7 ? "scalar method failure" : "wrong argument");
                    }

                    LIBEFUNCTION()
                    float Overloaded(float value) const noexcept
                    {
                        return value;
                    }

                    float Overloaded(int) const noexcept
                    {
                        return -999.0f;
                    }

                    LIBEFUNCTION()
                    int Sum(int result, int arguments, int name, int stackalloc, int event, int global) const noexcept
                    {
                        return result + arguments + name + stackalloc + event + global;
                    }

                    LIBEFUNCTION()
                    int Ignored(int, bool enabled) const noexcept
                    {
                        return enabled ? 73 : -73;
                    }

                private:
                    libe::String m_name;
                    libe::SharedPtr<Base> m_stored;
                    libe::TaskCompletionSource<int> m_asyncGate;
                    int m_value = 0;
                };
            }
            """);
        var propertyHeader = Path.Combine(baseDirectory, "Public", "Base.h");
        var accessors = new System.Text.StringBuilder();
        foreach (var getter in new[] { "private", "protected", "public" })
        {
            foreach (var setter in new[] { "private", "protected", "public" })
            {
                var property = "Pair" + getter + setter;
                accessors.Append($$"""
                    {{getter}}:
                        LIBEFUNCTION(Property)
                        int Get{{property}}() const
                        {
                            return m_propertyValue;
                        }
                    {{setter}}:
                        LIBEFUNCTION(Property)
                        void Set{{property}}(int value)
                        {
                            m_propertyValue = value;
                        }

                    """);
            }
        }
        foreach (var access in new[] { "private", "protected", "public" })
        {
            accessors.Append($$"""
                {{access}}:
                    LIBEFUNCTION(Property)
                    int GetRead{{access}}() const
                    {
                        return m_propertyValue;
                    }
                    LIBEFUNCTION(Property)
                    void SetWrite{{access}}(int value)
                    {
                        m_propertyValue = value;
                    }

                """);
        }
        accessors.Append("""
            protected:
                LIBEFUNCTION(Property)
                bool IsActiveSelf() const
                {
                    return m_isActiveSelf;
                }
                LIBEFUNCTION(Property)
                void SetPosition(const libe::Vector3f& value)
                {
                    m_position = value;
                }
            public:
                LIBEFUNCTION(Property)
                void SetActiveSelf(bool value)
                {
                    m_isActiveSelf = value;
                }
                LIBEFUNCTION(Property)
                libe::Vector3f GetPosition() const
                {
                    return m_position;
                }
            private:
                bool m_isActiveSelf = false;
                libe::Vector3f m_position;

            """);
        File.WriteAllText(propertyHeader, File.ReadAllText(propertyHeader).Replace("int m_value = 0;",
            "int m_value = 0;\n" + accessors + "\nprivate:\n    int m_propertyValue = 0;"));
        File.WriteAllText(Path.Combine(baseDirectory, "Public", "Mirror.h"), """
            #pragma once
            #include "Base.h"
            #include "Mirror.generated.h"

            namespace bindings::test
            {
                LIBECLASS()
                class Mirror : public Base
                {
                    GENERATED_BODY()

                public:
                    LIBEFUNCTION()
                    libe::Vector3f Echo(const libe::Vector3f& value) const
                    {
                        return value;
                    }
                };
            }
            """);
        Directory.CreateDirectory(Path.Combine(baseDirectory, "Scripts"));
        var markBindingName = new HeaderTool.ReflectedFunction("Mark", 0).GetBindingName("bindings::test::Base");
        File.WriteAllText(Path.Combine(baseDirectory, "Scripts", "Stale.cs"), $$"""
            namespace Bindings.Test;

            public partial class Base
            {
                // Simulates an earlier generated wrapper for a now-changed native signature.
                public void CallStaleSignature()
                {
                    InvokeNativeFunction(this,
                        new global::libe.NativeFunction("LibeFn_stale", "bindings::test::Base::EchoNativeInt() const->int", 0, 1), default);
                }

                [global::System.Runtime.CompilerServices.UnsafeAccessor(global::System.Runtime.CompilerServices.UnsafeAccessorKind.Method)]
                private static extern uint InvokeNativeFunction(global::libe.Object receiver, global::libe.NativeFunction function,
                    global::System.ReadOnlySpan<uint> arguments);

            #if DEBUG
                public void CallMarkWithExtraWord(bool inResult)
                {
                    global::System.Span<uint> extra = stackalloc uint[1];
                    InvokeNativeFunction(this, s_{{markBindingName}}, inResult ? default : extra, inResult ? extra : default);
                }

                [global::System.Runtime.CompilerServices.UnsafeAccessor(global::System.Runtime.CompilerServices.UnsafeAccessorKind.Method)]
                private static extern void InvokeNativeFunction(global::libe.Object receiver, global::libe.NativeFunction function,
                    global::System.ReadOnlySpan<uint> arguments, global::System.Span<uint> result);
            #endif
            }

            public sealed class Mismatched : Base
            {
                public Mismatched() : base("game::Manual")
                {
                }
            }
            """);
        File.WriteAllText(Path.Combine(baseDirectory, "Private", "Base.cpp"), """
            #include "Base.h"
            #include "ObjectBinding.h"
            #include <thread>

            namespace
            {
                int s_created = 0;
                int s_destroyed = 0;
                int s_wrongThread = 0;
                int s_calls = 0;
                int s_resolutions = 0;
                int (*s_collectCallback)() = nullptr;
                const libe::NativeObjectApi* s_api = nullptr;
                std::thread::id s_owner;
            }
            bindings::test::Base::Base()
            {
                if (s_created == 0)
                {
                    s_owner = std::this_thread::get_id();
                }
                ++s_created;
            }
            bindings::test::Base::~Base() noexcept
            {
                ++s_destroyed;
                if (s_owner != std::this_thread::get_id())
                {
                    ++s_wrongThread;
                }
            }
            int bindings::test::Base::CheckGcLifetime() const
            {
                return s_collectCallback();
            }
            int bindings::test::Base::CheckArgumentGc(libe::SharedRef<Base> value) const
            {
                const auto before = s_destroyed;
                const auto rooted = s_collectCallback();
                return rooted != 0 && value && before == s_destroyed ? 1 : 0;
            }
            bool bindings::test::Base::DestroyArgument(libe::SharedRef<Base> value) const
            {
                const auto before = s_destroyed;
                value.Destroy();
                return before == s_destroyed;
            }
            extern "C" LIBE_BINDING_EXPORT void ProbeGcCallback(int (*callback)()) noexcept
            {
                s_collectCallback = callback;
            }
            void bindings::test::Base::Mark()
            {
                ++s_calls;
            }
            void bindings::test::Base::Virtual()
            {
                s_calls += 100;
            }
            void bindings::test::Base::Fail() const
            {
                throw std::runtime_error("native method failure");
            }
            libe::Vector3f bindings::test::Base::SelfDestroy(libe::Vector3f value)
            {
                const auto destroyed = s_destroyed;
                Destroy();
                if (s_destroyed != destroyed)
                {
                    throw std::runtime_error("The active native method lost its lifetime pin.");
                }
                ++s_calls;
                return value;
            }
            extern "C" const libe::NativeObjectApi* LibeGetObjectBindingApi() noexcept;

            int32_t CountResolve(const char16_t* name, uint32_t length,
                const libe::NativeObjectMethod** result, void** error) noexcept
            {
                ++s_resolutions;
                return s_api->ResolveMethod(name, length, result, error);
            }

            extern "C" LIBE_BINDING_EXPORT const libe::NativeObjectApi* ProbeApi() noexcept
            {
                s_api = LibeGetObjectBindingApi();
                static auto api = *s_api;
                api.ResolveMethod = CountResolve;
                return &api;
            }

            extern "C" LIBE_BINDING_EXPORT int ProbeStats(int index) noexcept
            {
                if (index == 0)
                {
                    return s_created;
                }
                if (index == 1)
                {
                    return s_destroyed;
                }
                if (index == 2)
                {
                    return s_wrongThread;
                }
                if (index == 4)
                {
                    return s_resolutions;
                }
                return s_calls;
            }
            """);
        fixture.Module("Hidden", "GenerateReflection = true, PublicDependencies = [\"test.Base\"],");
        var hiddenDirectory = Path.Combine(fixture.Root, "Source", "Runtime", "Hidden");
        File.WriteAllText(Path.Combine(hiddenDirectory, "Public", "Hidden.h"), """
            #pragma once
            #include "Base.h"
            #include "Hidden.generated.h"
            namespace bindings::hidden
            {
                LIBECLASS()
                class Hidden final : public test::Base
                {
                    GENERATED_BODY()
                };
            }
            """);
        fixture.Module("Entry", "GenerateReflection = true, PublicDependencies = [\"test.Base\", \"test.Hidden\"], ManagedReferences = [\"test.Values\"],");
        var entryDirectory = Path.Combine(fixture.Root, "Source", "Runtime", "Entry");
        File.WriteAllText(Path.Combine(entryDirectory, "Private", "Entry.cpp"), "#include \"Bindings.h\"\n");
        File.WriteAllText(Path.Combine(entryDirectory, "Private", "Bindings.h"), """
            #pragma once
            #include "Base.h"
            #include "Hidden.h"
            #include <stdexcept>
            #include "Bindings.generated.h"

            namespace bindings::test
            {
                LIBECLASS()
                class Derived final : public Base
                {
                    GENERATED_BODY()

                public:
                    virtual void Virtual() override
                    {
                        Mark();
                        Mark();
                    }

                    LIBEFUNCTION()
                    virtual int Calculate(int value, float scale, bool negate) const override
                    {
                        return value + static_cast<int>(scale) + (negate ? -100 : 100);
                    }

                    LIBEFUNCTION()
                    libe::SharedRef<Base> CreateHidden() const
                    {
                        return libe::MakeShared<bindings::hidden::Hidden>();
                    }

                    LIBEFUNCTION()
                    libe::SharedRef<Base> CreateSibling() const
                    {
                        return libe::MakeShared<Derived>();
                    }

                    LIBEFUNCTION()
                    void Forward() noexcept
                    {
                        Mark();
                    }
                };

                LIBECLASS()
                class Inherited : public Base
                {
                    GENERATED_BODY()

                public:
                    LIBEFUNCTION()
                    virtual libe::Vector3f ShiftVector(const libe::Vector3f& value, float scale, int count, bool enabled) const override
                    {
                        return Base::ShiftVector(value, scale, count, enabled) + libe::Vector3f(10);
                    }
                };

                LIBECLASS()
                class Throwing final : public Base
                {
                    GENERATED_BODY()

                public:
                    Throwing()
                    {
                        throw std::runtime_error("native constructor failure");
                    }
                };

                LIBECLASS()
                class Abstract : public Base
                {
                    GENERATED_BODY()

                public:
                    virtual void Method() = 0;
                };
            }
            """);
        Directory.CreateDirectory(Path.Combine(entryDirectory, "Scripts"));
        File.WriteAllText(Path.Combine(entryDirectory, "Scripts", "Probe.cs"), ManagedProbe);
        File.WriteAllText(Path.Combine(entryDirectory, "Scripts", "Derived.cs"), """
            namespace Bindings.Test;

            public sealed partial class Derived
            {
                public bool ReadActiveSelf()
                {
                    return ActiveSelf;
                }

                public static int FinalizerCalls;
                public int DisposeCalls { get; private set; }

                protected override void Dispose(bool disposing)
                {
                    if (disposing)
                    {
                        ++DisposeCalls;
                    }
                    else
                    {
                        Interlocked.Increment(ref FinalizerCalls);
                    }

                    base.Dispose(disposing);
                }
            }
            """);
        var platform = OperatingSystem.IsWindows() ? "Windows" : OperatingSystem.IsMacOS() ? "MacOS" : "Linux";
        var architecture = OperatingSystem.IsMacOS() ? "arm64" : "x64";
        fixture.WriteDefinitions();
        var project = await EvaluatedProject.LoadAsync(fixture.ManifestPath, "Test", platform, architecture);
        var configuration = project.Configurations.Single(value => value.Name == name);
        Assert.Contains("test.Values", ManagedProjectModel.Create(project, configuration)
            .Single(pair => pair.Module.Id == "test.Base").References);
        var modules = configuration.Modules.Values.ToArray();
        var generated = await NativeCompilation.GenerateReflectionAsync(project, name, modules, CancellationToken.None);
        var factoryPath = Path.Combine(fixture.Root, "Artifacts", "Generated", "Bindings", "Test", platform, architecture,
            name.ToString(), "Native", "test.Entry", "ObjectFactories.gen.cpp");
        var factoryTime = File.GetLastWriteTimeUtc(factoryPath);
        await NativeCompilation.GenerateReflectionAsync(project, name, modules, CancellationToken.None);
        Assert.Equal(factoryTime, File.GetLastWriteTimeUtc(factoryPath));
        var installation = await Installation.DiscoverAsync(platform, "default", CancellationToken.None);
        var outputDirectory = Path.Combine(fixture.Root, "Artifacts", "Tests", "ObjectBindings", name.ToString());
        var compilation = NativeCompilation.Create(project, configuration, modules, installation, outputDirectory, generated);
        // The shared library is a test host only; production modules remain static archives.
        await Parallel.ForEachAsync(compilation, new ParallelOptions
        {
            MaxDegreeOfParallelism = 4,
        }, async (action, token) =>
        {
            Directory.CreateDirectory(Path.GetDirectoryName(action.Output)!);
            var command = platform == "Windows" ? action.Command : action.Command with
            {
                // dyld can coalesce weak C++ template symbols across the two test libraries.
                Arguments = platform == "MacOS"
                    ? [.. action.Command.Arguments, "-fPIC", "-fvisibility=hidden", "-fvisibility-inlines-hidden"]
                    : [.. action.Command.Arguments, "-fPIC"],
            };
            await command.RunAsync(token);
        });
        var binary = Path.Combine(outputDirectory, platform switch
        {
            "Windows" => "Bindings.dll",
            "MacOS" => "libBindings.dylib",
            _ => "libBindings.so",
        });
        var link = installation.Link(fixture.Root, binary, compilation.Select(action => action.Output).ToArray(), [], [], [],
            TargetOutputKind.Executable, name);
        link = link with
        {
            Arguments = [.. link.Arguments, platform switch
            {
                "Windows" => "/DLL",
                "MacOS" => "-dynamiclib",
                _ => "-shared",
            }],
        };
        await link.RunAsync(CancellationToken.None);
        var actions = await ManagedBuilder.PlanAsync(project, configuration, modules, CancellationToken.None);
        await NativeActionScheduler.ExecuteAsync(actions.Select(action => new NativeBuildAction(action.Output, action.Inputs,
            async token =>
            {
                await ManagedBuilder.ExecuteAsync(action, token);
            })).ToArray(), 2, CancellationToken.None);

        var library = NativeLibrary.Load(binary);
        var context = new ScriptContext(ManagedPaths.OutputDirectory(project, name.ToString()));
        try
        {
            var api = Marshal.GetDelegateForFunctionPointer<GetApi>(NativeLibrary.GetExport(library, "ProbeApi"))();
            var stats = NativeLibrary.GetExport(library, "ProbeStats");
            var collectCallback = NativeLibrary.GetExport(library, "ProbeGcCallback");
            using var scriptStream = File.OpenRead(Path.Combine(ManagedPaths.OutputDirectory(project, name.ToString()), "test.Entry.dll"));
            var script = context.LoadFromStream(scriptStream);
            script.GetType("BindingsFixture.Probe", throwOnError: true)!.GetMethod("Run")!.Invoke(null, [api, stats, collectCallback]);
        }
        finally
        {
            context.Unload();
            NativeLibrary.Free(library);
        }
        File.WriteAllText(Path.Combine(entryDirectory, "Private", "Bindings.h"), "#pragma once\n");
        File.Delete(Path.Combine(entryDirectory, "Scripts", "Probe.cs"));
        File.Delete(Path.Combine(entryDirectory, "Scripts", "Derived.cs"));
        project = await EvaluatedProject.LoadAsync(fixture.ManifestPath, "Test", platform, architecture);
        configuration = project.Configurations.Single(value => value.Name == name);
        generated = await NativeCompilation.GenerateReflectionAsync(project, name, configuration.Modules.Values.ToArray(), CancellationToken.None);
        Assert.False(File.Exists(factoryPath));
        Assert.DoesNotContain(factoryPath, generated.GetValueOrDefault("test.Entry", []));
    }

    private const string ManagedProbe = """
        using System.Runtime.CompilerServices;
        using System.Runtime.InteropServices;
        using Bindings.Test;
        using libe;

        namespace BindingsFixture;

        public class ScriptBase : Base
        {
            public readonly Exception Failure = new ArgumentException("script override failure");
            public int VoidCalls;
            public string? LastText;

            public override string GetCaption()
            {
                return base.GetCaption() + " 한글\0끝";
            }

            public override bool AcceptText(string value)
            {
                GC.Collect();
                LastText = value;
                return base.AcceptText(value);
            }


            public override void Virtual()
            {
                ++VoidCalls;
            }

            public override float Adjust(float value)
            {
                return base.Adjust(value) + 0.5f;
            }

            public override bool Toggle(bool value)
            {
                return !base.Toggle(value);
            }

            public override Vector3f ShiftVector(Vector3f value, float scale, int count, bool enabled)
            {
                if (count == -789)
                {
                    Object.Destroy(this);
                    return value;
                }
                return base.ShiftVector(value, scale, count, enabled) + new Vector3f(1, 2, 3);
            }

            public override Example.Payload AdjustPayload(int mode, Example.Payload value, float scale, bool enabled)
            {
                if (mode == 3)
                {
                    throw Failure;
                }
                if (mode == 4 || mode == 5)
                {
                    return new Example.Payload(0, mode == 4 ? int.MinValue : -777);
                }
                var result = base.AdjustPayload(mode, value, scale, enabled);
                return new Example.Payload(result.Position + 1, result.Count + 7);
            }

            public override Transformf AdjustPose(Transformf value, Quaternionf rotation)
            {
                var result = base.AdjustPose(value, rotation);
                result.Position += new Vector3f(1, 2, 3);
                return result;
            }

            public override void ObserveVector(Vector3f value)
            {
                base.ObserveVector(value + new Vector3f(1, 0, 0));
            }

            public override int Evaluate(int value, float scale, bool negate)
            {
                if (value == -123)
                {
                    throw Failure;
                }
                if (value == -456)
                {
                    return FailWithValue(-7);
                }
                if (value == -789)
                {
                    Object.Destroy(this);
                    return 99;
                }
                if (value == -12)
                {
                    return InvokeCalculate(3) + base.Evaluate(2, scale, negate);
                }
                return base.Evaluate(value, scale, negate) + 17;
            }
        }

        public static unsafe class Probe
        {
            private sealed class ScriptInherited : Inherited
            {
                public override Game.SampleValue EchoSample(Game.SampleValue value)
                {
                    var result = base.EchoSample(value);
                    result.Part.Weight += 10;
                    return result;
                }

                public override Vector3f ShiftVector(Vector3f value, float scale, int count, bool enabled)
                {
                    return base.ShiftVector(value, scale, count, enabled) + new Vector3f(3, 2, 1);
                }
            }

            private sealed class ScriptDerived : ScriptBase
            {
                public override int Evaluate(int value, float scale, bool negate)
                {
                    return base.Evaluate(value, scale, negate) + 1;
                }
            }

            [MethodImpl(MethodImplOptions.NoInlining)]
            private static WeakReference RetainScript(Base owner)
            {
                var script = new ScriptDerived();
                owner.Stored = script;
                return new WeakReference(script);
            }

            [MethodImpl(MethodImplOptions.NoInlining)]
            private static WeakReference AbandonScript()
            {
                return new WeakReference(new ScriptBase());
            }
            private static void Require(bool value, string message)
            {
                if (!value)
                {
                    throw new InvalidOperationException(message);
                }
            }

            [MethodImpl(MethodImplOptions.NoInlining)]
            private static WeakReference Abandon()
            {
                return new WeakReference(new Derived());
            }

            private static WeakReference? s_callReceiver;

            [UnmanagedCallersOnly(CallConvs = [typeof(CallConvCdecl)])]
            private static int CollectDuringCall()
            {
                GC.Collect();
                return s_callReceiver is null || s_callReceiver.IsAlive ? 1 : 0;
            }

            [MethodImpl(MethodImplOptions.NoInlining)]
            private static int InvokeWithCollection()
            {
                var value = new Derived();
                s_callReceiver = new WeakReference(value);
                return value.CheckGcLifetime();
            }

            [MethodImpl(MethodImplOptions.NoInlining)]
            private static int InvokeArgumentWithCollection(Base owner)
            {
                var argument = new Derived();
                s_callReceiver = new WeakReference(argument);
                return owner.CheckArgumentGc(argument);
            }

            [MethodImpl(MethodImplOptions.NoInlining)]
            private static WeakReference AbandonResult(Derived owner)
            {
                return new WeakReference(owner.CreateSibling());
            }

            public static void Run(nint api, nint statsAddress, nint collectCallbackAddress)
            {
                var stats = (delegate* unmanaged[Cdecl]<int, int>)statsAddress;
                var rejected = false;
                try
                {
                    _ = new Derived();
                }
                catch (InvalidOperationException)
                {
                    rejected = true;
                }
                Require(rejected, "A constructor must reject an uninitialized runtime.");

                uint* badApi = stackalloc uint[2];
                badApi[0] = 8;
                badApi[1] = 99;
                try
                {
                    NativeObjectRuntime.Initialize((nint)badApi);
                    throw new InvalidOperationException("An incompatible ABI was accepted.");
                }
                catch (NotSupportedException)
                {
                }

                using var runtime = NativeObjectRuntime.Initialize(api);
                NativeObjectRuntime.RegisterType(typeof(Mismatched), "game::Manual");
                try
                {
                    _ = new Mismatched();
                    throw new InvalidOperationException("An incompatible native type was attached to a generated wrapper.");
                }
                catch (NativeException error)
                {
                    Require(error.Message.Contains("incompatible with its generated managed wrapper"),
                        "Wrapper construction must reject incompatible native receivers before exposing a callable object.");
                }
                GC.Collect();
                GC.WaitForPendingFinalizers();
                Volatile.Write(ref Derived.FinalizerCalls, 0);
                var first = new Derived();
                Base alias = first;
                Require(ReferenceEquals(first.EchoObjectAsync(first).GetAwaiter().GetResult(), first) &&
                    first.EchoObjectAsync(null).GetAwaiter().GetResult() is null,
                    "Immediate task results must preserve native object identity and nullability.");
                var asyncPayload = new Example.Payload(6, 7);
                Require(first.EchoPayloadAsync(asyncPayload).GetAwaiter().GetResult() == asyncPayload,
                    "Task results must reuse the manual value conversion.");
                using (var source = new CancellationTokenSource())
                {
                    var cancelled = first.WaitAsync(source.Token);
                    var succeeded = first.ReadAsync(false);
                    var failed = first.ReadAsync(true);
                    Task.Run(source.Cancel).GetAwaiter().GetResult();
                    Require(!cancelled.IsCompleted && !succeeded.IsCompleted && !failed.IsCompleted,
                        "Cancellation must remain cooperative while native work is pending.");
                    first.ReleaseAsyncGate();
                    Require(!succeeded.IsCompleted, "The native worker must defer publication to the owner thread.");
                    runtime.Collect();
                    Require(succeeded.GetAwaiter().GetResult() == 37 && failed.IsFaulted && cancelled.IsCanceled,
                        "The binding session must deliver all native terminal states.");
                    Require(failed.Exception!.InnerException is NativeException error &&
                        error.Message.Contains("asynchronous native failure"), "The asynchronous native fault must be preserved.");
                    try
                    {
                        cancelled.GetAwaiter().GetResult();
                        throw new InvalidOperationException("Cooperative cancellation was lost.");
                    }
                    catch (OperationCanceledException canceled)
                    {
                        Require(canceled.CancellationToken == source.Token, "The caller's cancellation token must survive.");
                    }
                    Require(first.WaitAsync(source.Token).IsCanceled, "A pre-canceled token must reach the eager native coroutine.");
                    Require(first.ReadAsync(true).Exception?.InnerException is NativeException,
                        "An already faulted native task must return a faulted managed task.");
                    first.WaitAsync().GetAwaiter().GetResult();
                }
                Require(first.AcceptText("한글\0끝"), "UTF-16 inputs preserve embedded nulls.");
                Require((short)Game.SampleKind.Next == -17 && first.AdvanceKind(Game.SampleKind.Negative) == Game.SampleKind.Alias &&
                    first.AdvanceKind((Game.SampleKind)91) == (Game.SampleKind)91,
                    "Generated enums preserve signed values, aliases and unnamed in-range values across calls.");
                var sample = new Game.SampleValue
                {
                    Part = new Game.InnerValue
                    {
                        Weight = 4,
                    },
                    Kind = Game.SampleKind.Negative,
                    Position = new Vector3f(1, 2, 3),
                    Manual = new Example.Payload(5, 6),
                    Enabled = true,
                };
                sample.SetSecret(17);
                var copied = first.EchoSample(sample);
                Require(copied.Part.Weight == 7 && copied.Kind == Game.SampleKind.Negative &&
                    copied.Position.Y == 9 && copied.Manual.Count == 8 && !copied.Enabled,
                    "Generated structs copy nested, mapped and bool fields without native-only storage.");
                first.Sample = copied;
                Require(first.Sample.Part.Weight == 7 && first.RoundTripSample(),
                    "Struct properties and fields round-trip through the containing Object archive.");
                Require(!first.AcceptText(string.Empty), "Empty strings cross the boundary.");

                Require(first.IsAlive && ReferenceEquals(first, alias), "The wrapper must represent one native instance.");
                Require(stats(0) == 1 && stats(1) == 0,
                    $"Expected one live native instance from the inheritance chain, got {stats(0)} created and {stats(1)} destroyed.");
            #if DEBUG
                foreach (var inResult in new[] { false, true })
                {
                    try
                    {
                        first.CallMarkWithExtraWord(inResult);
                        throw new InvalidOperationException("The binding accepted an unexpected buffer length.");
                    }
                    catch (ArgumentException error)
                    {
                        Require(error.Message.Contains("Expected 0 argument and 0 result words"), "Debug must validate both buffer lengths.");
                    }
                }
            #endif
                var visibility = new[] { "private", "protected", "public" };
                foreach (var getter in visibility)
                {
                    foreach (var setter in visibility)
                    {
                        var property = typeof(Base).GetProperty("Pair" + getter + setter,
                            System.Reflection.BindingFlags.Public | System.Reflection.BindingFlags.NonPublic |
                            System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.DeclaredOnly)
                            ?? throw new InvalidOperationException("Accessor property was not generated.");
                        static string Access(System.Reflection.MethodInfo method) => method.IsPublic ? "public" :
                            method.IsFamily ? "protected" : method.IsPrivate ? "private" : "unexpected";
                        Require(Access(property.GetGetMethod(true)!) == getter && Access(property.GetSetMethod(true)!) == setter,
                            "Each accessor must retain its native accessibility.");
                        property.SetValue(first, 29);
                        Require((int)property.GetValue(first)! == 29, "Private/protected native accessor thunks must invoke real functions.");
                    }
                }
                foreach (var access in visibility)
                {
                    var flags = System.Reflection.BindingFlags.Public | System.Reflection.BindingFlags.NonPublic |
                        System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.DeclaredOnly;
                    var read = typeof(Base).GetProperty("Read" + access, flags)!;
                    var write = typeof(Base).GetProperty("Write" + access, flags)!;
                    Require(read.CanRead && !read.CanWrite && !write.CanRead && write.CanWrite,
                        "Single-accessor declarations must stay read-only/write-only properties.");
                    write.SetValue(first, 37);
                    Require((int)read.GetValue(first)! == 37, "Single accessors must retain native invocation.");
                }
                first.ActiveSelf = true;
                Require(first.Name == string.Empty, "Default native names must become empty managed strings.");
                Require(first.ReadManagedIdentity() == string.Empty, "Native instances must not acquire a CLR subtype identity.");
                first.Name = "한글\0끝";
                Require(first.Name == "한글\0끝", "Named string properties must preserve UTF-16 and embedded nulls.");
                Require(typeof(Base).GetMethod("SetScriptName") is null && typeof(Base).GetMethod("GetScriptName") is null,
                    "Binding adapter names must not leak as public methods.");
                Require(first.ReadActiveSelf(), "A derived managed class must be able to use a protected getter.");
                var positionProperty = typeof(Base).GetProperty("Position")!;
                Require(positionProperty.GetSetMethod(true)!.IsFamily, "Mapped setter accessibility must be preserved.");
                positionProperty.SetValue(first, new Vector3f(2, 3, 4));
                Require(first.Position == new Vector3f(2, 3, 4), "Mapped getter/setter types must combine through the same value converters.");
                Require(typeof(Base).GetMethod("GetPosition") is null && typeof(Base).GetMethod("SetPosition") is null,
                    "Property accessors must not also become public method bindings.");
                Require(first.EchoInt(int.MinValue) == int.MinValue && first.EchoInt(int.MaxValue) == int.MaxValue &&
                    first.EchoInt(-1) == -1 && first.EchoInt(0) == 0, "Signed integer bits must round-trip exactly.");
                uint[] floatBits =
                [
                    0u, 0x80000000u, 0x3f800000u, 0xbf800000u, 1u, 0x007fffffu,
                    0x7f7fffffu, 0x7f800000u, 0xff800000u, 0x7fc12345u, 0xffc54321u,
                ];
                foreach (var bits in floatBits)
                {
                    var value = BitConverter.UInt32BitsToSingle(bits);
                    Require(BitConverter.SingleToUInt32Bits(first.EchoFloat(value)) == bits,
                        "Floating-point slots must preserve signed zero, subnormals, infinities and NaN payloads.");
                }
                try
                {
                    BindingValue.ValidateLayout<Example.PayloadWire>(12);
                    throw new InvalidOperationException("An incompatible managed boundary size was accepted.");
                }
                catch (TypeLoadException)
                {
                }
                Require(first.EchoPayload(new Example.Payload(3, 7)) == new Example.Payload(4, 10),
                    "User Rules mappings must infer provider references and invoke all converters, independent of native size/alignment.");
                foreach (var count in new[] { int.MinValue, -777, 96, 55 })
                {
                    try
                    {
                        _ = first.EchoPayload(new Example.Payload(3, count));
                        throw new InvalidOperationException("A converter exception was lost.");
                    }
                    catch (ArgumentException error)
                    {
                        Require(error.Message.Contains("managed"), "Managed conversion failures must remain managed exceptions.");
                    }
                    catch (NativeException error)
                    {
                        Require(error.Message.Contains("native"), "Native conversion failures must cross through owned error tokens.");
                    }
                }
                var vector = new Vector3f(2, -3, 4);
                Require(first.EchoVector(vector) == vector && first.Offset(vector, 2, -1, true) == new Vector3f(3, -7, 7) &&
                    first.Offset(vector, 9, 7, false) == vector, "Mapped values and read-only references must mix with scalar arguments and results.");
                foreach (var bits in floatBits)
                {
                    var input = new Vector3f(BitConverter.UInt32BitsToSingle(bits), 5, -2);
                    var echoed = first.EchoVector(input);
                    Require(BitConverter.SingleToUInt32Bits(echoed.X) == bits && echoed.Y == 5 && echoed.Z == -2,
                        "Vector converters must preserve component bits independently of native layout.");
                }
                Require(first.EchoVector2f(new Vector2f(1, 2)) == new Vector2f(1, 2), "Vector2f conversion failed.");
                Require(first.EchoVector4f(new Vector4f(1, 2, 3, 4)) == new Vector4f(1, 2, 3, 4), "Vector4f conversion failed.");
                var color = new Colorf(-0.25f, 2, 0.5f, 0.375f);
                Require(first.EchoColor(color) == color && first.EchoColor(default) == Colorf.Transparent(),
                    "Colorf mapping must preserve RGBA, HDR and default transparent values.");
                var encoded = new Colorf(0.02f, 0.5f, 1, 0.375f);
                var linear = first.DecodeColor(encoded);
                Require(linear.ToVector().NearlyEquals(Colorf.FromSrgb(encoded).ToVector()) &&
                    MathF.Abs(linear.G - 0.21404114f) < 1e-6f && linear.A == encoded.A &&
                    linear.ToSrgb().ToVector().NearlyEquals(encoded.ToVector()),
                    "Native and managed sRGB conversion must agree and preserve alpha.");
                Require(Colorf.Lerp(Colorf.Black(), Colorf.White(), 2).R == 2 &&
                    (color * 2).WithAlpha(1).ToVector() == new Vector4f(-0.5f, 4, 1, 1),
                    "Color arithmetic must preserve unclamped channel semantics.");
                var rotation = new Quaternionf(1, 2, 3, 4);
                Require(first.EchoQuaternionf(rotation) == rotation, "Quaternion conversion must preserve XYZW order.");
                var matrix2 = new Matrix2x2f(new Vector2f(1, 2), new Vector2f(3, 4));
                var matrix32 = new Matrix3x2f(new Vector2f(1, 2), new Vector2f(3, 4), new Vector2f(5, 6));
                var matrix3 = new Matrix3x3f(new Vector3f(1, 2, 3), new Vector3f(4, 5, 6), new Vector3f(7, 8, 9));
                var matrix4 = new Matrix4x4f(new Vector4f(1, 2, 3, 4), new Vector4f(5, 6, 7, 8),
                    new Vector4f(9, 10, 11, 12), new Vector4f(13, 14, 15, 16));
                Require(first.EchoMatrix2x2f(matrix2) == matrix2 && first.EchoMatrix3x2f(matrix32) == matrix32 &&
                    first.EchoMatrix3x3f(matrix3) == matrix3 && first.EchoMatrix4x4f(matrix4) == matrix4,
                    "Matrix conversion must preserve row-major components without copying native SIMD padding.");
                var transform = new Transformf(vector, rotation, new Vector3f(5, 6, 7));
                Require(first.EchoTransformf(transform) == transform && first.EchoTransformf(default) == default(Transformf),
                    "Transform conversion must preserve all fields, including zero/default values.");
                try
                {
                    _ = first.FailVector(vector);
                    throw new InvalidOperationException("A mapped native method failure was lost.");
                }
                catch (NativeException error)
                {
                    Require(error.Message == "mapped method failure", "Mapped call exceptions must use owned error tokens.");
                }
                var resolutions = stats(4);
                Require(first.Not(false) && !alias.Not(true) && first.Not(false), "Cached calls must still execute.");
                Require(stats(4) == resolutions + 1, "One function must resolve only once across receivers in a session.");
                Require(first.Not(false) && !first.Not(true), "Boolean values must map to explicit 0/1 slots.");
                first.SetValue(-12, 3.75f, true);
                Require(first.GetValue() == -9, "Mixed arguments and void calls must update the native receiver.");
                first.SetValue(12, 9.5f, false);
                Require(first.GetValue() == 0, "False arguments must reach the native function.");
                Require(alias.Evaluate(-7, 2.5f, true) == -105 && alias.Evaluate(7, -2.5f, false) == 105,
                    "Scalar arguments and results must preserve native virtual dispatch.");
                Require(first.Overloaded(1.25f) == 1.25f, "An unmarked overload must not change the selected native signature.");
                Require(first.Sum(1, 2, 3, 4, 5, 6) == 21, "Generated locals and keywords must not collide with parameter names.");
                Require(first.Ignored(int.MinValue, true) == 73 && first.Ignored(0, false) == -73,
                    "Unnamed native parameters must have usable managed names.");
                try
                {
                    _ = first.FailWithValue(-7);
                    throw new InvalidOperationException("A scalar native method failure was lost.");
                }
                catch (NativeException error)
                {
                    Require(error.Message == "scalar method failure", "Scalar method exceptions must use owned error tokens.");
                }
                try
                {
                    first.CallStaleSignature();
                    throw new InvalidOperationException("An obsolete signature invoked the native function with missing arguments.");
                }
                catch (NativeException error)
                {
                    Require(error.Message.Contains("No generated native function binding"), "Stale signatures must fail before reading their argument buffer.");
                    Require((string?)error.Data["NativeFunction"] == "bindings::test::Base::EchoNativeInt() const->int",
                        "Resolution errors must retain a readable signature alongside the mangled identifier.");
                }
                first.Mark();
                alias.Virtual();
                first.Forward();
                Require(stats(3) == 4, "Generated inherited, virtual and private-header methods must reach the native instance.");
                try
                {
                    first.Fail();
                    throw new InvalidOperationException("A native method failure was lost.");
                }
                catch (NativeException error)
                {
                    Require(error.Message == "native method failure", "Native method exceptions must use owned error tokens.");
                }
                first.Dispose();
                try
                {
                    _ = first.EchoInt(7);
                    throw new InvalidOperationException("A disposed wrapper invoked native code.");
                }
                catch (ObjectDisposedException)
                {
                }
                Require(!first.IsAlive && stats(1) == 1, "Owner-thread Dispose must release the native strong reference.");
                Require(!Object.Destroy(first), "Destroy of a released wrapper must be harmless.");

                var second = new Derived();
                Require(Object.Destroy(second) && !Object.Destroy(second), "Forced Destroy must happen once.");
                Require(!second.IsAlive && stats(1) == 2, "Forced Destroy must invalidate the wrapper immediately.");
                Require(second.DisposeCalls == 1, "Successful Destroy must invoke managed cleanup once.");
                try
                {
                    _ = second.EchoFloat(2.5f);
                    throw new InvalidOperationException("A destroyed object was invoked.");
                }
                catch (ObjectDisposedException)
                {
                }

                var foreign = new Derived();
                var releaseThread = new Thread(() => foreign.Dispose());
                releaseThread.Start();
                releaseThread.Join();
                Require(stats(1) == 2, "A foreign release must not run the native destructor.");
                foreign.Dispose();
                Require(stats(1) == 2, "Repeated Dispose must not release the same native lease twice.");
                runtime.Collect();
                Require(stats(1) == 3, "Collection must drain releases on the owner thread.");

                var weak = Abandon();
                GC.Collect();
                GC.WaitForPendingFinalizers();
                GC.Collect();
                Require(!weak.IsAlive, "The runtime must not root abandoned wrappers.");
                Require(Volatile.Read(ref Derived.FinalizerCalls) == 1,
                    "Object finalization must call Dispose(false), while explicit Dispose suppresses that path.");
                Require(stats(1) == 3, "A finalizer must queue rather than perform native destruction.");
                runtime.Collect();
                Require(stats(1) == 4, "A queued GC release must be drained.");

                try
                {
                    _ = new Throwing();
                    throw new InvalidOperationException("The throwing native constructor unexpectedly returned.");
                }
                catch (NativeException error)
                {
                    Require(error.Message == "native constructor failure", "Native constructor exceptions must cross as owned failures.");
                }
                Require(stats(0) == 5 && stats(1) == 5, "A failed constructor must unwind the native base.");
                try
                {
                    _ = new Abstract();
                    throw new InvalidOperationException("An abstract native class was constructed.");
                }
                catch (NativeException error)
                {
                    Require(error.Message.Contains("parameterless constructor"), "Unsupported constructors must produce a clear failure.");
                }

                var held = new Derived();
                var type = typeof(Derived);
                var address = TypeBinding.ToBoundary(type);
                Require(address != 0 && address == TypeBinding.ToBoundary(type), "Type addresses must resolve consistently within a session.");
                Require(TypeBinding.ToBoundary(typeof(Example.Manual)) != 0, "Public manual mappings must register type identities.");
                var foreignRejected = false;
                var accessThread = new Thread(() =>
                {
                    try
                    {
                        _ = held.Not(true);
                    }
                    catch (InvalidOperationException)
                    {
                        foreignRejected = true;
                    }
                });
                accessThread.Start();
                accessThread.Join();
                Require(foreignRejected, "Wrong-thread access must be rejected before native access.");
                var abandoned = held.WaitAsync();
                Require(!abandoned.IsCompleted, "The shutdown test requires a pending task.");
                runtime.Dispose();
                Require(abandoned.IsCanceled, "Closing a session must settle pending managed tasks.");
                var logRejected = false;
                try
                {
                    libe.Log.Info("Outside session");
                }
                catch (InvalidOperationException)
                {
                    logRejected = true;
                }
                Require(logRejected, "Shutdown must detach the native log writer before the host unloads.");
                Require(!held.IsAlive && stats(1) == 6, "Shutdown must release outstanding wrapper references.");
                try
                {
                    TypeBinding.ToBoundary(type);
                    throw new InvalidOperationException("Type conversion without a session was accepted.");
                }
                catch (InvalidOperationException error) when (error.Message.Contains("not initialized"))
                {
                }
                using (var restarted = NativeObjectRuntime.Initialize(api))
                {
                    libe.Log.Info("Restarted session");
                    using var next = new Derived();
                    Require(TypeBinding.ToBoundary(type) != 0, "The same System.Type must reconnect in a new session.");
                    var restartedResolutions = stats(4);
                    Require(next.Not(false) && !next.Not(true), "A restarted session must invoke cached descriptors.");
                    Require(stats(4) == restartedResolutions + 1, "A new session must resolve the descriptor again, exactly once.");
                    Require(next.IsAlive && !held.IsAlive, "An old wrapper must not revive in a new session.");
                    try
                    {
                        _ = held.Not(true);
                        throw new InvalidOperationException("An old wrapper called into a restarted session.");
                    }
                    catch (ObjectDisposedException)
                    {
                    }
                }
                held.Dispose();
                Require(stats(0) == 7 && stats(1) == 7 && stats(2) == 0, "All native instances must be destroyed once on the owner thread.");
                using (var restarted = NativeObjectRuntime.Initialize(api))
                {
                    using var dying = new Derived();
                    Require(dying.SelfDestroy(vector) == vector, "A self-destroying method must still deliver its converted return value.");
                    Require(!dying.IsAlive && stats(0) == 8 && stats(1) == 8 && stats(3) == 5,
                        "Self-destruction must invalidate immediately and defer physical deletion until the call returns.");
                }

                // Test-only reverse callback forces GC inside an actual native method.
                using (var restarted = NativeObjectRuntime.Initialize(api))
                {
                    var createdBeforeCall = stats(0);
                    var destroyedBeforeCall = stats(1);
                    var setCallback = (delegate* unmanaged[Cdecl]<nint, void>)collectCallbackAddress;
                    setCallback((nint)(delegate* unmanaged[Cdecl]<int>)&CollectDuringCall);
                    try
                    {
                        Require(InvokeWithCollection() == 1, "The wrapper must remain reachable through a native call that forces GC.");
                        GC.Collect();
                        GC.WaitForPendingFinalizers();
                        GC.Collect();
                        restarted.Collect();
                        Require(stats(0) == createdBeforeCall + 1 && stats(1) == destroyedBeforeCall + 1 && stats(2) == 0,
                            "After the call, GC must release the wrapper once through the native owner thread.");
                    }
                    finally
                    {
                        setCallback(0);
                        s_callReceiver = null;
                    }
                }

                using (var objects = NativeObjectRuntime.Initialize(api))
                {
                    using var owner = new Derived();
                    using var argument = new Derived();
                    Require(owner.EchoObject(null) is null, "A null SharedPtr must round-trip as null.");
                    Require(ReferenceEquals(owner.EchoObject(argument), argument), "Object return must reuse the existing wrapper.");
                    Require(ReferenceEquals(owner.EchoReference(argument), argument), "SharedRef must preserve non-null wrapper identity.");
                    Require(ReferenceEquals(owner.SelfReference(), owner), "Returning this must reuse the receiver wrapper.");
                    Require(ReferenceEquals(owner.EchoRoot(argument), argument), "Root-typed results must preserve their derived CLR type.");
                    owner.Stored = argument;
                    Require(ReferenceEquals(owner.Stored, argument), "Object accessor properties must share the function conversion path.");
                    argument.Dispose();
                    var createdBeforeRewrap = stats(0);
                    using var replacement = owner.Stored!;
                    Require(replacement is Derived && !ReferenceEquals(replacement, argument) && replacement.IsAlive && stats(0) == createdBeforeRewrap,
                        "A disposed wrapper must be replaced without constructing another native object.");
                    var context = global::System.Runtime.Loader.AssemblyLoadContext.GetLoadContext(typeof(Object).Assembly)!;
                    Require(!context.Assemblies.Any(assembly => assembly.GetName().Name == "test.Hidden"),
                        "The unrelated managed wrapper module must remain unloaded until a native result needs it.");
                    using var hidden = owner.CreateHidden();
                    Require(hidden.GetType().FullName == "Bindings.Hidden.Hidden",
                        "A native result must load its actual wrapper module without a managed reference edge.");
                    using var sibling = owner.CreateSibling();
                    Require(sibling is Derived && !ReferenceEquals(sibling, owner), "A new native result must use its actual derived wrapper type.");
                    using var doomedArgument = new Derived();
                    Require(owner.DestroyArgument(doomedArgument) && !doomedArgument.IsAlive,
                        "Object arguments must remain physically borrowed through explicit native destruction.");
                    var setCallback = (delegate* unmanaged[Cdecl]<nint, void>)collectCallbackAddress;
                    setCallback((nint)(delegate* unmanaged[Cdecl]<int>)&CollectDuringCall);
                    try
                    {
                        Require(InvokeArgumentWithCollection(owner) == 1,
                            "A temporary object argument must remain reachable while native code forces GC.");
                    }
                    finally
                    {
                        setCallback(0);
                        s_callReceiver = null;
                    }
                    using var manual = owner.MakeManual();
                    Require(manual.IsAlive && ReferenceEquals(owner.EchoRoot(manual), manual),
                        "Public manual Object mappings must use their registered wrapper factory.");
                    var abandonedResult = AbandonResult(owner);
                    GC.Collect();
                    GC.WaitForPendingFinalizers();
                    GC.Collect();
                    objects.Collect();
                    Require(!abandonedResult.IsAlive, "The identity registry must not root returned wrappers.");
                    owner.Stored = null;
                    Require(owner.Stored is null, "Nullable object properties must support clearing ownership.");
                    try
                    {
                        owner.EchoReference(null!);
                        throw new InvalidOperationException("A null SharedRef argument was accepted.");
                    }
                    catch (ArgumentNullException)
                    {
                    }
                    try
                    {
                        owner.EchoObject(argument);
                        throw new InvalidOperationException("A disposed object argument was accepted.");
                    }
                    catch (ObjectDisposedException)
                    {
                    }
                    try
                    {
                        owner.DestroyAndReturn(sibling);
                        throw new InvalidOperationException("An invalid object result became null.");
                    }
                    catch (NativeException)
                    {
                    }
                    Require(!sibling.IsAlive, "Destroy must invalidate every wrapper alias.");
                    try
                    {
                        owner.EchoObject(sibling);
                        throw new InvalidOperationException("A destroyed object argument was accepted.");
                    }
                    catch (NativeException)
                    {
                    }
                    try
                    {
                        owner.EchoObject(held);
                        throw new InvalidOperationException("An old-session object argument was accepted.");
                    }
                    catch (InvalidOperationException)
                    {
                    }
                }
                using (var objects = NativeObjectRuntime.Initialize(api))
                {
                    using var owner = new Base();
                    var script = new ScriptBase();
                    var expectedIdentity = typeof(ScriptBase).FullName + ", " + typeof(ScriptBase).Assembly.GetName().Name;
                    Require(script.ReadManagedIdentity() == expectedIdentity,
                        "Object must automatically record the actual CLR type during binding attachment.");
                    using (var sameType = new ScriptBase())
                    {
                        Require(script.SharesManagedIdentity(sameType),
                            "Instances of one CLR class must share metadata while preserving their native GetType.");
                    }
                    Require(script.InvokeCaption() == "native caption 한글\0끝",
                        "Owned string results must survive native/managed virtual and base-call round trips.");
                    Require(script.InvokeText("한글\0끝") && script.LastText == "한글\0끝",
                        "Native virtual callbacks receive an owning string and support reentrant base calls.");

                    Require(script.InvokeShiftVector(new Vector3f(2, 3, 4), 2, -1, true) == new Vector3f(4, 7, 10),
                        "Mapped const-reference inputs, mixed scalar offsets, results and qualified base calls must round trip through virtual callbacks.");
                    using var inherited = new ScriptInherited();
                    Require(inherited.InvokeSample(sample).Part.Weight == 17,
                        "Generated struct values must cross native virtual, managed override and qualified base calls.");
                    Require(inherited.InvokeShiftVector(new Vector3f(2, 3, 4), 2, -1, true) == new Vector3f(16, 17, 18),
                        "Cross-module inherited mapped virtuals must include their converters and retain native base dispatch.");
                    var pose = new Transformf(new Vector3f(2, 3, 4), Quaternionf.Identity(), new Vector3f(5, 6, 7));
                    var callbackRotation = new Quaternionf(1, 2, 3, 4);
                    Require(script.InvokePose(pose, callbackRotation) == new Transformf(new Vector3f(3, 5, 7), callbackRotation, pose.Scale),
                        "Multiple by-value mappings and larger results must preserve all transform and quaternion components.");
                    script.InvokeObserve(new Vector3f(41, 2, 3));
                    Require(script.GetValue() == 42, "Mapped value callbacks with void results must support qualified native base calls.");
                    Require(script.ProbePayload(0) == 10,
                        "Public custom converters must work in both callback directions with a native layout different from its wire.");
                    foreach (var mode in new[] { 1, 2, 3, 4, 5 })
                    {
                        try
                        {
                            script.ProbePayload(mode);
                            throw new InvalidOperationException("A mapped virtual conversion failure was swallowed.");
                        }
                        catch (NativeException error) when (mode == 1 && error.Message.Contains("native output conversion failed") ||
                            mode == 5 && error.Message.Contains("native input conversion failed"))
                        {
                        }
                        catch (ArgumentException error) when (mode == 2 && error.Message.Contains("managed output conversion failed") ||
                            mode == 3 && ReferenceEquals(error, script.Failure) ||
                            mode == 4 && error.Message.Contains("managed input conversion failed"))
                        {
                        }
                    }
                    using var destroyedMapped = new ScriptBase();
                    Require(destroyedMapped.InvokeShiftVector(new Vector3f(2, 3, 4), 1, -789, true) == new Vector3f(2, 3, 4) && !destroyedMapped.IsAlive,
                        "The native call borrow must cover mapped result conversion after receiver destruction.");
                    script.InvokeVirtual();
                    Require(script.VoidCalls == 1 && script.InvokeAdjust(1.25f) == 3.0f && script.InvokeToggle(true) && !script.InvokeToggle(false),
                        "Void callbacks and float/bool arguments/results must use the same generated virtual bridge.");
                    Require(script.InvokeCalculate(3) == 23, "C++ virtual dispatch must invoke the C# override, including its base call.");
                    Require(script.InvokeCalculate(-12) == 27, "Reentrant native/managed calls must retain independent call scopes.");
                    Require(script.CatchNativeFailure(), "Native exceptions must regain their original C++ type after a managed round trip.");
                    owner.Stored = script;
                    Require(ReferenceEquals(owner.Stored, script), "Native retention must preserve the C# derived wrapper.");
                    try
                    {
                        script.InvokeCalculate(-123);
                        throw new InvalidOperationException("Managed override exception was swallowed.");
                    }
                    catch (ArgumentException error) when (ReferenceEquals(error, script.Failure))
                    {
                    }
                    try
                    {
                        script.InvokeCalculate(-456);
                        throw new InvalidOperationException("Native failure through a managed override was swallowed.");
                    }
                    catch (NativeException error) when (error.Message.Contains("scalar method failure"))
                    {
                    }
                    script.Dispose();
                    Require(!script.IsAlive, "Disposing a C# derived object must force native destruction despite external ownership.");
                    owner.Stored = null;
                    var retainedScript = RetainScript(owner);
                    GC.Collect();
                    GC.WaitForPendingFinalizers();
                    GC.Collect();
                    Require(retainedScript.IsAlive && owner.InvokeStoredCalculate(3) == 24,
                        "Native ownership must root a multi-level C# subclass through GC and retain both overrides.");
                    owner.Stored = null;
                    GC.Collect();
                    GC.WaitForPendingFinalizers();
                    GC.Collect();
                    objects.Collect();
                    Require(!retainedScript.IsAlive, "Releasing the last external native owner must allow managed collection without a reference cycle.");
                    var abandonedScript = AbandonScript();
                    GC.Collect();
                    GC.WaitForPendingFinalizers();
                    GC.Collect();
                    objects.Collect();
                    Require(!abandonedScript.IsAlive, "A detached C# subclass must remain finalizable.");
                    using var selfDestroying = new ScriptBase();
                    Require(selfDestroying.InvokeCalculate(-789) == 99 && !selfDestroying.IsAlive,
                        "Destroy inside an override must invalidate immediately while its native caller remains borrowed.");
                }
                Require(stats(0) == stats(1) && stats(2) == 0,
                    "All object argument/result leases must be released on the owner thread.");
            }
        }
        """;
}
