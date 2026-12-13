#include "BuildConfig.h"
#include "Crystal.h"
#if !LIBE_EDITOR
#include "Engine.h"
#include "Launch.h"
#endif
#include <cmath>

namespace sample
{
    using namespace libe;

    void Crystal::BeginPlay()
    {
        SetTickEnabled(true);
    }

    void Crystal::Tick(float deltaTime)
    {
        m_angleRadians += deltaTime;
        auto& pose = GetTransform();
        pose.Rotation = Quaternionf::FromAxisAngle(Vector3f(0, 1, 0), m_angleRadians);
        pose.Position[1] = 0.14f * std::sin(2 * m_angleRadians);
    }

    void Crystal::OnPointerPressed(const Vector3f&, const Vector3f&)
    {
        SetTickEnabled(!IsTickEnabled());
        GetTransform().Scale = Vector3f(IsTickEnabled() ? 1.0f : 0.65f);
    }

#if !LIBE_EDITOR
    static void Configure(Engine& engine)
    {
        // Keep the same lightweight settings on software and hardware adapters.
        engine.SetRenderSettings(RenderSettings
        {
            .Shadows = ShadowMethod::None,
            .AmbientOcclusion = AmbientOcclusionMethod::None,
            .Reflections = ReflectionMethod::None,
            .SmaaEnabled = false,
            .Transparency = TransparencyMethod::Rasterized,
            .ToonOutline = {},
            .ToneMapping =
            {
                .Exposure = ExposureMode::Manual,
            },
            .LensFlare =
            {
                .Enabled = false,
            },
            .Bloom =
            {
                .Enabled = false,
            },
        });
    }
#endif
}

#if !LIBE_EDITOR
libe::ApplicationDesc libe::GetApplicationDesc()
{
    return ApplicationDesc
    {
        .Window =
        {
            .Title = "Shared Scene",
        },
        .Configure = sample::Configure,
    };
}
#endif
