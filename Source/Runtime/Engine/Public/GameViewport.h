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
        void AppendViewportDraws(std::vector<SlateColorRect>& draws);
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
        WeakPtr<Widget> m_capture;
        WeakPtr<Widget> m_focus;
    };
}
