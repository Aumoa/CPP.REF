#include "Engine.h"
#include "Launch.h"
#include "ManagedHost.h"
#include <array>
#include <exception>
#include <fstream>
#include <iostream>
#include <stdexcept>

extern "C" const libe::NativeObjectApi* LibeGetObjectBindingApi() noexcept;

namespace
{
    using namespace libe;

    // Exercise readback with a width that requires padded GPU rows on D3D12 and Metal.
    constexpr uint32_t kWidth = 1281;
    constexpr uint32_t kHeight = 720;
    constexpr float kDeltaTime = 1.0f / 60.0f;

    void Require(bool condition, const char* message)
    {
        if (!condition)
        {
            throw std::runtime_error(message);
        }
    }

    void Capture(Engine& engine, const char* fileName, std::span<const PlatformEvent> events = std::span<const PlatformEvent>())
    {
        const auto pixels = engine.TickOffscreen(kWidth, kHeight, kDeltaTime, events);
        Require(pixels.size() == kWidth * kHeight * 4, "Offscreen readback returned an unexpected pixel count.");

        std::ofstream file(fileName, std::ios::binary);
        file.write(reinterpret_cast<const char*>(pixels.data()), static_cast<std::streamsize>(pixels.size()));
        Require(file.good(), "Cannot write offscreen capture.");
    }

    std::array<PlatformEvent, 2> Click(MouseButton button, int32_t x, int32_t y)
    {
        return
        {
            MouseButtonEvent
            {
                .Button = button,
                .IsDown = true,
                .X = x,
                .Y = y,
            },
            MouseButtonEvent
            {
                .Button = button,
                .IsDown = false,
                .X = x,
                .Y = y,
            },
        };
    }

    struct Probe
    {
        Engine Instance;
        std::exception_ptr Failure;
    };

    int32_t RunProbe(void* context, const char*) noexcept
    {
        auto& probe = *static_cast<Probe*>(context);
        try
        {
            auto& engine = probe.Instance;
            engine.InitializeOffscreen();
            GetApplicationDesc().Configure(engine);

            const auto scene = engine.GetScene();
            SharedPtr<Actor> box;
            SharedPtr<Actor> camera;
            scene->ForEachActor([&](Actor& actor)
            {
                if (actor.GetName() == String(u"Box"))
                {
                    box = actor.AsRef().AsPtr();
                }
                if (actor.GetName() == String(u"Main Camera"))
                {
                    camera = actor.AsRef().AsPtr();
                }
            });
            Require(box && camera && scene->GetActorCount() == 2, "The editor did not create its default scene.");
            Capture(engine, "before.rgba");
            Capture(engine, "menu.rgba", Click(MouseButton::Right, 24, 70));
            Require(scene->ContainsActor(box), "Opening the context menu changed the scene.");
            Capture(engine, "after.rgba", Click(MouseButton::Left, 44, 172));
            Require(!box && scene->GetActorCount() == 1 && scene->ContainsActor(camera),
                "Delete Actor did not invalidate the Box and preserve the Main Camera.");

            return 0;
        }
        catch (...)
        {
            probe.Failure = std::current_exception();
            return 1;
        }
    }
}

int main()
{
    try
    {
        Probe probe;
        const auto* objects = LibeGetObjectBindingApi();
        Require(objects != nullptr, "Cannot initialize the editor binding API.");
        const std::array arguments
        {
            "--project", "Game.libeproj",
        };
        const auto result = libe::RunManagedApplication(libe::GetManagedApplicationDesc(), *objects,
            RunProbe, &probe, arguments);
        if (probe.Failure)
        {
            std::rethrow_exception(probe.Failure);
        }
        return result;
    }
    catch (const std::exception& exception)
    {
        std::cerr << exception.what() << '\n';
        return 1;
    }
}
