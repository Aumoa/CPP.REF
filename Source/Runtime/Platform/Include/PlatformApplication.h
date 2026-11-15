#pragma once

#include <KeyboardState.h>
#include <WindowDesc.h>
#include <WindowSurface.h>
#include <memory>

namespace libe
{
    // Main-thread-only single-window bootstrap. The selected backend supplies these symbols.
    // No virtual dispatch; opaque state is allocated once when the window is created.
    class PlatformApplication final
    {
    public:
        PlatformApplication() noexcept;
        ~PlatformApplication() noexcept;

        PlatformApplication(const PlatformApplication&) = delete;
        PlatformApplication& operator=(const PlatformApplication&) = delete;
        PlatformApplication(PlatformApplication&&) = delete;
        PlatformApplication& operator=(PlatformApplication&&) = delete;

        void OpenWindow(const WindowDesc& desc);
        void CloseWindow() noexcept;
        WindowSurface GetWindowSurface() const;
        const KeyboardState& GetKeyboardState() const;
        bool PollEvents();
        bool WaitForEvents();

    private:
        struct State;
        std::unique_ptr<State> m_state;
    };
}
