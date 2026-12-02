#include "Actor.h"
#include "MemoryArchive.h"
#include "BinarySerializer.h"
#include "YamlSerializer.h"

#include <iostream>
#include <limits>
#include <numbers>
#include <random>
#include <stdexcept>
#include <type_traits>

namespace
{
    class ArchivedActor final : public libe::Actor
    {
    public:
        int32_t Health = 100;

        ArchivedActor() = default;

        explicit ArchivedActor(bool& destroyed) : m_destroyed(&destroyed)
        {
        }

        virtual ~ArchivedActor() noexcept override
        {
            if (m_destroyed != nullptr)
            {
                *m_destroyed = true;
            }
        }

        static const libe::ArchiveSchema& StaticArchiveSchema()
        {
            static const auto schema = []
            {
                libe::ArchiveSchemaBuilder builder("ArchivedActor");
                builder.Include(Actor::StaticArchiveSchema());
                builder.Field<int32_t>("Health");
                return builder.Build();
            }();
            return schema;
        }

        virtual void Serialize(libe::Archive& archive) override
        {
            if (m_destroyed != nullptr && archive.IsSaving())
            {
                auto* destroyed = m_destroyed;
                Destroy();
                if (*destroyed)
                {
                    throw std::runtime_error("Serialization lost its active object borrow.");
                }
            }
            archive.Schema(StaticArchiveSchema(), [&]
            {
                Actor::Serialize(archive);
                archive.Field(Actor::StaticArchiveSchema().GetFields().size(), Health);
            });
        }

    private:
        bool* m_destroyed = nullptr;
    };

    void Require(bool condition, const char* message)
    {
        if (!condition)
        {
            throw std::runtime_error(message);
        }
    }

    template<class Action>
    void RequireDomainError(Action action)
    {
        try
        {
            action();
        }
        catch (const std::domain_error&)
        {
            return;
        }

        throw std::runtime_error("Expected invalid math input to be rejected.");
    }

    template<std::floating_point T>
    void CheckMath()
    {
        using V = libe::Vector3<T>;
        using Q = libe::Quaternion<T>;
        using Tr = libe::Transform<T>;
        const V x(1, 0, 0);
        const V y(0, 1, 0);
        const V z(0, 0, 1);
        Require(V::Cross(x, y) == z, "Cross product orientation.");
        Require(V::Dot(x, y) == T(0), "Dot product.");
        Require((x + y - x) == y, "Vector arithmetic.");
        Require(V(3, 0, 4).Normalized().NearlyEquals(V(T(0.6), 0, T(0.8))), "Normalization.");
        Require(libe::Vector2<T>(3, 4).Length() == T(5), "Vector2 norm.");
        Require(libe::Vector4<T>(T(2)).Length() == T(4), "Vector4 scalar constructor.");
        Require(V(std::numeric_limits<T>::min(), 0, 0).Normalized().NearlyEquals(x), "Tiny vector.");
        Require(V(std::numeric_limits<T>::denorm_min(), 0, 0).Normalized().NearlyEquals(x), "Subnormal normalization.");
        const T large = std::numeric_limits<T>::max() / T(4);
        Require(V(large, large, 0).Normalized().NearlyEquals(V(T(1) / std::sqrt(T(2)), T(1) / std::sqrt(T(2)), 0)),
            "Large normalization fallback.");
        V compound(1, 2, 3);
        compound += compound;
        compound -= V(1, 2, 3);
        compound *= T(2);
        compound /= T(2);
        Require(compound == V(1, 2, 3), "Compound operations and self aliasing.");
        Require(!V(std::numeric_limits<T>::quiet_NaN(), 0, 0).NearlyEquals(x), "NaN comparison.");

        const T quarterTurn = std::numbers::pi_v<T> / T(2);
        const Q aroundZ = Q::FromAxisAngle(z * T(5), quarterTurn);
        const Q aroundX = Q::FromAxisAngle(x, quarterTurn);
        Require(aroundZ.RotateVector(x).NearlyEquals(y), "Axis angle rotation.");
        Require((aroundZ * aroundX).RotateVector(y).NearlyEquals(z), "Quaternion product order.");
        Require((aroundX * aroundZ).RotateVector(y).NearlyEquals(-x), "Noncommuting rotations.");
        const Q scaled(aroundZ.Imaginary * T(3), aroundZ.W * T(3));
        Require(scaled.RotateVector(x).NearlyEquals(y), "Nonunit quaternion rotation.");
        const Q identity = scaled * scaled.Inverse();
        Require(identity.Imaginary.NearlyEquals(V()) && std::abs(identity.W - T(1)) < T(1e-5),
            "Quaternion inverse.");

        Tr transform;
        Require(transform.TransformPoint(x).NearlyEquals(x), "Identity transform.");
        transform.Position = V(10, 20, 30);
        transform.Rotation = aroundZ;
        transform.Scale = V(2, 3, -4);
        Require(transform.TransformPoint(x).NearlyEquals(V(10, 22, 30)), "Scale rotate translate order.");
        Require(transform.TransformVector(x).NearlyEquals(V(0, 2, 0)), "Vectors omit translation.");
        const V point(2, -3, 4);
        Require(transform.InverseTransformPoint(transform.TransformPoint(point)).NearlyEquals(point),
            "Inverse point with rotated nonuniform negative scale.");
        Require(transform.InverseTransformVector(transform.TransformVector(point)).NearlyEquals(point),
            "Inverse vector.");

        using M = libe::Matrix4x4<T>;
        const auto matrix = transform.GetMatrix();
        Require(matrix.TransformPoint(point).NearlyEquals(transform.TransformPoint(point)), "TRS matrix agreement.");
        Require(matrix.TransformDirection(point).NearlyEquals(transform.TransformVector(point)), "Matrix direction.");
        Require(matrix.Inverse().TransformPoint(matrix.TransformPoint(point)).NearlyEquals(point), "Matrix inverse.");
        Require((matrix * matrix.Inverse()).NearlyEquals(M::Identity()), "Matrix inverse product.");
        Require(std::abs(matrix.Determinant() - T(-24)) < T(1e-4), "Affine determinant.");
        Require(matrix.Transposed().Transposed().NearlyEquals(matrix), "Transpose.");
        const auto other = M::AffineTransformation(V(-2, 4, 1), V(2, 3, 4), aroundX);
        Require((matrix * other).TransformPoint(point).NearlyEquals(other.TransformPoint(matrix.TransformPoint(point)), T(1e-4)),
            "Row-vector composition with shear.");
        const libe::Matrix<T, 2, 3> rectangular(1, 2, 3, 4, 5, 6);
        const libe::Matrix<T, 3, 2> right(7, 8, 9, 10, 11, 12);
        Require((rectangular * right).NearlyEquals(libe::Matrix2x2<T>(58, 64, 139, 154)), "Rectangular multiply.");
        const libe::Matrix2x2<T> pivoted(0, 2, 1, 3);
        Require((pivoted * pivoted.Inverse()).NearlyEquals(libe::Matrix2x2<T>::Identity()), "Pivoted inverse.");
        Require(pivoted.Determinant() == T(-2), "Pivoted determinant sign.");
        Require(libe::Matrix2x2<T>().Determinant() == T(0), "Singular determinant.");
        RequireDomainError([]
        {
            (void)M().Inverse();
        });
        RequireDomainError([]
        {
            auto invalid = M::Identity();
            invalid[0][0] = std::numeric_limits<T>::infinity();
            (void)invalid.Inverse();
        });
        RequireDomainError([]
        {
            (void)V().Normalized();
        });
        RequireDomainError([&]
        {
            (void)(x / T(0));
        });
        RequireDomainError([]
        {
            (void)Q(0, 0, 0, 0).Inverse();
        });
        RequireDomainError([&]
        {
            (void)Q::FromAxisAngle(V(), quarterTurn);
        });
        RequireDomainError([&]
        {
            (void)Q::FromAxisAngle(x, std::numeric_limits<T>::infinity());
        });
        RequireDomainError([]
        {
            (void)V(std::numeric_limits<T>::max()).Normalized();
        });
        RequireDomainError([]
        {
            (void)V(std::numeric_limits<T>::infinity(), 0, 0).Normalized();
        });
        RequireDomainError([]
        {
            (void)V(std::numeric_limits<T>::quiet_NaN(), 0, 0).Normalized();
        });
        transform.Scale[0] = T(0);
        RequireDomainError([&]
        {
            (void)transform.InverseTransformPoint(x);
        });
    }
    template<std::size_t N>
    void CheckMatrixAndVectorPaths()
    {
        using V = libe::Vector<float, N>;
        using M = libe::Matrix<float, N, N>;
        std::mt19937 random(1729);
        std::uniform_real_distribution<float> distribution(-3, 3);
        for (int iteration = 0; iteration < 512; ++iteration)
        {
            V a;
            V b;
            M left;
            M right;
            for (std::size_t row = 0; row < N; ++row)
            {
                a[row] = distribution(random);
                b[row] = distribution(random);
                for (std::size_t column = 0; column < N; ++column)
                {
                    left[row][column] = distribution(random);
                    right[row][column] = distribution(random);
                }
            }

            if constexpr (N == 3 || N == 4)
            {
                auto stable = left;
                for (std::size_t row = 0; row < N; ++row)
                {
                    stable[row][row] += 16.0f;
                }

                const auto inverse = stable.Inverse();
                Require((stable * inverse).NearlyEquals(M::Identity(), 2e-5f), "Inverse randomized residual.");
                libe::Matrix<double, N, N> reference;
                for (std::size_t row = 0; row < N; ++row)
                {
                    for (std::size_t column = 0; column < N; ++column)
                    {
                        reference[row][column] = stable[row][column];
                    }
                }

                const double referenceDeterminant = reference.Determinant();
                Require(std::abs(stable.Determinant() - referenceDeterminant) < std::abs(referenceDeterminant) * 1e-5,
                    "Determinant independent double reference.");
                const auto referenceInverse = reference.Inverse();
                for (std::size_t row = 0; row < N; ++row)
                {
                    for (std::size_t column = 0; column < N; ++column)
                    {
                        Require(std::abs(inverse[row][column] - referenceInverse[row][column]) < 1e-5,
                            "Inverse independent double reference.");
                    }
                }
            }

            const auto product = left * right;
            const auto transformed = left.TransformVector(a);
            const auto transpose = left.Transposed();
            for (std::size_t row = 0; row < N; ++row)
            {
                double reference = 0;
                for (std::size_t inner = 0; inner < N; ++inner)
                {
                    reference += double(a[inner]) * left[inner][row];
                }

                Require(std::abs(transformed[row] - reference) < 1e-4, "Matrix vector reference.");
                for (std::size_t column = 0; column < N; ++column)
                {
                    reference = 0;
                    for (std::size_t inner = 0; inner < N; ++inner)
                    {
                        reference += double(left[row][inner]) * right[inner][column];
                    }

                    Require(std::abs(product[row][column] - reference) < 1e-4, "Matrix product reference.");
                    Require(transpose[row][column] == left[column][row], "Transpose reference.");
                }
            }

            const auto normal = a.Normalized();
            Require(std::abs(normal.Length() - 1.0f) < 1e-5f, "Normalization accuracy.");
            left = left * right;
            Require(left.NearlyEquals(product), "Matrix assignment aliasing.");
            a += a;
            a *= 0.5f;
            Require((a + b - b).NearlyEquals(a), "Generic arithmetic.");
        }
    }

    template<std::size_t N>
    void CheckInverseEdges()
    {
        using M = libe::Matrix<float, N, N>;
        auto singular = M::Identity();
        singular[1] = singular[0];
        RequireDomainError([&]
        {
            (void)singular.Inverse();
        });
        Require(std::abs(singular.Determinant()) < 1e-5f, "Duplicate-row determinant.");
        for (std::size_t row = 0; row < N; ++row)
        {
            for (std::size_t column = 0; column < N; ++column)
            {
                auto invalid = M::Identity();
                invalid[row][column] = std::numeric_limits<float>::infinity();
                RequireDomainError([&]
                {
                    (void)invalid.Inverse();
                });
                RequireDomainError([&]
                {
                    (void)invalid.Determinant();
                });
                invalid[row][column] = std::numeric_limits<float>::quiet_NaN();
                RequireDomainError([&]
                {
                    (void)invalid.Inverse();
                });
                RequireDomainError([&]
                {
                    (void)invalid.Determinant();
                });
            }
        }

        const std::array<float, 2> scales
        {
            1e-20f, 1e20f
        };
        for (float scale : scales)
        {
            auto extreme = M::Identity();
            for (std::size_t row = 0; row < N; ++row)
            {
                extreme[row][row] = scale;
            }

            Require((extreme * extreme.Inverse()).NearlyEquals(M::Identity()), "Extreme inverse fallback.");
        }

        M hilbert;
        for (std::size_t row = 0; row < N; ++row)
        {
            for (std::size_t column = 0; column < N; ++column)
            {
                hilbert[row][column] = 1.0f / float(row + column + 1);
            }
        }

        Require((hilbert * hilbert.Inverse()).NearlyEquals(M::Identity(), 0.002f), "Ill-conditioned inverse residual.");
    }

}

#if defined(LIBE_TEST_SUITE)
int RunActorTests()
#else
int main()
#endif
{
    static_assert(std::is_base_of_v<libe::Object, libe::Actor>);
    static_assert(!std::is_copy_constructible_v<libe::Actor>);
    static_assert(!std::is_move_constructible_v<libe::Actor>);
    static_assert(std::has_virtual_destructor_v<libe::Actor>);
    constexpr auto identity = libe::Matrix4x4f::Identity();
    static_assert((identity * identity)[2][2] == 1);
    static_assert(libe::Matrix<float, 2, 3>(1, 2, 3, 4, 5, 6).Transposed()[2][1] == 6);
    constexpr libe::Vector3f vector(1, 2, 3);
    static_assert(libe::Vector3f::Dot(vector, vector) == 14);
    static_assert((vector * 2.0f + vector)[2] == 9);
    static_assert(identity.Transposed()[3][3] == 1);
    static_assert(identity.TransformVector(libe::Vector4f(1, 2, 3, 4))[3] == 4);
    static_assert(sizeof(libe::Vector3f) == 12);
    static_assert(sizeof(libe::Vector4f) == 16);
    static_assert(sizeof(libe::Matrix3x3f) == 36);
    static_assert(sizeof(libe::Matrix4x4f) == 64);

    try
    {
        CheckMath<float>();
        CheckMath<double>();
        CheckMatrixAndVectorPaths<3>();
        CheckMatrixAndVectorPaths<4>();
        CheckMatrixAndVectorPaths<7>();
        CheckInverseEdges<3>();
        CheckInverseEdges<4>();
        struct EmbeddedMath
        {
            float Prefix = 0;
            libe::Matrix4x4f Value = libe::Matrix4x4f::Identity();
        };
        alignas(16) EmbeddedMath embedded;
        Require(embedded.Value.Transposed().NearlyEquals(embedded.Value), "Naturally embedded matrix alignment.");
        Require((embedded.Value * embedded.Value).NearlyEquals(embedded.Value), "Unaligned matrix multiplication.");
        const auto actor = libe::MakeShared<libe::Actor>();
        Require(actor->GetTransform().Position == libe::Vector3f(), "Default actor position.");
        Require(actor->GetTransform().Rotation == libe::Quaternionf::Identity(), "Default actor rotation.");
        Require(actor->GetTransform().Scale == libe::Vector3f(1), "Default actor scale.");
        actor->GetTransform().Position = libe::Vector3f(1, 2, 3);
        const libe::SharedPtr<const libe::Actor> constActor = actor;
        Require(constActor->GetTransform().Position == libe::Vector3f(1, 2, 3), "Mutable transform access.");
        actor->SetTransform(libe::Transformf::Identity());
        Require(constActor->GetTransform().Position == libe::Vector3f(), "Transform assignment.");
        libe::SharedPtr<libe::Object> root = libe::MakeShared<libe::Actor>();
        {
            const auto source = libe::MakeShared<ArchivedActor>();
            source->SetName(TEXT("archived 한글"));
            source->SetActive(false);
            source->SetTickEnabled(true);
            source->GetTransform().Position = libe::Vector3f(1, 2, 3);
            source->GetTransform().Rotation = libe::Quaternionf(0.1f, 0.2f, 0.3f, 0.4f);
            source->GetTransform().Scale = libe::Vector3f(2, 3, -4);
            source->Health = 37;
            const libe::SharedPtr<libe::Object> sourceRoot = source;
            libe::MemoryWriter writer(libe::ArchiveOptions
            {
                .Version = 7,
            });
            sourceRoot->Serialize(writer);

            const auto target = libe::MakeShared<ArchivedActor>();
            const auto* identity = target->GetReferencer();
            libe::SharedPtr<libe::Object> targetRoot = target;
            libe::MemoryReader reader(writer.GetData(), libe::ArchiveOptions
            {
                .Version = 7,
            });
            reader << *targetRoot;
            Require(target->GetName() == source->GetName() && !target->IsActive() && target->IsTickEnabled() &&
                target->Health == 37 && target->GetTransform().Position == source->GetTransform().Position &&
                target->GetTransform().Rotation == source->GetTransform().Rotation &&
                target->GetTransform().Scale == source->GetTransform().Scale &&
                target->GetReferencer() == identity && reader.GetRemainingBytes() == 0 && reader.GetVersion() == 7,
                "Object serialization must dispatch derived/base payload without overwriting lifetime identity.");
        }
        Require(root.Destroy() && !root, "Polymorphic root destruction invalidates the reference.");
        {
            const auto source = libe::MakeShared<ArchivedActor>();
            source->SetName(TEXT("archive name"));
            source->Health = 42;
            source->GetTransform().Position = libe::Vector3f(1, 2, 3);
            libe::YamlWriter yaml;
            source->Serialize(yaml);
            auto document = yaml.GetSerializer().GetText();
            const auto restored = libe::MakeShared<ArchivedActor>();
            libe::YamlReader yamlReader(document);
            restored->Serialize(yamlReader);
            Require(restored->GetName() == source->GetName() && restored->Health == 42 &&
                restored->GetTransform().Position == source->GetTransform().Position, "Generated YAML fields.");
            libe::BinaryWriter binary;
            source->Serialize(binary);
            libe::BinaryReader binaryReader(binary.GetSerializer().GetData());
            restored->SetName(TEXT("changed"));
            restored->Serialize(binaryReader);
            Require(restored->GetName() == source->GetName() && binaryReader.GetRemainingBytes() == 0,
                "Generated binary fields.");
            libe::YamlReader missing("{}");
            restored->Serialize(missing);
            Require(restored->GetName() == source->GetName() && restored->Health == 42, "Missing YAML fields preserve defaults.");

            libe::String unusual(std::u16string_view(u"a\0\xd800", 3));
            libe::YamlWriter textWriter;
            textWriter.Field("Text", unusual);
            libe::String text;
            libe::YamlReader textReader(textWriter.GetSerializer().GetText());
            textReader.Field("Text", text);
            Require(text == unusual, "YAML preserves every UTF-16 code unit.");
            libe::YamlReader limited(libe::ArchiveOptions
            {
                .MaxStringCodeUnits = 2,
            }, std::in_place, textWriter.GetSerializer().GetText());
            bool rejected = false;
            try
            {
                limited.Field("Text", text);
            }
            catch (const std::runtime_error&)
            {
                rejected = true;
            }
            Require(rejected && text == unusual, "YAML string limits preserve the previous value on failure.");

            auto renamed = binary.GetSerializer().GetData();
            libe::BinaryReader wrongSchema(renamed);
            int32_t other = 0;
            rejected = false;
            try
            {
                libe::ArchiveSchemaBuilder changed("ChangedActor");
                changed.Field<int32_t>("Other");
                wrongSchema.Schema(changed.Build(), [&]
                {
                    wrongSchema.Field(0, other);
                });
            }
            catch (const std::runtime_error&)
            {
                rejected = true;
            }
            Require(rejected, "Binary schema mismatch must fail before applying a value.");
        }

        {
            libe::ArchiveSchemaBuilder builder("StableSlots");
            builder.Field<int32_t>("First");
            builder.Field<float>("Second");
            const auto schema = builder.Build();
            int32_t first = 17;
            float second = 2.5f;
            libe::BinaryWriter writer;
            writer.Schema(schema, [&]
            {
                writer.Field(0, first);
                writer.Field(1, second);
            });
            Require(writer.GetSerializer().GetData().size() == 20,
                "Binary payload must contain one schema header and raw values only.");
            libe::BinaryReader reversed(writer.GetSerializer().GetData());
            bool rejected = false;
            try
            {
                reversed.Schema(schema, [&]
                {
                    reversed.Field(1, second);
                    reversed.Field(0, first);
                });
            }
            catch (const std::runtime_error&)
            {
                rejected = true;
            }
            Require(rejected && first == 17 && second == 2.5f, "Runtime-dependent field order must be rejected.");

            auto corrupted = std::vector<std::byte>(writer.GetSerializer().GetData().begin(), writer.GetSerializer().GetData().end());
            corrupted[4] ^= std::byte(1);
            libe::BinaryReader mismatch(std::span<const std::byte>(corrupted.data(), corrupted.size()));
            bool entered = false;
            rejected = false;
            try
            {
                mismatch.Schema(schema, [&]
                {
                    entered = true;
                });
            }
            catch (const std::runtime_error&)
            {
                rejected = true;
            }
            Require(rejected && !entered, "Schema mismatch must be detected before modifying the object.");

            libe::BinaryWriter omitted;
            rejected = false;
            try
            {
                omitted.Schema(schema, [&]
                {
                    omitted.Field(0, first);
                });
            }
            catch (const std::runtime_error&)
            {
                rejected = true;
            }
            Require(rejected, "Conditional omission must not produce a valid positional payload.");
        }

        {
            bool destroyed = false;
            const auto dying = libe::MakeShared<ArchivedActor>(destroyed);
            libe::MemoryWriter writer;
            writer << *dying;
            Require(destroyed && !dying, "Destroy during serialization must defer deletion until dispatch returns.");
        }
        std::cout << "Actor and Numerics checks passed.\n";
        return 0;
    }
    catch (const std::exception& exception)
    {
        std::cerr << exception.what() << '\n';
        return 1;
    }
}
