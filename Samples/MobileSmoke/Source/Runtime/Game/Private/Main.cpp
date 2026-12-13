#include "PlatformDefines.h"
#include "String_.h"

#if LIBE_SMOKE_APP
#include "Launch.h"
#include "RhiSwapchain.h"
#include "CubeVertex.generated.h"
#include "CubePixel.generated.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <stdexcept>
#endif
#if LIBE_SMOKE_APP && PLATFORM_ANDROID
#include <android/log.h>
#else
#include <cstdio>
#endif

static_assert(PLATFORM_ANDROID == LIBE_EXPECT_ANDROID);
static_assert(!PLATFORM_ANDROID || (!PLATFORM_LINUX && sizeof(void*) == 8));
static_assert(PLATFORM_IOS == LIBE_EXPECT_IOS);
#if PLATFORM_IOS
static_assert(!PLATFORM_MACOS && sizeof(void*) == 8);
static_assert(TARGET_OS_SIMULATOR == LIBE_EXPECT_SIMULATOR);
#endif

namespace
{
    bool RunSmokeTest() noexcept
    {
        try
        {
            const auto message = libe::String::Format(u" MobileSmoke {} ", sizeof(void*) * 8);
            return message.Trim().View() == u"MobileSmoke 64";
        }
        catch (...)
        {
            return false;
        }
    }
}

#if LIBE_SMOKE_APP
namespace
{
    constexpr auto MakeCubeVertices()
    {
        // Each face has its own normal and tint, including at shared corners.
        constexpr float kCorners[6][2] =
        {
            { -1, -1 }, { 1, -1 }, { 1, 1 },
            { -1, -1 }, { 1, 1 }, { -1, 1 },
        };
        constexpr std::array<float, 3> kTints[] =
        {
            { 0.16f, 0.08f, 0.42f },
            { 0.025f, 0.32f, 0.40f },
            { 0.04f, 0.095f, 0.28f },
        };

        std::array<libe::RhiVertex, 36> vertices{};
        size_t index = 0;
        for (size_t axis = 0; axis < 3; ++axis)
        {
            for (float sign : { -1.0f, 1.0f })
            {
                for (const auto& corner : kCorners)
                {
                    auto& vertex = vertices[index++];
                    vertex.Position[axis] = sign;
                    vertex.Position[(axis + 1) % 3] = sign * corner[0];
                    vertex.Position[(axis + 2) % 3] = corner[1];
                    vertex.Normal[axis] = sign;
                    vertex.Color = kTints[axis];
                }
            }
        }
        return vertices;
    }

    constexpr auto kCubeVertices = MakeCubeVertices();

    struct Cube
    {
        double AngleRadians = 0.6;
        float X = 0;
        float Y = 0;
        std::optional<uint32_t> Drag;

        void Update(const libe::MobileFrame& frame, const libe::WindowSurface& surface)
        {
            using libe::TouchPhase;
            for (const auto& touch : frame.Touches)
            {
                if (touch.Phase == TouchPhase::Began && !Drag)
                {
                    Drag = touch.Id;
                }
                if (Drag != touch.Id)
                {
                    continue;
                }

                if (touch.Phase == TouchPhase::Canceled)
                {
                    Drag.reset();
                    X = 0;
                    Y = 0;
                    continue;
                }

                X = std::clamp(2 * touch.X / surface.Width - 1, -1.0f, 1.0f);
                Y = std::clamp(1 - 2 * touch.Y / surface.Height, -1.0f, 1.0f);
                if (touch.Phase == TouchPhase::Ended)
                {
                    Drag.reset();
                }
            }

            if (!Drag)
            {
                AngleRadians += frame.DeltaSeconds * 0.8;
            }
        }
    };

    libe::RenderFrame CreateRenderer(libe::RhiDevice& device)
    {
        using namespace libe;
        auto pipeline = std::make_shared<RhiPipeline>();
        pipeline->Initialize(device, RhiPipelineDesc
        {
            .Vertices = kCubeVertices,
            .VertexShader = std::as_bytes(std::span(shaders::kCubeVertex)),
            .PixelShader = std::as_bytes(std::span(shaders::kCubePixel)),
            .DepthTest = true,
            .UsesVertexNormal = true,
        });

        return [pipeline, cube = Cube{}](RhiSwapchain& swapchain, const WindowSurface& surface,
            const MobileFrame& frame) mutable
        {
            constexpr std::array<float, 4> kPortrait
            {
                0.015f, 0.32f, 0.65f, 1.0f,
            };
            constexpr std::array<float, 4> kLandscape
            {
                0.60f, 0.12f, 0.035f, 1.0f,
            };
            cube.Update(frame, surface);
            const float side = static_cast<float>(std::min(surface.Width, surface.Height));
            // The projected bounding sphere fits within 0.84 of the short axis.
            const float available = std::min((1 - std::abs(cube.X)) * surface.Width,
                (1 - std::abs(cube.Y)) * surface.Height);
            const float size = std::clamp(available / 0.84f, side * 0.5f, side);

            swapchain.BeginFrame(surface.Width, surface.Height,
                surface.Width > surface.Height ? kLandscape : kPortrait);
            swapchain.Draw(RhiDrawCommand
            {
                .Pipeline = pipeline,
                .Constants =
                {
                    static_cast<float>(std::cos(cube.AngleRadians)),
                    static_cast<float>(std::sin(cube.AngleRadians)),
                    size / surface.Width, size / surface.Height,
                    cube.X, cube.Y,
                },
                .ConstantCount = 8,
                .VertexCount = kCubeVertices.size(),
                .Viewport =
                {
                    .Width = surface.Width,
                    .Height = surface.Height,
                },
            });
            swapchain.Present();
        };
    }
}

libe::ApplicationDesc libe::GetApplicationDesc()
{
    if (!RunSmokeTest())
    {
        throw std::runtime_error("MobileSmoke failed");
    }
#if PLATFORM_ANDROID
    __android_log_write(ANDROID_LOG_INFO, "MobileSmoke", "MobileSmoke passed");
#else
    std::puts("MobileSmoke passed");
#endif

    return ApplicationDesc
    {
        .CreateRenderer = CreateRenderer,
    };
}
#else
int main()
{
    const bool passed = RunSmokeTest();
    std::puts(passed ? "MobileSmoke passed" : "MobileSmoke failed");
    return passed ? 0 : 1;
}
#endif
