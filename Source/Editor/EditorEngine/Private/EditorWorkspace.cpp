#include "EditorWorkspace.h"
#include "CameraComponent.h"
#include "Engine.h"
#include "Splitter.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace libe
{
    namespace
    {
        constexpr std::array<float, 4> kHandleColor
        {
            0.18f, 0.18f, 0.18f, 1,
        };
        constexpr std::array<float, 4> kActiveHandleColor
        {
            0.15f, 0.42f, 0.72f, 1,
        };

        RhiViewport ToPixels(const SlateRect& bounds) noexcept
        {
            const auto left = static_cast<uint32_t>(std::lround(bounds.X));
            const auto top = static_cast<uint32_t>(std::lround(bounds.Y));
            const auto right = static_cast<uint32_t>(std::lround(bounds.X + bounds.Width));
            const auto bottom = static_cast<uint32_t>(std::lround(bounds.Y + bounds.Height));
            return RhiViewport
            {
                left, top, right - left, bottom - top,
            };
        }

        void Fill(std::vector<SlateColorRect>& draws, const RhiViewport& bounds, const std::array<float, 4>& color)
        {
            if (!bounds.IsEmpty())
            {
                draws.push_back(SlateColorRect
                {
                    .X = bounds.X,
                    .Y = bounds.Y,
                    .Width = bounds.Width,
                    .Height = bounds.Height,
                    .Color = color,
                });
            }
        }

        void AppendClipped(std::vector<SlateColorRect>& draws, const SlateColorRect& draw, const RhiViewport& clip)
        {
            const auto left = std::max(draw.X, clip.X);
            const auto top = std::max(draw.Y, clip.Y);
            const auto right = std::min(draw.X + draw.Width, clip.X + clip.Width);
            const auto bottom = std::min(draw.Y + draw.Height, clip.Y + clip.Height);
            if (left >= right || top >= bottom)
            {
                return;
            }

            const auto& uv = draw.SourceBounds;
            auto cropped = draw;
            cropped.X = left;
            cropped.Y = top;
            cropped.Width = right - left;
            cropped.Height = bottom - top;
            cropped.SourceBounds =
            {
                std::lerp(uv[0], uv[2], static_cast<float>(left - draw.X) / draw.Width),
                std::lerp(uv[1], uv[3], static_cast<float>(top - draw.Y) / draw.Height),
                std::lerp(uv[0], uv[2], static_cast<float>(right - draw.X) / draw.Width),
                std::lerp(uv[1], uv[3], static_cast<float>(bottom - draw.Y) / draw.Height),
            };
            draws.push_back(std::move(cropped));
        }

        void PrepareTree(Widget& widget, const Engine& engine)
        {
            if (auto* region = dynamic_cast<EditorRegion*>(&widget))
            {
                region->Prepare(engine);
            }
            if (auto* panel = dynamic_cast<Panel*>(&widget))
            {
                for (std::size_t index = 0; index < panel->GetChildCount(); ++index)
                {
                    PrepareTree(*panel->GetChild(index), engine);
                }
            }
        }

        Splitter* BeginSplitterDrag(Widget& widget, float x, float y) noexcept
        {
            if (!widget.GetBounds().Contains(x, y))
            {
                return nullptr;
            }

            if (auto* panel = dynamic_cast<Panel*>(&widget))
            {
                for (auto index = panel->GetChildCount(); index > 0; --index)
                {
                    if (auto* captured = BeginSplitterDrag(*panel->GetChild(index - 1), x, y))
                    {
                        return captured;
                    }
                }
                if (auto* splitter = dynamic_cast<Splitter*>(panel); splitter && splitter->BeginDrag(x, y))
                {
                    return splitter;
                }
            }

            return nullptr;
        }

        class WorkspaceOverlay final : public EngineOverlay
        {
        public:
            WorkspaceOverlay(const SharedRef<Widget>& root, const SharedRef<EditorRegion>& viewport)
                : m_root(root)
                , m_viewport(viewport)
            {
            }

            virtual ~WorkspaceOverlay() override
            {
                m_root.Destroy();
            }

            void Prepare(const Engine& engine)
            {
                PrepareTree(*m_root, engine);
                m_root->Measure();
            }

            virtual void Arrange(uint32_t width, uint32_t height) noexcept override
            {
                const SlateRect bounds
                {
                    .Width = static_cast<float>(width),
                    .Height = static_cast<float>(height),
                };
                if (m_root.Get() != nullptr && m_root->GetBounds() != bounds)
                {
                    FinishDrag(true);
                    m_root->Arrange(bounds);
                    m_paintDirty = true;
                }
            }

            virtual InputCapture HandleInput(std::span<const PlatformEvent> events) noexcept override
            {
                InputCapture capture
                {
                    .Mouse = !m_captured.IsExpired(),
                };
                for (const auto& event : events)
                {
                    if (const auto* button = std::get_if<MouseButtonEvent>(&event); button && button->Button == MouseButton::Left)
                    {
                        if (!button->IsDown)
                        {
                            FinishDrag(false);
                        }
                        else if (m_captured.IsExpired() && m_root)
                        {
                            if (auto* splitter = BeginSplitterDrag(*m_root, static_cast<float>(button->X),
                                static_cast<float>(button->Y)))
                            {
                                m_captured = splitter->AsRef().AsPtr();
                                capture.Mouse = true;
                                m_paintDirty = true;
                            }
                        }
                    }
                    else if (const auto* move = std::get_if<MouseMoveEvent>(&event))
                    {
                        if (auto splitter = m_captured.Lock())
                        {
                            m_paintDirty |= splitter->DragTo(static_cast<float>(move->X), static_cast<float>(move->Y));
                        }
                    }
                    else if (const auto* focus = std::get_if<FocusEvent>(&event); focus && !focus->IsFocused)
                    {
                        FinishDrag(true);
                    }
                    else if (const auto* key = std::get_if<KeyEvent>(&event); key && key->KeyCode == Key::Escape &&
                        key->IsDown && !m_captured.IsExpired())
                    {
                        FinishDrag(true);
                        capture.Keyboard = true;
                    }
                }

                return capture;
            }

            virtual RhiViewport GetSceneViewport() const noexcept override
            {
                if (auto viewport = m_viewport.Lock())
                {
                    return ToPixels(viewport->GetBounds());
                }

                return {};
            }

            virtual std::span<const SlateColorRect> Paint() override
            {
                if (m_paintDirty)
                {
                    m_draws.clear();
                    if (m_root)
                    {
                        const auto captured = m_captured.Lock();
                        PaintTree(*m_root, captured.Get());
                    }

                    m_paintDirty = false;
                }

                return m_draws;
            }

        private:
            void FinishDrag(bool cancel) noexcept
            {
                if (auto splitter = m_captured.Lock())
                {
                    if (cancel)
                    {
                        splitter->CancelDrag();
                    }
                    else
                    {
                        splitter->EndDrag();
                    }

                    m_captured.Reset();
                    m_paintDirty = true;
                }
            }

            void PaintTree(const Widget& widget, const Splitter* captured)
            {
                if (const auto* region = dynamic_cast<const EditorRegion*>(&widget))
                {
                    region->Paint(m_draws);
                }
                if (const auto* panel = dynamic_cast<const Panel*>(&widget))
                {
                    for (std::size_t index = 0; index < panel->GetChildCount(); ++index)
                    {
                        PaintTree(*panel->GetChild(index), captured);
                    }
                    if (const auto* splitter = dynamic_cast<const Splitter*>(panel))
                    {
                        Fill(m_draws, ToPixels(splitter->GetHandleBounds()),
                            splitter == captured ? kActiveHandleColor : kHandleColor);
                    }
                }
            }

            SharedPtr<Widget> m_root;
            WeakPtr<EditorRegion> m_viewport;
            WeakPtr<Splitter> m_captured;
            std::vector<SlateColorRect> m_draws;
            bool m_paintDirty = true;
        };

        // The owner-thread Script entry completes before Launch initializes Engine.
        std::unique_ptr<WorkspaceOverlay> s_pendingWorkspace;
    }

    void EditorRegion::Configure(int kind, float desiredHeight)
    {
        if (kind < static_cast<int>(Kind::Toolbar) || kind > static_cast<int>(Kind::Details) ||
            !std::isfinite(desiredHeight) || desiredHeight < 0)
        {
            throw std::invalid_argument("Invalid editor region kind or height.");
        }

        m_kind = static_cast<Kind>(kind);
        m_desiredHeight = desiredHeight;
    }

    bool EditorRegion::IsViewport() const noexcept
    {
        return m_kind == Kind::Viewport;
    }

    SlateSize EditorRegion::MeasureContent() noexcept
    {
        return SlateSize
        {
            .Height = m_desiredHeight,
        };
    }

    void EditorRegion::Prepare(const Engine& engine)
    {
        String label;
        switch (m_kind)
        {
        case Kind::Toolbar:
            label = String(u"libeEngine  /  Editor");
            break;
        case Kind::Scene:
        {
            std::u16string rows(u"Scene\n");
            std::size_t index = 0;
            engine.GetScene()->ForEachActor([&](const Actor& actor)
            {
                rows.append(String::Format(u"\n{} {}", actor.GetComponent<CameraComponent>() ? u"Camera" : u"Actor",
                    ++index).View());
            });
            label = String(rows);
            break;
        }
        case Kind::Details:
            label = String(u"Details\n\nNo Actor selected");
            break;
        case Kind::Viewport:
            return;
        }

        const std::array<float, 4> textColor
        {
            0.78f, 0.82f, 0.88f, 1,
        };
        m_label = MakeShared<TextBlock>(label, engine.GetUiFont(), 16.0f, textColor);
    }

    void EditorRegion::Paint(std::vector<SlateColorRect>& draws) const
    {
        if (IsViewport())
        {
            return;
        }

        const auto bounds = ToPixels(GetBounds());
        const float level = m_kind == Kind::Toolbar ? 0.057f : 0.027f;
        Fill(draws, bounds, std::array<float, 4>
        {
            level, level, level * 1.18f, 1,
        });

        constexpr int32_t kInset = 12;
        if (m_label && bounds.Width > kInset && bounds.Height > kInset)
        {
            for (const auto& glyph : m_label->Paint(static_cast<int32_t>(bounds.X) + kInset,
                static_cast<int32_t>(bounds.Y) + kInset))
            {
                AppendClipped(draws, glyph, bounds);
            }
        }
    }

    void EditorWorkspace::Install(const SharedRef<Widget>& root, const SharedRef<EditorRegion>& viewport)
    {
        auto* ancestor = static_cast<const Widget*>(viewport.Get());
        while (ancestor != nullptr && ancestor != root.Get())
        {
            ancestor = ancestor->GetParent();
        }
        if (ancestor == nullptr || root->GetParent() != nullptr || !viewport->IsViewport() || s_pendingWorkspace)
        {
            throw std::logic_error("The editor requires one detached layout containing its viewport.");
        }

        s_pendingWorkspace = std::make_unique<WorkspaceOverlay>(root, viewport);
    }

    void ConfigureEditorWorkspace(Engine& engine)
    {
        auto workspace = std::move(s_pendingWorkspace);
        if (!workspace)
        {
            throw std::logic_error("The editor Script entry did not install its workspace.");
        }

        workspace->Prepare(engine);
        engine.SetOverlay(std::move(workspace));
    }
}
