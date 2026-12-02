#include "Camera.h"

#include <cmath>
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
    void Reject(Action action)
    {
        try
        {
            action();
        }
        catch (const std::domain_error&)
        {
            return;
        }

        throw std::runtime_error("Expected invalid camera input rejection.");
    }

    template<std::floating_point T>
    libe::Vector3<T> Project(const libe::Matrix4x4<T>& matrix, const libe::Vector3<T>& point)
    {
        const auto clip = matrix.TransformVector(libe::Vector4<T>(point[0], point[1], point[2], T(1)));
        Require(clip[3] > T(0), "Visible points require positive clip W.");
        return libe::Vector3<T>(clip[0], clip[1], clip[2]) / clip[3];
    }

    template<std::floating_point T>
    void CheckProjectionMath()
    {
        using V = libe::Vector3<T>;
        using M = libe::Matrix4x4<T>;
        using Q = libe::Quaternion<T>;
        const T halfPi = std::numbers::pi_v<T> / T(2);
        const auto perspective = M::PerspectiveRightHanded(halfPi, T(2), T(1), T(11));
        Require(Project(perspective, V(0, 0, -1)).NearlyEquals(V(0, 0, 0)), "Perspective near depth.");
        Require(Project(perspective, V(0, 0, -11)).NearlyEquals(V(0, 0, 1)), "Perspective far depth.");
        Require(Project(perspective, V(2, 1, -1)).NearlyEquals(V(1, 1, 0)), "Perspective FOV/aspect corner.");
        const auto close = Project(perspective, V(1, 0, -2));
        const auto distant = Project(perspective, V(1, 0, -4));
        Require(std::abs(close[0] - T(2) * distant[0]) < T(1e-5), "Perspective foreshortening.");
        const auto behind = perspective.TransformVector(libe::Vector4<T>(0, 0, 1, 1));
        Require(behind[3] < T(0), "Behind-camera homogeneous clipping.");

        const auto orthographic = M::OrthographicRightHanded(T(8), T(4), T(0), T(10));
        Require(Project(orthographic, V(4, 2, 0)).NearlyEquals(V(1, 1, 0)), "Orthographic near corner.");
        Require(Project(orthographic, V(-4, -2, -10)).NearlyEquals(V(-1, -1, 1)), "Orthographic far corner.");
        Require(std::abs(Project(orthographic, V(2, 0, -2))[0] -
            Project(orthographic, V(2, 0, -8))[0]) < T(1e-5), "Orthographic size is depth independent.");

        const V position(3, -2, 5);
        const auto unit = Q::FromAxisAngle(V(1, 2, -1), T(0.7));
        const Q rotation(unit.Imaginary * T(5), unit.W * T(5));
        const auto view = M::ViewFromPose(position, rotation);
        Require(view.TransformPoint(position).NearlyEquals(V()), "View maps the eye to the origin.");
        const V localPoint(T(0.5), T(-0.3), T(-4));
        const auto worldPoint = rotation.RotateVector(localPoint) + position;
        Require(view.TransformPoint(worldPoint).NearlyEquals(localPoint), "View inverts camera rotation/translation.");
        const auto pose = M::AffineTransformation(position, V(T(1)), rotation);
        Require((pose * view).NearlyEquals(M::Identity()), "Rigid pose/view round trip.");
        Require(Project(view * perspective, worldPoint).NearlyEquals(Project(perspective, localPoint)),
            "World-view-projection order.");

        const std::array<T, 4> invalidPositiveValues
        {
            T(0), T(-1), std::numeric_limits<T>::infinity(), std::numeric_limits<T>::quiet_NaN(),
        };
        for (T invalid : invalidPositiveValues)
        {
            Reject([&]()
            {
                (void)M::PerspectiveRightHanded(halfPi, invalid, T(1), T(10));
            });
            Reject([&]()
            {
                (void)M::PerspectiveRightHanded(halfPi, T(1), invalid, T(10));
            });
            Reject([&]()
            {
                (void)M::OrthographicRightHanded(invalid, T(4), T(0), T(10));
            });
        }

        const std::array<T, 6> invalidFieldsOfView
        {
            T(0), T(-1), std::numbers::pi_v<T>, T(4),
            std::numeric_limits<T>::infinity(), std::numeric_limits<T>::quiet_NaN(),
        };
        for (T invalid : invalidFieldsOfView)
        {
            Reject([&]()
            {
                (void)M::PerspectiveRightHanded(invalid, T(1), T(1), T(10));
            });
        }

        Reject([&]()
        {
            (void)M::PerspectiveRightHanded(halfPi, T(1), T(1), T(1));
        });
        Reject([&]()
        {
            (void)M::PerspectiveRightHanded(halfPi, T(1), T(2), T(1));
        });
        Reject([&]()
        {
            (void)M::OrthographicRightHanded(T(4), T(4), T(-1), T(10));
        });
        Reject([&]()
        {
            (void)M::ViewFromPose(V(std::numeric_limits<T>::quiet_NaN(), 0, 0), Q());
        });
        Reject([&]()
        {
            (void)M::ViewFromPose(V(), Q(0, 0, 0, 0));
        });
        Reject([&]()
        {
            (void)M::PerspectiveRightHanded(std::numeric_limits<T>::denorm_min(), T(1), T(1), T(10));
        });
    }

    void CheckRenderView()
    {
        using namespace libe;
        Camera camera;
        const Transformf pose
        {
            .Position = Vector3f(1, 2, 3),
            .Rotation = Quaternionf::FromAxisAngle(Vector3f(0, 1, 0), 0.4f),
            .Scale = Vector3f(0, std::numeric_limits<float>::quiet_NaN(), -3),
        };
        const RhiViewport viewport
        {
            .X = 20,
            .Y = 30,
            .Width = 800,
            .Height = 400,
        };
        const auto snapshot = camera.CreateRenderView(pose, viewport);
        Require(snapshot.GetViewport().X == 20 && snapshot.GetViewport().Y == 30 &&
            snapshot.GetViewport().Width == 800 && snapshot.GetViewport().Height == 400,
            "Snapshot preserves the selected viewport.");
        Require(snapshot.GetPosition() == pose.Position, "Snapshot owns the camera position.");
        const auto identityScalePose = Transformf
        {
            .Position = pose.Position,
            .Rotation = pose.Rotation,
            .Scale = Vector3f(1),
        };
        Require(snapshot.GetViewMatrix().NearlyEquals(camera.CreateRenderView(identityScalePose, viewport).GetViewMatrix()),
            "Camera ignores all scale values.");
        Require(snapshot.GetProjectionMatrix().NearlyEquals(camera.GetProjectionMatrix(2)), "Viewport determines aspect.");
        const auto projectionBefore = snapshot.GetProjectionMatrix();
        camera.VerticalFovRadians = 0.5f;
        Require(snapshot.GetProjectionMatrix() == projectionBefore, "Snapshot does not reference mutable camera settings.");
        const auto changed = camera.CreateRenderView(pose, viewport);
        Require(!changed.GetProjectionMatrix().NearlyEquals(projectionBefore), "New snapshots reflect camera changes.");
        auto copy = snapshot;
        copy = changed;
        Require(copy.GetViewProjectionMatrix() == changed.GetViewProjectionMatrix(), "Snapshots support ordinary value copying.");
        const auto model = Transformf
        {
            .Position = Vector3f(-3, 1, 0),
            .Rotation = Quaternionf::FromAxisAngle(Vector3f(0, 0, 1), 0.3f),
            .Scale = Vector3f(2),
        }.GetMatrix();
        const Vector4f point(1, 2, 3, 1);
        Require(snapshot.GetLocalToClip(model).TransformVector(point).NearlyEquals(
            snapshot.GetProjectionMatrix().TransformVector(snapshot.GetViewMatrix().TransformVector(model.TransformVector(point)))),
            "Local-to-clip composes model, view, projection.");
        camera.Projection = CameraProjection::Orthographic;
        camera.OrthographicHeight = 4;
        const auto ortho = camera.CreateRenderView(pose, viewport);
        Require(ortho.GetProjectionMatrix().NearlyEquals(Matrix4x4f::OrthographicRightHanded(8, 4, 0.1f, 1000)),
            "Orthographic height and viewport aspect.");
        Reject([&]()
        {
            (void)camera.CreateRenderView(pose, RhiViewport());
        });
        Reject([&]()
        {
            (void)camera.CreateRenderView(pose, RhiViewport
            {
                .X = std::numeric_limits<uint32_t>::max(),
                .Width = 2,
                .Height = 1,
            });
        });
        camera.Projection = static_cast<CameraProjection>(99);
        Reject([&]()
        {
            (void)camera.GetProjectionMatrix(1);
        });
    }
}

#if defined(LIBE_TEST_SUITE)
int RunCameraTests()
#else
int main()
#endif
{
    static_assert(std::is_copy_constructible_v<libe::RenderView>);
    static_assert(std::is_copy_constructible_v<libe::Camera> && !std::is_polymorphic_v<libe::Camera>);
    static_assert(!std::is_default_constructible_v<libe::RenderView>);
    static_assert(std::is_same_v<decltype(std::declval<libe::RenderView&>().GetViewMatrix()), const libe::Matrix4x4f&>);
    static_assert(!libe::RhiViewport().Fits(100, 100));
    static_assert(libe::RhiViewport
    {
        .X = 2,
        .Y = 3,
        .Width = 10,
        .Height = 20,
    }.Fits(12, 23));
    static_assert(!libe::RhiViewport
    {
        .X = std::numeric_limits<uint32_t>::max(),
        .Width = 2,
        .Height = 1,
    }.Fits(100, 100));
    try
    {
        Require(libe::Camera::StaticType()->IsValueType() && !libe::Camera::StaticType()->CanCreateInstance(),
            "Camera is reflected value metadata without Object construction.");
        CheckProjectionMath<float>();
        CheckProjectionMath<double>();
        CheckRenderView();
        std::cout << "Camera and RenderView checks passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
