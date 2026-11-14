#include <Actor.h>

#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <type_traits>

namespace
{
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
        transform.Scale[0] = T(0);
        RequireDomainError([&]
        {
            (void)transform.InverseTransformPoint(x);
        });
    }
}

int main()
{
    static_assert(std::is_base_of_v<libe::Object, libe::Actor>);
    static_assert(!std::is_copy_constructible_v<libe::Actor>);
    static_assert(!std::is_move_constructible_v<libe::Actor>);
    static_assert(std::has_virtual_destructor_v<libe::Actor>);
    constexpr auto identity = libe::Matrix4x4F::Identity();
    static_assert((identity * identity)[2][2] == 1);
    static_assert(libe::Matrix<float, 2, 3>(1, 2, 3, 4, 5, 6).Transposed()[2][1] == 6);
    constexpr libe::Vector3F vector(1, 2, 3);
    static_assert(libe::Vector3F::Dot(vector, vector) == 14);

    try
    {
        CheckMath<float>();
        CheckMath<double>();
        libe::Actor actor;
        Require(actor.GetTransform().Position == libe::Vector3F(), "Default actor position.");
        Require(actor.GetTransform().Rotation == libe::QuaternionF::Identity(), "Default actor rotation.");
        Require(actor.GetTransform().Scale == libe::Vector3F(1), "Default actor scale.");
        actor.GetTransform().Position = libe::Vector3F(1, 2, 3);
        const libe::Actor& constActor = actor;
        Require(constActor.GetTransform().Position == libe::Vector3F(1, 2, 3), "Mutable transform access.");
        actor.SetTransform(libe::TransformF::Identity());
        Require(constActor.GetTransform().Position == libe::Vector3F(), "Transform assignment.");
        libe::Object* root = new libe::Actor();
        delete root;
        std::cout << "Actor and Numerics checks passed.\n";
        return 0;
    }
    catch (const std::exception& exception)
    {
        std::cerr << exception.what() << '\n';
        return 1;
    }
}
