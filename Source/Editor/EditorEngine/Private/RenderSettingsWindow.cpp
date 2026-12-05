#include "RenderSettingsWindow.h"
#include "Border.h"
#include "EditorText.h"
#include "Engine.h"
#include "VerticalBox.h"

#include <algorithm>

namespace libe
{
    namespace
    {
        constexpr std::array kOptions
        {
            u"No Shadow", u"Shadow Map", u"Ray-Traced x8", u"Ray-Traced x16 Upscaled", u"Ray-Traced x16",
            u"Ray-Traced Adaptive x16",
            u"No AO", u"SSAO", u"Ray-Traced x8", u"Ray-Traced x16 Upscaled", u"Ray-Traced x16",
            u"No Reflection", u"SSR", u"Ray-Traced",
            u"Off", u"SMAA 1x",
        };
        constexpr float kShadowRadiusStepDegrees = 0.25f;
        constexpr float kMaxShadowRadiusDegrees = 8.0f;
        constexpr std::size_t kAmbientStart = static_cast<std::size_t>(ShadowMethod::Adaptive16) + 1;
        constexpr std::size_t kReflectionStart = kAmbientStart + static_cast<std::size_t>(AmbientOcclusionMethod::RayTraced16) + 1;
        constexpr std::size_t kAntiAliasingStart = kReflectionStart + static_cast<std::size_t>(ReflectionMethod::RayTraced) + 1;
        constexpr std::size_t kTransparencyStart = kOptions.size() + 2;
    }

    RenderSettingsWindow::RenderSettingsWindow(Engine& engine, std::shared_ptr<FontFace> font)
        : m_engine(engine), m_options(MakeShared<ListView>(std::move(font)))
    {
        Refresh();
    }

    SharedRef<Widget> RenderSettingsWindow::CreateContent()
    {
        const auto content = MakeShared<VerticalBox>();
        content->SetSpacing(5);
        content->AddChild(CreateLabel(EditorText
        {
            .Value = TEXT("Session settings - Scene and Game View"),
        }));
        content->AddStretchChild(m_options, 1);
        content->AddChild(CreateLabel(EditorText
        {
            .Value = TEXT("Upscaled = half width/height.\nAdaptive uses D3D12 inline rays.\nOther ray paths use Upscaled.\nWithout rays: Shadow Map / SSAO / SSR."),
        }));
        const auto border = MakeShared<Border>();
        border->SetPadding(12, 12);
        border->AddChild(content);
        return border;
    }

    void RenderSettingsWindow::Refresh()
    {
        const auto& settings = m_engine.GetRenderSettings();
        std::vector<ListView::Row> rows;
        for (std::size_t index = 0; index < kOptions.size(); ++index)
        {
            const bool selected = index < kAmbientStart ? index == static_cast<std::size_t>(settings.Shadows) :
                index < kReflectionStart ? index - kAmbientStart == static_cast<std::size_t>(settings.AmbientOcclusion) :
                index < kAntiAliasingStart ? index - kReflectionStart == static_cast<std::size_t>(settings.Reflections) :
                index - kAntiAliasingStart == static_cast<std::size_t>(settings.SmaaEnabled);
            const auto category = index < kAmbientStart ? u"Shadow" : index < kReflectionStart ? u"AO" :
                index < kAntiAliasingStart ? u"Reflection" : u"Anti-aliasing";
            rows.push_back(ListView::Row
            {
                .Text = String::Format(u"{} | {} {}", category, selected ? u"[x]" : u"[ ]", kOptions[index]),
            });
        }
        rows.push_back(ListView::Row
        {
            .Text = String::Format(u"[-] Ray Shadow Radius: {:.2f}\u00b0", settings.RayShadowAngularRadiusDegrees),
        });
        rows.push_back(ListView::Row
        {
            .Text = TEXT("[+] Increase Ray Shadow Radius"),
        });
        const auto effective = m_engine.GetEffectiveTransparency();
        const bool rasterized = effective == TransparencyMethod::Rasterized;
        rows.push_back(ListView::Row
        {
            .Text = String::Format(u"Transparency | {} Rasterized{}", rasterized ? u"[x]" : u"[ ]",
                rasterized && settings.Transparency == TransparencyMethod::RayTraced ? u" (fallback)" : u""),
        });
        rows.push_back(ListView::Row
        {
            .Text = String::Format(u"Transparency | {} Ray Traced", rasterized ? u"[ ]" : u"[x]"),
        });
        m_options->SetRows(std::move(rows));
    }

    void RenderSettingsWindow::Click(float x, float y)
    {
        if (const auto row = m_options->HitTest(x, y))
        {
            const auto index = *row;
            auto settings = m_engine.GetRenderSettings();
            if (index < kAmbientStart)
            {
                settings.Shadows = static_cast<ShadowMethod>(index);
            }
            else if (index < kReflectionStart)
            {
                settings.AmbientOcclusion = static_cast<AmbientOcclusionMethod>(index - kAmbientStart);
            }
            else if (index < kAntiAliasingStart)
            {
                settings.Reflections = static_cast<ReflectionMethod>(index - kReflectionStart);
            }
            else if (index < kOptions.size())
            {
                settings.SmaaEnabled = index != kAntiAliasingStart;
            }
            else if (index < kTransparencyStart)
            {
                const float step = index == kOptions.size() ? -kShadowRadiusStepDegrees : kShadowRadiusStepDegrees;
                settings.RayShadowAngularRadiusDegrees = std::clamp(
                    settings.RayShadowAngularRadiusDegrees + step, 0.0f, kMaxShadowRadiusDegrees);
            }
            else
            {
                settings.Transparency = static_cast<TransparencyMethod>(index - kTransparencyStart);
            }
            m_engine.SetRenderSettings(settings);
            Refresh();
        }
    }

    bool RenderSettingsWindow::Scroll(float vertical) noexcept
    {
        return m_options->Scroll(vertical);
    }
}
