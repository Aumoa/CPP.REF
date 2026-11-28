#pragma once

#include "RhiFrame.h"

namespace libe
{
    // Device-backed color and depth attachments with synchronous readback.
    class RhiOffscreenTarget final : public RhiFrame
    {
    public:
        RhiOffscreenTarget() noexcept;
        ~RhiOffscreenTarget() noexcept;

        void Initialize(RhiDevice& device);
        using RhiFrame::BeginFrame;
        using RhiFrame::CancelFrame;
        // Submits the recorded frame and returns tightly packed top-down sRGB RGBA8 pixels.
        std::vector<uint8_t> ReadPixels();
        void Shutdown() noexcept;

    private:
        struct State;
        std::unique_ptr<State> m_state;
    };
}
