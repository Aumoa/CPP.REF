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
        const Q scaled(aroundZ.m_vector * T(3), aroundZ.m_w * T(3));
        Require(scaled.RotateVector(x).NearlyEquals(y), "Nonunit quaternion rotation.");
        const Q identity = scaled * scaled.Inverse();
        Require(identity.m_vector.NearlyEquals(V()) && std::abs(identity.m_w - T(1)) < T(1e-5),
            "Quaternion inverse.");

        Tr transform;
        Require(transform.TransformPoint(x).NearlyEquals(x), "Identity transform.");
        transform.m_position = V(10, 20, 30);
        transform.m_rotation = aroundZ;
        transform.m_scale = V(2, 3, -4);
        Require(transform.TransformPoint(x).NearlyEquals(V(10, 22, 30)), "Scale rotate translate order.");
        Require(transform.TransformVector(x).NearlyEquals(V(0, 2, 0)), "Vectors omit translation.");
        const V point(2, -3, 4);
        Require(transform.InverseTransformPoint(transform.TransformPoint(point)).NearlyEquals(point),
            "Inverse point with rotated nonuniform negative scale.");
        Require(transform.InverseTransformVector(transform.TransformVector(point)).NearlyEquals(point),
            "Inverse vector.");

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
        transform.m_scale[0] = T(0);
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
    constexpr libe::Vector3F vector(1, 2, 3);
    static_assert(libe::Vector3F::Dot(vector, vector) == 14);

    try
    {
        CheckMath<float>();
        CheckMath<double>();
        libe::Actor actor;
        Require(actor.GetTransform().m_position == libe::Vector3F(), "Default actor position.");
        Require(actor.GetTransform().m_rotation == libe::QuaternionF::Identity(), "Default actor rotation.");
        Require(actor.GetTransform().m_scale == libe::Vector3F(1), "Default actor scale.");
        actor.GetTransform().m_position = libe::Vector3F(1, 2, 3);
        const libe::Actor& constActor = actor;
        Require(constActor.GetTransform().m_position == libe::Vector3F(1, 2, 3), "Mutable transform access.");
        actor.SetTransform(libe::TransformF::Identity());
        Require(constActor.GetTransform().m_position == libe::Vector3F(), "Transform assignment.");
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
