#include "RenderSettingsWindow.h"
#include "Border.h"
#include "BuildConfig.h"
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
        constexpr std::size_t kOutlineStart = kTransparencyStart + 2;
#if LIBE_WITH_TOON_RENDERING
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
        constexpr std::size_t kToneMappingStart = kOutlineColorStart + std::size(kOutlineColors);
#else
        constexpr std::size_t kToneMappingStart = kOutlineStart;
#endif
        constexpr std::array kToneMappingMethods
        {
            u"Clamp", u"Neutral",
        };
        constexpr std::size_t kExposureModeStart = kToneMappingStart + kToneMappingMethods.size();
        constexpr std::array kExposureModes
        {
            u"Manual", u"Auto",
        };
        constexpr std::size_t kExposureStart = kExposureModeStart + kExposureModes.size();
        constexpr float kExposureStepStops = 0.25f;
        constexpr float kLensFlareIntensityStep = 0.1f;
        constexpr float kBloomIntensityStep = 0.1f;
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

#if LIBE_WITH_TOON_RENDERING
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
#endif
        const auto& toneMapping = settings.ToneMapping;
        for (std::size_t index = 0; index < kToneMappingMethods.size(); ++index)
        {
            rows.push_back(ListView::Row
            {
                .Text = String::Format(u"Tone Mapping | {} {}",
                    index == static_cast<std::size_t>(toneMapping.Method) ? u"[x]" : u"[ ]", kToneMappingMethods[index]),
            });
        }
        for (std::size_t index = 0; index < kExposureModes.size(); ++index)
        {
            rows.push_back(ListView::Row
            {
                .Text = String::Format(u"Exposure | {} {}",
                    index == static_cast<std::size_t>(toneMapping.Exposure) ? u"[x]" : u"[ ]", kExposureModes[index]),
            });
        }
        if (toneMapping.Exposure == ExposureMode::Manual)
        {
            rows.push_back(ListView::Row
            {
                .Text = String::Format(u"[-] Exposure: {:+.2f} stops", toneMapping.ExposureStops),
            });
            rows.push_back(ListView::Row
            {
                .Text = TEXT("[+] Increase Exposure"),
            });
        }
        const auto& lensFlare = settings.LensFlare;
        rows.push_back(ListView::Row
        {
            .Text = String::Format(u"Lens Flare | {} Enabled", lensFlare.Enabled ? u"[x]" : u"[ ]"),
        });
        rows.push_back(ListView::Row
        {
            .Text = String::Format(u"[-] Lens Flare Intensity: {:.1f}", lensFlare.Intensity),
        });
        rows.push_back(ListView::Row
        {
            .Text = TEXT("[+] Increase Lens Flare Intensity"),
        });
        const auto& bloom = settings.Bloom;
        rows.push_back(ListView::Row
        {
            .Text = String::Format(u"Bloom | {} Enabled", bloom.Enabled ? u"[x]" : u"[ ]"),
        });
        rows.push_back(ListView::Row
        {
            .Text = String::Format(u"[-] Bloom Intensity: {:.1f}", bloom.Intensity),
        });
        rows.push_back(ListView::Row
        {
            .Text = TEXT("[+] Increase Bloom Intensity"),
        });
        m_options->SetRows(std::move(rows));
    }

    void RenderSettingsWindow::Click(float x, float y)
    {
        if (const auto row = m_options->HitTest(x, y))
        {
            const auto index = *row;
            auto settings = m_engine.GetRenderSettings();
            const auto lensFlareStart = kExposureStart + (settings.ToneMapping.Exposure == ExposureMode::Manual ? 2 : 0);
            const auto bloomStart = lensFlareStart + 3;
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
            else if (index < kOutlineStart)
            {
                settings.Transparency = static_cast<TransparencyMethod>(index - kTransparencyStart);
            }
#if LIBE_WITH_TOON_RENDERING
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
            else if (index < kToneMappingStart)
            {
                settings.ToonOutline.ColorSrgb = kOutlineColors[index - kOutlineColorStart].Srgb;
            }
#endif
            else if (index < kExposureModeStart)
            {
                settings.ToneMapping.Method = static_cast<ToneMappingMethod>(index - kToneMappingStart);
            }
            else if (index < kExposureStart)
            {
                settings.ToneMapping.Exposure = static_cast<ExposureMode>(index - kExposureModeStart);
            }
            else if (index < lensFlareStart)
            {
                const float step = index == kExposureStart ? -kExposureStepStops : kExposureStepStops;
                settings.ToneMapping.ExposureStops = std::clamp(settings.ToneMapping.ExposureStops + step,
                    ToneMappingSettings::kMinExposureStops, ToneMappingSettings::kMaxExposureStops);
            }
            else if (index == lensFlareStart)
            {
                settings.LensFlare.Enabled = !settings.LensFlare.Enabled;
            }
            else if (index < bloomStart)
            {
                const float step = index == lensFlareStart + 1 ? -kLensFlareIntensityStep : kLensFlareIntensityStep;
                settings.LensFlare.Intensity = std::clamp(settings.LensFlare.Intensity + step,
                    0.0f, LensFlareSettings::kMaxIntensity);
            }
            else if (index == bloomStart)
            {
                settings.Bloom.Enabled = !settings.Bloom.Enabled;
            }
            else
            {
                const float step = index == bloomStart + 1 ? -kBloomIntensityStep : kBloomIntensityStep;
                settings.Bloom.Intensity = std::clamp(settings.Bloom.Intensity + step,
                    0.0f, BloomSettings::kMaxIntensity);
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
