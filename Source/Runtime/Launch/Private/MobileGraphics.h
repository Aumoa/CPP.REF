#pragma once

#include "Launch.h"
#include "BuildConfig.h"
#include "MobileFrameState.h"
#include "PlatformApplication.h"
#if LIBE_WITH_ENGINE
#include "PlayerSession.h"
#endif
#include "RhiDevice.h"
#include "RhiSwapchain.h"
#include <optional>
#include <stdexcept>
#include <vector>

namespace libe
{
    class MobileGraphics
    {
    public:
#if LIBE_WITH_ENGINE
        std::filesystem::path ContentRoot;

        PlatformApplication& GetPlatform() noexcept
        {
            return m_engine.m_application;
        }

        bool Draw(const ApplicationDesc& application, const WindowSurface& surface, MobileFrameState& frames)
        {
            if (!m_width)
            {
                if (application.CreateRenderer)
                {
                    throw std::invalid_argument("Engine targets use Configure instead of CreateRenderer.");
                }
                m_engine.m_renderer.Initialize(surface);
                if (!m_player)
                {
                    m_engine.SetSimulationScene(m_engine.GetScene());
                    m_player.emplace().Start(m_engine, application, ContentRoot);
                }
            }

            const auto frame = frames.BeginFrame();
            m_events.clear();
            if (m_cancelPointer)
            {
                m_events.emplace_back(MouseButtonEvent
                {
                    .Button = MouseButton::Left,
                    .IsCanceled = true,
                });
                m_cancelPointer = false;
            }
            for (const auto& touch : frame.Touches)
            {
                RoutePointer(touch);
            }
            if (!m_engine.ApplyFrameInput(surface.Width, surface.Height, m_events, false, surface.DpiScale) ||
                !m_engine.TickWindow(surface, static_cast<float>(frame.DeltaSeconds), true))
            {
                throw std::runtime_error("The application scene was destroyed during a frame.");
            }
            frames.EndFrame();
            return UpdateSize(surface);
        }

        const RhiDeviceInfo& GetInfo() const
        {
            return m_engine.m_renderer.m_renderContext.GetDevice().GetInfo();
        }

        void Shutdown() noexcept
        {
            m_engine.m_renderer.Shutdown();
            m_width = 0;
            m_height = 0;
            if (m_pointer)
            {
                // Frame reset discards queued OS touches. Release gameplay capture on resume.
                m_cancelPointer = true;
                m_pointer.reset();
            }
        }

    private:
        void RoutePointer(const TouchEvent& touch)
        {
            if (touch.Phase == TouchPhase::Began && !m_pointer)
            {
                m_pointer = touch.Id;
            }
            if (touch.Id != m_pointer)
            {
                return;
            }
            const auto x = static_cast<int32_t>(touch.X);
            const auto y = static_cast<int32_t>(touch.Y);
            if (touch.Phase == TouchPhase::Moved)
            {
                m_events.emplace_back(MouseMoveEvent
                {
                    x, y,
                });
                return;
            }

            const bool down = touch.Phase == TouchPhase::Began;
            m_events.emplace_back(MouseButtonEvent
            {
                MouseButton::Left, down, x, y, touch.Phase == TouchPhase::Canceled,
            });
            if (!down)
            {
                m_pointer.reset();
            }
        }

        Engine m_engine;
        std::optional<PlayerSession> m_player;
        std::vector<PlatformEvent> m_events;
        std::optional<uint32_t> m_pointer;
        bool m_cancelPointer = false;
#else
        PlatformApplication& GetPlatform() noexcept
        {
            return m_platform;
        }

        // Returns true on the first frame of a drawable size.
        bool Draw(const ApplicationDesc& application, const WindowSurface& surface, MobileFrameState& frames)
        {
            if (!m_render)
            {
                if (!application.CreateRenderer || application.Configure)
                {
                    throw std::invalid_argument("A mobile application must supply CreateRenderer.");
                }

                m_device.Initialize(surface);
                m_swapchain.Initialize(m_device);
                m_render = application.CreateRenderer(m_device);
                if (!m_render)
                {
                    throw std::logic_error("CreateRenderer returned an empty callback.");
                }
            }

            m_render(m_swapchain, surface, frames.BeginFrame());
            frames.EndFrame();
            return UpdateSize(surface);
        }

        const RhiDeviceInfo& GetInfo() const
        {
            return m_device.GetInfo();
        }

        void Shutdown() noexcept
        {
            m_render = nullptr;
            m_swapchain.Shutdown();
            m_device.Shutdown();
            m_width = 0;
            m_height = 0;
        }

    private:
        PlatformApplication m_platform;
        RhiDevice m_device;
        RhiSwapchain m_swapchain;
        RenderFrame m_render;
#endif
        bool UpdateSize(const WindowSurface& surface) noexcept
        {
            const bool resized = m_width != surface.Width || m_height != surface.Height;
            m_width = surface.Width;
            m_height = surface.Height;
            return resized;
        }

        uint32_t m_width = 0;
        uint32_t m_height = 0;
    };
}
