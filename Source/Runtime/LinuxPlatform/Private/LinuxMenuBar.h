#pragma once

#include "PlatformApplication.h"
#include <exception>
#include <X11/Xlib.h>

namespace libe
{
    class LinuxMenuBar
    {
    public:
        LinuxMenuBar(Display* display, Window parent, std::span<const MenuBarItem> items,
            std::vector<PlatformEvent>& events);
        ~LinuxMenuBar() noexcept;

        LinuxMenuBar(const LinuxMenuBar&) = delete;
        LinuxMenuBar& operator=(const LinuxMenuBar&) = delete;

        uint32_t GetHeight() const noexcept;
        void Resize(int width) const noexcept;
        void SetEnabled(uint16_t command, bool enabled) const noexcept;
        void Poll();

    private:
        struct Entry
        {
            LinuxMenuBar* Owner;
            uint16_t Command;
            void* Widget;
        };

        static void Activate(void*, void* data) noexcept;

        Display* m_display;
        std::vector<PlatformEvent>& m_events;
        std::vector<Entry> m_entries;
        std::exception_ptr m_error;
        void* m_window = nullptr;
        Window m_child = 0;
        uint32_t m_height = 0;
    };
}
