#include "PlatformApplication.h"
#import <UIKit/UIKit.h>
#include <cmath>
#include <stdexcept>

namespace libe
{
    struct PlatformApplication::State
    {
        UIView* View;
    };

    PlatformApplication::PlatformApplication() noexcept = default;
    PlatformApplication::~PlatformApplication() noexcept = default;

    void PlatformApplication::AttachWindow(uintptr_t viewHandle)
    {
        if (HasWindow() || !viewHandle)
        {
            throw std::logic_error("Attaching a UIKit view requires a nonempty handle and an empty window slot.");
        }
        m_state = std::make_unique<State>(reinterpret_cast<UIView*>(viewHandle));
    }

    void PlatformApplication::CloseWindow() noexcept
    {
        m_state.reset();
    }

    WindowSurface PlatformApplication::GetWindowSurface() const
    {
        if (!HasWindow())
        {
            throw std::logic_error("No UIKit view is attached.");
        }

        UIView* view = m_state->View;
        // A plain UIView hosting a Metal sublayer may keep contentScaleFactor at 1.
        const auto scale = view.traitCollection.displayScale;
        const auto size = view.window && !view.window.hidden ? view.bounds.size : CGSizeZero;
        return WindowSurface
        {
            .System = WindowSystem::UIKit,
            .WindowHandle = reinterpret_cast<uintptr_t>(view),
            .Width = static_cast<uint32_t>(std::lround(size.width * scale)),
            .Height = static_cast<uint32_t>(std::lround(size.height * scale)),
            .DpiScale = static_cast<float>(scale),
        };
    }
}
