#pragma once

#include "Panel.h"
#include "WeakPtr.h"
#include "PlatformEvent.h"
#include "GameViewport.generated.h"

namespace libe
{
    // One runtime UI tree shared by the editor game surface and the standalone screen.
    LIBECLASS()
    class GameViewport final : public Panel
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
        // Uppercase ASCII letters refer to logical gameplay keys.
        LIBEFUNCTION()
        bool IsLetterKeyDown(int letter) const noexcept;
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
    };
}
