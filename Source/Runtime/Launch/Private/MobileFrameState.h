#pragma once

#include "Launch.h"
#include <algorithm>
#include <chrono>
#include <optional>
#include <vector>

namespace libe
{
    // All input and display callbacks run on the window's owner thread.
    class MobileFrameState
    {
        using Clock = std::chrono::steady_clock;

        struct Contact
        {
            uintptr_t NativeId;
            TouchEvent Latest;
        };

    public:
        void Touch(uintptr_t nativeId, TouchPhase phase, float x, float y)
        {
            if (!m_previous)
            {
                return;
            }

            if (phase == TouchPhase::Began)
            {
                const TouchEvent event
                {
                    m_nextId++, phase, x, y,
                };
                m_active.emplace_back(nativeId, event);
                m_events.push_back(event);
                return;
            }

            const auto contact = std::ranges::find(m_active, nativeId, &Contact::NativeId);
            if (contact == m_active.end())
            {
                // The OS can still deliver a move or release after suspension.
                return;
            }

            contact->Latest = TouchEvent
            {
                contact->Latest.Id, phase, x, y,
            };
            m_events.push_back(contact->Latest);
            if (phase == TouchPhase::Ended || phase == TouchPhase::Canceled)
            {
                m_active.erase(contact);
            }
        }

        void CancelTouches()
        {
            for (auto& contact : m_active)
            {
                contact.Latest.Phase = TouchPhase::Canceled;
                m_events.push_back(contact.Latest);
            }
            m_active.clear();
        }

        void Suspend()
        {
            m_previous.reset();
            CancelTouches();
        }

        void Reset() noexcept
        {
            m_previous.reset();
            m_active.clear();
            m_events.clear();
        }

        MobileFrame BeginFrame()
        {
            const auto now = Clock::now();
            const double delta = m_previous ? std::chrono::duration<double>(now - *m_previous).count() : 0;
            m_previous = now;
            return MobileFrame
            {
                .DeltaSeconds = delta,
                .Touches = m_events,
            };
        }

        void EndFrame() noexcept
        {
            m_events.clear();
        }

    private:
        std::optional<Clock::time_point> m_previous;
        std::vector<Contact> m_active;
        std::vector<TouchEvent> m_events;
        uint32_t m_nextId = 0;
    };
}
