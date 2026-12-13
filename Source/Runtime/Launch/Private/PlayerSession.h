#pragma once

#include "BuildConfig.h"
#include "Engine.h"
#include "Launch.h"

namespace libe
{
    // One session per application, independent of the number of drawable lifetimes.
    class PlayerSession final
    {
    public:
        PlayerSession() = default;
        PlayerSession(const PlayerSession&) = delete;
        PlayerSession& operator=(const PlayerSession&) = delete;

        void Start(Engine& engine, const ApplicationDesc& desc)
        {
            if (desc.Configure)
            {
                desc.Configure(engine);
            }
            if constexpr (!LIBE_EDITOR)
            {
                m_scene = engine.GetScene();
                if (m_scene)
                {
                    m_scene->BeginPlay();
                }
            }
        }

        ~PlayerSession() noexcept
        {
            if (m_scene)
            {
                m_scene->EndPlay();
            }
        }

    private:
        SharedPtr<Scene> m_scene = nullptr;
    };
}
