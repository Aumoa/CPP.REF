#include "PlaySession.h"

#include "CameraComponent.h"
#include "Scene.h"
#include <cstdio>
#include <stdexcept>

namespace
{
    using namespace libe;

    class ProbeSession final : public PlaySession
    {
    public:
        explicit ProbeSession(Scene& scene)
            : m_scene(scene.AsRef())
            , m_marker(scene.CreateActor())
        {
            m_marker->SetName(String(u"PIE Probe"));
            std::puts("PIE session started");
        }

        virtual ~ProbeSession() noexcept override
        {
            if (m_scene && m_scene->ContainsActor(m_marker))
            {
                std::puts("PIE session stopped with live scene");
            }
        }

        virtual void OnGameViewPointer(const PlatformEvent& event, const GameViewPointerContext& context) override
        {
            const auto* button = std::get_if<MouseButtonEvent>(&event);
            if (!button || !button->IsDown || button->Button != MouseButton::Left)
            {
                return;
            }

            const auto& viewport = context.View.GetViewport();
            const auto* cameraOwner = context.Camera->GetOwner();
            if (!cameraOwner || cameraOwner->GetScene() != m_scene.Get() ||
                context.View.GetPosition() != cameraOwner->GetTransform().Position ||
                context.X >= viewport.Width || context.Y >= viewport.Height ||
                viewport.X == 0 || viewport.Y == 0 ||
                viewport.X + context.X != static_cast<uint32_t>(button->X) ||
                viewport.Y + context.Y != static_cast<uint32_t>(button->Y))
            {
                throw std::runtime_error("External game received the wrong Game View context.");
            }

            m_marker->SetName(String(u"PIE Probe Clicked"));
            std::puts("PIE session received click");
        }

    private:
        SharedRef<Scene> m_scene;
        SharedRef<Actor> m_marker;
    };

    const bool kRegistered = []
    {
        RegisterPlaySession([](Scene& scene) -> std::unique_ptr<PlaySession>
        {
            return std::make_unique<ProbeSession>(scene);
        });
        return true;
    }();
}
