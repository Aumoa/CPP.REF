#pragma once

#include "NativeGameApi.h"
#include "Panel.h"
#include "WeakPtr.h"
#include "PlatformEvent.h"
#include "Vector.h"
#include <optional>
#include "GameViewport.generated.h"

namespace libe
{
    LIBEENUM()
    enum class MouseLookMode : int32_t
    {
        Disabled,
        RightButtonDrag,
        ClickToCapture,
    };

    // One runtime UI tree shared by the editor game surface and the standalone screen.
#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(push)
#pragma warning(disable: 4251 4275)
#endif
    LIBECLASS()
    class LIBE_GAME_API GameViewport final : public Panel
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION()
        void AddWidgetAtOrder(const SharedRef<Widget>& widget, int zOrder);
        LIBEFUNCTION()
        void AddWidget(const SharedRef<Widget>& widget)
        {
            AddWidgetAtOrder(widget, 0);
        }
        LIBEFUNCTION()
        void RemoveWidget(const SharedRef<Widget>& widget);
        // Held logical keys delivered to gameplay after input routing.
        bool IsKeyDown(Key key) const noexcept;
        // Uppercase ASCII letters refer to logical gameplay keys.
        LIBEFUNCTION()
        bool IsLetterKeyDown(int letter) const noexcept;
        // An unhandled right press in the viewport can begin relative mouse look.
        LIBEFUNCTION(Property)
        void SetMouseLookEnabled(bool enabled) noexcept;
        // ClickToCapture locks on an unhandled left press and releases on Escape.
        LIBEFUNCTION(Property)
        void SetMouseLookMode(MouseLookMode mode) noexcept;
        // Return and clear motion accumulated since the last read, in logical pixels.
        LIBEFUNCTION()
        Vector2f ConsumeMouseLookDelta() noexcept;
        LIBEFUNCTION()
        float ConsumeMouseLookWheelDelta() noexcept;
        std::optional<MouseMoveEvent> GetMouseLookAnchor() const noexcept;
        std::optional<MouseMoveEvent> GetMouseLookCapturePoint() const noexcept;
        void SetGameplayKeyboard(const KeyboardState& keyboard) noexcept;
        void RouteGameplayKey(const KeyEvent& key, bool consumedByUi) noexcept;
        void ClearGameplayKeyboard() noexcept;
        void AppendViewportDraws(std::vector<SlateColorRect>& draws);
        void AppendViewportDraws(SlatePaintContext& context);
        // Ends active input when the output transform or clipping changes.
        void ArrangeViewport(const SlateGeometry& geometry, SlatePoint layoutOrigin = {});
        bool HasPendingViewportPaint() const noexcept;
        bool RouteInput(const PlatformEvent& event);
        void CancelInput();

    protected:
        virtual void ArrangeChildren(const SlateRect& bounds) noexcept override;

    private:
        void CancelMouseLook() noexcept;
        void CancelWidgetInput();

        struct Layer
        {
            WeakPtr<Widget> Content;
            int ZOrder;
        };
        std::vector<Layer> m_layers;
        std::size_t m_paintedChildCount = static_cast<std::size_t>(-1);
        WeakPtr<Widget> m_hover;
        WeakPtr<Widget> m_capture;
        MouseButton m_captureButton = MouseButton::Left;
        WeakPtr<Widget> m_focus;
        KeyboardState m_gameplayKeyboard;
        std::optional<MouseMoveEvent> m_pointerPosition;
        std::optional<MouseMoveEvent> m_mouseLookAnchor;
        Vector2f m_mouseLookDelta;
        float m_mouseLookWheelDelta = 0;
        MouseLookMode m_mouseLookMode = MouseLookMode::Disabled;
    };
#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(pop)
#endif
}
