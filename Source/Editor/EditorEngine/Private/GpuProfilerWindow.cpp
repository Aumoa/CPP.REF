#include "GpuProfilerWindow.h"
#include "Border.h"
#include "EditorText.h"
#include "HorizontalBox.h"
#include "ScrollBox.h"
#include "VerticalBox.h"
#include <utility>

namespace libe
{
    GpuProfilerWindow::GpuProfilerWindow(std::shared_ptr<RhiGpuProfiler> profiler)
        : m_profiler(std::move(profiler))
    {
        check(m_profiler);
        for (auto& value : m_values)
        {
            value = CreateLabel(EditorText
            {
                .Value = String(u"--"),
            });
        }
        m_status = CreateLabel(EditorText
        {
            .Value = String(u"Waiting for GPU samples"),
        });
    }

    SharedRef<Widget> GpuProfilerWindow::CreateContent()
    {
        const auto content = MakeShared<VerticalBox>();
        content->SetSpacing(8);
        content->AddChild(CreateLabel(EditorText
        {
            .Value = String(u"Main window - all docked views"),
        }));
        constexpr std::array names
        {
            u"GBuffer", u"Shadow", u"AO", u"Reflection", u"Transparency", u"Scene composition",
            u"Tone Mapping", u"Anti-aliasing", u"Overlays / Slate",
            u"Shadow refinement", u"Vertex deformation", u"BLAS build / update", u"TLAS build",
            u"Ray surface copy", u"Total GPU",
            u"CPU encode", u"  Ray table build", u"  Ray table upload",
            u"CPU submit", u"CPU Present", u"CPU fence wait",
        };
        static_assert(names.size() == kGpuPassCount + kCpuPassCount);
        for (std::size_t index = 0; index < names.size(); ++index)
        {
            const auto row = MakeShared<HorizontalBox>();
            row->AddStretchChild(CreateLabel(EditorText
            {
                .Value = String(names[index]),
            }), 1);
            row->AddStretchChild(m_values[index].AsRef(), 1);
            content->AddChild(row);
        }
        content->AddChild(m_status.AsRef());
        content->AddChild(CreateLabel(EditorText
        {
            .Value = String(u"Total GPU is measured, not summed.\nIncludes AS/readback and GPU dependency stalls.\nNo CPU waits or detached views. Not display latency."),
        }));
        const auto border = MakeShared<Border>();
        border->SetPadding(12, 12);
        border->AddChild(content);

        const auto scroll = MakeShared<ScrollBox>();
        scroll->AddChild(border);
        return scroll;
    }

    GpuProfilerWindow::~GpuProfilerWindow() noexcept
    {
        if (m_isOpen)
        {
            m_profiler->SetEnabled(false);
        }
    }

    void GpuProfilerWindow::OnOpen()
    {
        m_isOpen = true;
        m_profiler->SetEnabled(true);
        m_nextRefresh = {};
        Refresh();
    }

    void GpuProfilerWindow::OnClose()
    {
        m_isOpen = false;
        m_profiler->SetEnabled(false);
    }

    void GpuProfilerWindow::Refresh()
    {
        const auto now = std::chrono::steady_clock::now();
        if (!m_isOpen || now < m_nextRefresh)
        {
            return;
        }
        m_nextRefresh = now + std::chrono::milliseconds(250);
        const auto timings = m_profiler->Read();
        for (std::size_t index = 0; index < m_values.size(); ++index)
        {
            const auto& time = index < kGpuPassCount ? timings.Milliseconds[index] :
                timings.CpuMilliseconds[index - kGpuPassCount];
            m_values[index]->SetText(time ? String::Format(u"{:.3f} ms", *time) : String(u"--"));
        }
        m_status->SetText(!timings.IsSupported ? String(u"Per-pass GPU counters are not supported.") :
            (timings.SampleNumber == 0 ? String(u"Waiting for GPU samples") :
                String::Format(u"Sample {} | -- = skipped or unavailable", timings.SampleNumber)));
    }
}
