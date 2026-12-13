#include "CameraComponent.h"
#include "Crystal.h"
#include "DirectionalLightComponent.h"
#include "Engine.h"
#include "Launch.h"
#include "StaticMeshComponent.h"
#include <cmath>
#include <numbers>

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

    static SharedRef<StaticMesh> MakeCrystal()
    {
        StaticMeshData mesh;
        mesh.Positions.emplace_back(0, 1.35f, 0);
        mesh.Positions.emplace_back(0, -1.35f, 0);
        constexpr uint32_t kSides = 6;
        for (uint32_t i = 0; i < kSides; ++i)
        {
            const float angle = i * 2 * std::numbers::pi_v<float> / kSides;
            mesh.Positions.emplace_back(std::cos(angle), 0.3f, std::sin(angle));
            const uint32_t a = 2 + i;
            const uint32_t b = 2 + (i + 1) % kSides;
            mesh.Indices.insert(mesh.Indices.end(),
            {
                0, b, a,
                1, a, b,
            });
        }
        return MakeShared<StaticMesh>(std::move(mesh));
    }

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

        const auto scene = engine.GetScene();
        const auto camera = scene->CreateActor();
        camera->GetTransform().Position = Vector3f(0, 0, 6);
        camera->AddComponent<CameraComponent>();

        const auto sun = scene->CreateActor();
        sun->GetTransform().Rotation = Quaternionf::FromAxisAngle(Vector3f(-1, -1, 0), 0.9f);
        const auto light = sun->AddComponent<DirectionalLightComponent>();
        light->SetColor(Vector3f(0.12f, 0.8f, 1.0f));
        light->SetIntensity(3.0f);

        const auto mesh = MakeCrystal();
        const auto crystal = scene->CreateActor<Crystal>();
        crystal->AddComponent<StaticMeshComponent>()->SetMesh(mesh);
        for (float side : { -1.0f, 1.0f })
        {
            const auto satellite = scene->CreateActor();
            satellite->SetParent(crystal);
            satellite->GetTransform().Position = Vector3f(1.27f * side, -0.36f * side, 0);
            satellite->GetTransform().Scale = Vector3f(0.24f);
            satellite->AddComponent<StaticMeshComponent>()->SetMesh(mesh);
        }
    }
}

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
