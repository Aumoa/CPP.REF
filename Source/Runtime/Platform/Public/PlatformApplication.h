#pragma once

#include "PlatformEvent.h"
#include "PlatformDefines.h"
#include "WindowDesc.h"
#include "WindowSurface.h"
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace libe
{
    enum class MouseCursor
    {
        Arrow,
        ResizeHorizontal,
        ResizeVertical,
    };

    // Bottom-left of the active text field in client pixels.
    struct TextInputArea
    {
        int32_t X;
        int32_t Y;

        bool operator==(const TextInputArea&) const noexcept = default;
    };

    struct MenuBarItem
    {
        std::string_view Menu;
        std::string_view Label;
        uint16_t Command;
        bool IsEnabled;
    };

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

        void CloseWindow() noexcept;
        WindowSurface GetWindowSurface() const;
        bool HasWindow() const noexcept
        {
            return static_cast<bool>(m_state);
        }

#if PLATFORM_ANDROID
        // Android owns the window. Close it before returning from the destruction callback.
        void AttachWindow(uintptr_t windowHandle, void* assetManager);
#elif PLATFORM_IOS
        // Borrow a UIKit view until its window scene disconnects.
        void AttachWindow(uintptr_t viewHandle);
#else
        void OpenWindow(const WindowDesc& desc);
        void ActivateWindow() const noexcept;
        void SetMouseCursor(MouseCursor cursor) noexcept;
        // Hide the cursor and report relative motion. A client capture point keeps
        // the lock after button release and is where the cursor is restored.
        void SetMouseLook(bool enabled, std::optional<MouseMoveEvent> capturePoint = std::nullopt) noexcept;
        void SetTextInputArea(std::optional<TextInputArea> area) noexcept;
        // Items in a top-level menu are contiguous. Selection arrives as a MenuCommandEvent.
        void SetMenuBar(std::span<const MenuBarItem> items) const;
        void SetMenuItemEnabled(uint16_t command, bool enabled) const noexcept;
        // In-client space used by toolkits whose menu bar is inside the drawable.
        uint32_t GetMenuBarHeight() const noexcept;
        WindowGeometry GetWindowGeometry() const noexcept;
        std::optional<WindowPlacement> GetWindowPlacement() const noexcept;
        WindowPoint ToScreen(WindowPoint client) const noexcept;
        WindowPoint FromScreen(WindowPoint screen) const noexcept;
        // Shows a modal desktop save picker. Returns no path if the user cancels.
        std::optional<std::filesystem::path> ShowSaveFileDialog(const std::filesystem::path& suggestedPath) const;
        std::optional<std::filesystem::path> ShowBuildFolderDialog(const std::filesystem::path& initialFolder) const;
        // Native, non-activating feedback for a pointer drag, with no render surface.
        void ShowDragPreview(WindowPoint screen) const noexcept;
        void HideDragPreview() const noexcept;
        std::vector<PlatformEvent> TakeEvents();
        bool PollEvents();
        // Negative waits indefinitely. A timeout still pumps events and reports whether the window is open.
        bool WaitForEvents(int timeoutMs = -1);
        // Coalesced OS damage, independent of input focus and pointer routing.
        bool ConsumeRedrawRequest() noexcept;
#endif
#if PLATFORM_WINDOWS
        // Dispatch synchronous cross-thread calls without consuming queued input.
        static void DispatchSentWindowMessages() noexcept;
#endif

    private:
        struct State;
        std::unique_ptr<State> m_state;
    };
}
