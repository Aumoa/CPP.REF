#pragma once

#include "EditorWindow.h"
#include "RhiGpuProfiler.h"
#include <chrono>
#include "GpuProfilerWindow.generated.h"

namespace libe
{
    LIBECLASS()
    class GpuProfilerWindow final : public EditorWindow
    {
        GENERATED_BODY()

    public:
        explicit GpuProfilerWindow(std::shared_ptr<RhiGpuProfiler> profiler);
        SharedRef<Widget> CreateContent();
        virtual ~GpuProfilerWindow() noexcept override;
        virtual void OnOpen() override;
        virtual void OnClose() override;
        void Refresh();

    private:
        std::shared_ptr<RhiGpuProfiler> m_profiler;
        std::array<SharedPtr<TextBlock>, kGpuPassCount + kCpuPassCount> m_values;
        SharedPtr<TextBlock> m_status;
        std::chrono::steady_clock::time_point m_nextRefresh{};
        bool m_isOpen = false;
    };
}
