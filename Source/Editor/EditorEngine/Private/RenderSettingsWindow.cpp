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
            u"No AO", u"SSAO", u"Ray-Traced x8", u"Ray-Traced x16 Upscaled", u"Ray-Traced x16",
            u"No Reflection", u"SSR", u"Ray-Traced",
            u"Off", u"SMAA 1x",
        };
        constexpr float kShadowRadiusStepDegrees = 0.25f;
        constexpr float kMaxShadowRadiusDegrees = 8.0f;
        constexpr std::size_t kTransparencyStart = kOptions.size() + 2;
        constexpr std::size_t kOutlineStart = kTransparencyStart + 2;
        constexpr std::array kOutlineMethods
        {
            u"Off", u"Legacy", u"G-buffer",
        };
        constexpr std::size_t kOutlineWidthModeStart = kOutlineStart + kOutlineMethods.size();
        constexpr std::array kOutlineWidthModes
        {
            u"Fixed Width", u"Scale by Screen Size",
        };
        constexpr std::size_t kOutlineWidthStart = kOutlineWidthModeStart + kOutlineWidthModes.size();
        constexpr std::size_t kOutlineColorStart = kOutlineWidthStart + 2;

        struct OutlineColor
        {
            const char16_t* Name;
            uint32_t Srgb;
        };

        constexpr OutlineColor kOutlineColors[]
        {
            {
                u"Black", 0x000000u,
            },
            {
                u"Charcoal", ToonOutlineSettings{}.ColorSrgb,
            },
            {
                u"Warm brown", 0x482931u,
            },
            {
                u"Indigo", 0x283A62u,
            },
        };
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
            .Value = TEXT("Upscaled = half width/height.\nWithout ray support: Shadow Map / SSAO / SSR."),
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
            const bool selected = index < 5 ? index == static_cast<std::size_t>(settings.Shadows) :
                index < 10 ? index - 5 == static_cast<std::size_t>(settings.AmbientOcclusion) :
                index < 13 ? index - 10 == static_cast<std::size_t>(settings.Reflections) :
                index - 13 == static_cast<std::size_t>(settings.SmaaEnabled);
            rows.push_back(ListView::Row
            {
                .Text = String::Format(u"{} | {} {}", index < 5 ? u"Shadow" : index < 10 ? u"AO" : index < 13 ? u"Reflection" : u"Anti-aliasing",
                    selected ? u"[x]" : u"[ ]", kOptions[index]),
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

        const auto& outline = settings.ToonOutline;
        for (std::size_t index = 0; index < kOutlineMethods.size(); ++index)
        {
            rows.push_back(ListView::Row
            {
                .Text = String::Format(u"Toon Outline | {} {}",
                    index == static_cast<std::size_t>(outline.Method) ? u"[x]" : u"[ ]", kOutlineMethods[index]),
            });
        }
        for (std::size_t index = 0; index < kOutlineWidthModes.size(); ++index)
        {
            rows.push_back(ListView::Row
            {
                .Text = String::Format(u"G-buffer | {} {}",
                    index == static_cast<std::size_t>(outline.WidthMode) ? u"[x]" : u"[ ]",
                    kOutlineWidthModes[index]),
            });
        }
        rows.push_back(ListView::Row
        {
            .Text = String::Format(u"[-] G-buffer Max Outline Width: {:.1f} px", outline.WidthHalfPixels * 0.5f),
        });
        rows.push_back(ListView::Row
        {
            .Text = TEXT("[+] Increase G-buffer Outline Width"),
        });
        for (const auto& color : kOutlineColors)
        {
            rows.push_back(ListView::Row
            {
                .Text = String::Format(u"G-buffer Outline Color | {} {}",
                    color.Srgb == outline.ColorSrgb ? u"[x]" : u"[ ]", color.Name),
            });
        }
        m_options->SetRows(std::move(rows));
    }

    void RenderSettingsWindow::Click(float x, float y)
    {
        if (const auto row = m_options->HitTest(x, y))
        {
            const auto index = *row;
            auto settings = m_engine.GetRenderSettings();
            if (index < 5)
            {
                settings.Shadows = static_cast<ShadowMethod>(index);
            }
            else if (index < 10)
            {
                settings.AmbientOcclusion = static_cast<AmbientOcclusionMethod>(index - 5);
            }
            else if (index < 13)
            {
                settings.Reflections = static_cast<ReflectionMethod>(index - 10);
            }
            else if (index < kOptions.size())
            {
                settings.SmaaEnabled = index == 14;
            }
            else if (index < kTransparencyStart)
            {
                const float step = index == kOptions.size() ? -kShadowRadiusStepDegrees : kShadowRadiusStepDegrees;
                settings.RayShadowAngularRadiusDegrees = std::clamp(
                    settings.RayShadowAngularRadiusDegrees + step, 0.0f, kMaxShadowRadiusDegrees);
            }
            else if (index < kOutlineStart)
            {
                settings.Transparency = static_cast<TransparencyMethod>(index - kTransparencyStart);
            }
            else if (index < kOutlineWidthModeStart)
            {
                settings.ToonOutline.Method = static_cast<ToonOutlineMethod>(index - kOutlineStart);
            }
            else if (index < kOutlineWidthStart)
            {
                settings.ToonOutline.WidthMode = static_cast<ToonOutlineWidthMode>(index - kOutlineWidthModeStart);
            }
            else if (index < kOutlineColorStart)
            {
                const auto width = static_cast<int>(settings.ToonOutline.WidthHalfPixels);
                const int step = index == kOutlineWidthStart ? -1 : 1;
                settings.ToonOutline.WidthHalfPixels = static_cast<uint32_t>(std::clamp(width + step,
                    static_cast<int>(ToonOutlineSettings::kMinWidthHalfPixels),
                    static_cast<int>(ToonOutlineSettings::kMaxWidthHalfPixels)));
            }
            else
            {
                settings.ToonOutline.ColorSrgb = kOutlineColors[index - kOutlineColorStart].Srgb;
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
