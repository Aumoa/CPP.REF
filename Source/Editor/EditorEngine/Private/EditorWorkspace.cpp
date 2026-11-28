#include "EditorWorkspace.h"
#include "CameraComponent.h"
#include "Engine.h"
#include "PropertiesEditor.h"
#include "Splitter.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <numbers>

namespace libe
{
    namespace
    {
        constexpr uint32_t kInset = 12;
        constexpr uint32_t kTabBarHeight = 30;
        constexpr uint32_t kFirstRowTop = 8;
        constexpr uint32_t kRowHeight = 22;
        constexpr std::array<char16_t, 3> kAxes
        {
            u'X', u'Y', u'Z',
        };
        constexpr std::array<float, 4> kTextColor
        {
            0.78f, 0.82f, 0.88f, 1,
        };
        constexpr std::array<float, 4> kRowHighlight
        {
            0.045f, 0.13f, 0.24f, 1,
        };
        constexpr std::array<float, 4> kTabBarColor
        {
            0.018f, 0.020f, 0.027f, 1,
        };
        constexpr std::array<float, 4> kTabColor
        {
            0.067f, 0.076f, 0.095f, 1,
        };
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

        void PaintLabel(std::vector<SlateColorRect>& draws, const TextBlock& text,
            const RhiViewport& clip, uint32_t y)
        {
            for (const auto& glyph : text.Paint(static_cast<int32_t>(clip.X + kInset), static_cast<int32_t>(y)))
            {
                AppendClipped(draws, glyph, clip);
            }
        }

        // Local Euler angles in X, Y, Z order (qZ * qY * qX). At gimbal lock, keep Z at zero.
        Vector3f GetRotationDegrees(const Quaternionf& rotation) noexcept
        {
            const double x = rotation.Imaginary[0];
            const double y = rotation.Imaginary[1];
            const double z = rotation.Imaginary[2];
            const double w = rotation.W;
            const auto norm = x * x + y * y + z * z + w * w;
            const auto cosineY = std::hypot(norm - 2 * (y * y + z * z), 2 * (x * y + w * z));
            const auto angleY = std::atan2(2 * (w * y - x * z), cosineY);
            constexpr double kToDegrees = 180 / std::numbers::pi;
            if (cosineY <= 1e-6 * norm)
            {
                return Vector3f(static_cast<float>(std::remainder(2 * std::atan2(x, w) * kToDegrees, 360.0)),
                    static_cast<float>(angleY * kToDegrees), 0);
            }

            const auto angleX = std::atan2(2 * (w * x + y * z), norm - 2 * (x * x + y * y));
            const auto angleZ = std::atan2(2 * (w * z + x * y), norm - 2 * (y * y + z * z));
            return Vector3f(static_cast<float>(angleX * kToDegrees), static_cast<float>(angleY * kToDegrees),
                static_cast<float>(angleZ * kToDegrees));
        }

        Quaternionf MakeRotation(const Vector3f& degrees) noexcept
        {
            constexpr double kToHalfRadians = std::numbers::pi / 360;
            const auto x = std::remainder(static_cast<double>(degrees[0]), 360.0) * kToHalfRadians;
            const auto y = std::remainder(static_cast<double>(degrees[1]), 360.0) * kToHalfRadians;
            const auto z = std::remainder(static_cast<double>(degrees[2]), 360.0) * kToHalfRadians;
            return Quaternionf(0, 0, static_cast<float>(std::sin(z)), static_cast<float>(std::cos(z))) *
                Quaternionf(0, static_cast<float>(std::sin(y)), 0, static_cast<float>(std::cos(y))) *
                Quaternionf(static_cast<float>(std::sin(x)), 0, 0, static_cast<float>(std::cos(x)));
        }

        bool HitsDockTab(Widget& widget, float x, float y) noexcept
        {
            if (!widget.GetBounds().Contains(x, y))
            {
                return false;
            }

            if (const auto* dock = dynamic_cast<const EditorDockWindow*>(&widget); dock && dock->HitsTabBar(x, y))
            {
                return true;
            }

            if (auto* panel = dynamic_cast<Panel*>(&widget))
            {
                for (std::size_t index = 0; index < panel->GetChildCount(); ++index)
                {
                    if (HitsDockTab(*panel->GetChild(index), x, y))
                    {
                        return true;
                    }
                }
            }

            return false;
        }

        void PrepareTree(Widget& widget, const Engine& engine)
        {
            if (auto* region = dynamic_cast<EditorRegion*>(&widget))
            {
                region->Prepare(engine);
            }
            else if (auto* dock = dynamic_cast<EditorDockWindow*>(&widget))
            {
                dock->Prepare(engine);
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
            WorkspaceOverlay(const SharedRef<Widget>& root, const SharedRef<EditorRegion>& scene,
                const SharedRef<EditorRegion>& viewport, const SharedRef<EditorRegion>& properties)
                : m_root(root)
                , m_sceneRegion(scene)
                , m_viewport(viewport)
                , m_properties(properties)
            {
            }

            virtual ~WorkspaceOverlay() override
            {
                m_root.Destroy();
            }

            void Prepare(Engine& engine)
            {
                PrepareTree(*m_root, engine);
                m_root->Measure();
                m_propertiesEditor.AddHeading(String(u"No Actor selected"));

                const auto sceneRegion = m_sceneRegion.Lock();
                engine.GetScene()->ForEachActor([&](Actor& actor)
                {
                    const auto row = m_actors.size();
                    sceneRegion->SetRow(row, String::Format(u"{} {}", actor.GetComponent<CameraComponent>()
                        ? u"Camera" : u"Actor", row + 1));
                    m_actors.emplace_back(actor.AsRef());
                });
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

            virtual InputCapture HandleInput(std::span<const PlatformEvent> events) override
            {
                InputCapture capture
                {
                    .Keyboard = m_propertiesEditor.GetEditedRow().has_value(),
                    .Mouse = m_editorClick || !m_captured.IsExpired(),
                };
                for (const auto& event : events)
                {
                    if (const auto* button = std::get_if<MouseButtonEvent>(&event); button && button->Button == MouseButton::Left)
                    {
                        if (!button->IsDown)
                        {
                            FinishDrag(false);
                            m_editorClick = false;
                        }
                        else if (m_captured.IsExpired() && m_root)
                        {
                            const auto x = static_cast<float>(button->X);
                            const auto y = static_cast<float>(button->Y);
                            m_propertiesEditor.FinishEdit(false);
                            if (auto* splitter = BeginSplitterDrag(*m_root, x, y))
                            {
                                m_captured = splitter->AsRef().AsPtr();
                                capture.Mouse = true;
                                m_paintDirty = true;
                            }
                            else if (HitsDockTab(*m_root, x, y) || ClickRegion(x, y))
                            {
                                m_editorClick = true;
                                capture.Mouse = true;
                                capture.Keyboard |= m_propertiesEditor.GetEditedRow().has_value();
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
                        m_propertiesEditor.FinishEdit(false);
                        m_editorClick = false;
                    }
                    else if (const auto* key = std::get_if<KeyEvent>(&event); key && key->IsDown)
                    {
                        if (m_propertiesEditor.GetEditedRow())
                        {
                            m_propertiesEditor.HandleKey(key->KeyCode);
                        }
                        else if (key->KeyCode == Key::Escape && !m_captured.IsExpired())
                        {
                            FinishDrag(true);
                            capture.Keyboard = true;
                        }
                    }
                    else if (const auto* text = std::get_if<TextInputEvent>(&event); text && m_propertiesEditor.GetEditedRow())
                    {
                        m_propertiesEditor.HandleText(text->CodePoint);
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
                RefreshProperties();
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
            struct RotationFields
            {
                Quaternionf Rotation;
                Vector3f Degrees;
            };

            SharedPtr<Actor> GetSelectedActor() const noexcept
            {
                return m_selected ? m_actors[*m_selected].Lock() : SharedPtr<Actor>();
            }

            void SelectActor(std::optional<std::size_t> row)
            {
                m_selected = row;
                m_displayedTransform.reset();
                m_rotationFields.reset();
                m_propertiesEditor.Clear();
                if (auto properties = m_properties.Lock())
                {
                    properties->ClearRows();
                }

                if (!row)
                {
                    m_propertiesEditor.AddHeading(String(u"No Actor selected"));
                    return;
                }

                AddVectorFields(String(u"Position"), &Transformf::Position);
                m_propertiesEditor.AddHeading(String(u"Rotation (degrees)"));
                for (std::size_t axis = 0; axis < kAxes.size(); ++axis)
                {
                    m_propertiesEditor.AddNumber(String(kAxes[axis]),
                        [this, axis]
                        {
                            return ReadRotation().Degrees[axis];
                        },
                        [this, axis](float value)
                        {
                            auto angles = ReadRotation().Degrees;
                            angles[axis] = value;
                            WriteRotation(RotationFields
                            {
                                .Rotation = MakeRotation(angles),
                                .Degrees = angles,
                            });
                        },
                        [this]() -> PropertiesEditor::Restore
                        {
                            const auto original = ReadRotation();
                            return [this, original]
                            {
                                WriteRotation(original);
                            };
                        });
                }
                AddVectorFields(String(u"Scale"), &Transformf::Scale);
            }

            void AddVectorFields(String label, Vector3f Transformf::* member)
            {
                m_propertiesEditor.AddHeading(std::move(label));
                for (std::size_t axis = 0; axis < kAxes.size(); ++axis)
                {
                    m_propertiesEditor.AddNumber(String(kAxes[axis]),
                        [this, member, axis]
                        {
                            if (auto actor = GetSelectedActor())
                            {
                                return (actor->GetTransform().*member)[axis];
                            }
                            return 0.0f;
                        },
                        [this, member, axis](float value)
                        {
                            if (auto actor = GetSelectedActor())
                            {
                                (actor->GetTransform().*member)[axis] = value;
                            }
                        });
                }
            }

            RotationFields ReadRotation() noexcept
            {
                const auto actor = GetSelectedActor();
                const auto rotation = actor ? actor->GetTransform().Rotation : Quaternionf::Identity();
                if (!m_rotationFields || m_rotationFields->Rotation != rotation)
                {
                    m_rotationFields = RotationFields
                    {
                        .Rotation = rotation,
                        .Degrees = GetRotationDegrees(rotation),
                    };
                }
                return *m_rotationFields;
            }

            void WriteRotation(const RotationFields& rotation) noexcept
            {
                if (auto actor = GetSelectedActor())
                {
                    actor->GetTransform().Rotation = rotation.Rotation;
                    m_rotationFields = rotation;
                }
            }

            bool ClickRegion(float x, float y)
            {
                if (const auto scene = m_sceneRegion.Lock(); scene && scene->GetBounds().Contains(x, y))
                {
                    auto row = scene->GetRowAt(x, y);
                    if (row && m_actors[*row].IsExpired())
                    {
                        row.reset();
                    }

                    if (row != m_selected)
                    {
                        SelectActor(row);
                    }
                    return true;
                }

                if (const auto properties = m_properties.Lock(); properties && properties->GetBounds().Contains(x, y))
                {
                    if (const auto row = properties->GetRowAt(x, y))
                    {
                        m_propertiesEditor.BeginEdit(*row);
                    }
                    return true;
                }

                return false;
            }

            void RefreshProperties()
            {
                const auto actor = GetSelectedActor();
                if (!actor && m_selected)
                {
                    SelectActor(std::nullopt);
                }

                const auto properties = m_properties.Lock();
                if (!properties)
                {
                    return;
                }

                if (actor)
                {
                    const auto transform = actor->GetTransform();
                    if (!m_propertiesEditor.IsDirty() && m_displayedTransform &&
                        transform.Position == m_displayedTransform->Position &&
                        transform.Rotation == m_displayedTransform->Rotation && transform.Scale == m_displayedTransform->Scale)
                    {
                        return;
                    }
                    m_displayedTransform = transform;
                }
                else if (!m_propertiesEditor.IsDirty())
                {
                    return;
                }

                m_propertiesEditor.Refresh(*properties);
                m_paintDirty = true;
            }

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
                    std::optional<std::size_t> highlighted;
                    if (region->GetKind() == EditorRegion::Kind::Scene)
                    {
                        highlighted = m_selected;
                    }
                    else if (region->GetKind() == EditorRegion::Kind::Properties)
                    {
                        highlighted = m_propertiesEditor.GetEditedRow();
                    }

                    region->Paint(m_draws, highlighted);
                }
                else if (const auto* dock = dynamic_cast<const EditorDockWindow*>(&widget))
                {
                    dock->Paint(m_draws);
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
            WeakPtr<EditorRegion> m_sceneRegion;
            WeakPtr<EditorRegion> m_viewport;
            WeakPtr<EditorRegion> m_properties;
            WeakPtr<Splitter> m_captured;
            std::vector<WeakPtr<Actor>> m_actors;
            std::optional<std::size_t> m_selected;
            PropertiesEditor m_propertiesEditor;
            std::optional<RotationFields> m_rotationFields;
            std::optional<Transformf> m_displayedTransform;
            std::vector<SlateColorRect> m_draws;
            bool m_editorClick = false;
            bool m_paintDirty = true;
        };

        // The owner-thread Script entry completes before Launch initializes Engine.
        std::unique_ptr<WorkspaceOverlay> s_pendingWorkspace;
    }

    EditorDockWindow::EditorDockWindow() noexcept
        : Panel(1)
    {
    }

    void EditorDockWindow::Configure(int tab)
    {
        switch (tab)
        {
        case static_cast<int>(EditorRegion::Kind::Scene):
            m_title = String(u"Scene");
            break;
        case static_cast<int>(EditorRegion::Kind::Viewport):
            m_title = String(u"Viewport");
            break;
        case static_cast<int>(EditorRegion::Kind::Properties):
            m_title = String(u"Properties");
            break;
        default:
            throw std::invalid_argument("Invalid editor dock tab.");
        }
    }

    void EditorDockWindow::Prepare(const Engine& engine)
    {
        m_label = MakeShared<TextBlock>(m_title, engine.GetUiFont(), 16.0f, kTextColor);
    }

    SlateSize EditorDockWindow::MeasureContent() noexcept
    {
        const auto titleWidth = m_label ? m_label->Measure().Width + 2 * kInset : 0;
        auto* child = GetChildCount() != 0 ? GetChild(0) : nullptr;
        const auto content = child ? child->Measure() : SlateSize();
        return SlateSize
        {
            .Width = std::max(content.Width, titleWidth),
            .Height = content.Height + kTabBarHeight,
        };
    }

    void EditorDockWindow::ArrangeChildren(const SlateRect& bounds) noexcept
    {
        const auto headerHeight = std::min(bounds.Height, static_cast<float>(kTabBarHeight));
        m_tabBar = SlateRect
        {
            bounds.X, bounds.Y, bounds.Width, headerHeight,
        };
        const auto titleWidth = m_label ? m_label->GetDesiredSize().Width + 2 * kInset : 0;
        m_tabButton = SlateRect
        {
            bounds.X, bounds.Y, std::min(bounds.Width, titleWidth), headerHeight,
        };
        if (GetChildCount() != 0)
        {
            GetChild(0)->Arrange(SlateRect
            {
                bounds.X, bounds.Y + headerHeight, bounds.Width, bounds.Height - headerHeight,
            });
        }
    }

    bool EditorDockWindow::HitsTabBar(float x, float y) const noexcept
    {
        return m_tabBar.Contains(x, y);
    }

    void EditorDockWindow::Paint(std::vector<SlateColorRect>& draws) const
    {
        Fill(draws, ToPixels(m_tabBar), kTabBarColor);
        const auto button = ToPixels(m_tabButton);
        Fill(draws, button, kTabColor);
        if (button.Height != 0)
        {
            Fill(draws, RhiViewport
            {
                button.X, button.Y + button.Height - 1, button.Width, 1,
            }, kActiveHandleColor);
        }
        if (m_label && button.Width > kInset && button.Height > 5)
        {
            PaintLabel(draws, *m_label, button, button.Y + 5);
        }
    }

    void EditorRegion::Configure(int kind, float desiredHeight)
    {
        if (kind < static_cast<int>(Kind::Toolbar) || kind > static_cast<int>(Kind::Properties) ||
            !std::isfinite(desiredHeight) || desiredHeight < 0)
        {
            throw std::invalid_argument("Invalid editor region kind or height.");
        }

        m_kind = static_cast<Kind>(kind);
        m_desiredHeight = desiredHeight;
    }

    EditorRegion::Kind EditorRegion::GetKind() const noexcept
    {
        return m_kind;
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
        m_font = engine.GetUiFont();
        if (m_kind == Kind::Toolbar)
        {
            m_label = MakeShared<TextBlock>(String(u"libeEngine  /  Editor"), m_font, 16.0f, kTextColor);
        }
    }

    void EditorRegion::SetRow(std::size_t index, String text)
    {
        check(index <= m_rows.size());
        if (index == m_rows.size())
        {
            m_rows.emplace_back(MakeShared<TextBlock>(std::move(text), m_font, 16.0f, kTextColor));
        }
        else
        {
            m_rows[index]->SetText(std::move(text));
        }
    }

    void EditorRegion::ClearRows() noexcept
    {
        m_rows.clear();
    }

    std::optional<std::size_t> EditorRegion::GetRowAt(float x, float y) const noexcept
    {
        const auto bounds = ToPixels(GetBounds());
        const auto rowTop = bounds.Y + kFirstRowTop;
        if (!GetBounds().Contains(x, y) || y < rowTop)
        {
            return {};
        }

        const auto row = static_cast<std::size_t>(y - rowTop) / kRowHeight;
        return row < m_rows.size() ? std::optional(row) : std::nullopt;
    }

    void EditorRegion::Paint(std::vector<SlateColorRect>& draws, std::optional<std::size_t> highlighted) const
    {
        if (m_kind == Kind::Viewport)
        {
            return;
        }

        const auto bounds = ToPixels(GetBounds());
        const float level = m_kind == Kind::Toolbar ? 0.057f : 0.027f;
        Fill(draws, bounds, std::array<float, 4>
        {
            level, level, level * 1.18f, 1,
        });

        if (bounds.Width <= kInset || bounds.Height <= kInset)
        {
            return;
        }

        if (m_label)
        {
            PaintLabel(draws, *m_label, bounds, bounds.Y + kInset);
        }

        const auto bottom = bounds.Y + bounds.Height;
        auto top = bounds.Y + kFirstRowTop;
        for (std::size_t index = 0; index < m_rows.size() && top < bottom; ++index, top += kRowHeight)
        {
            if (highlighted == index)
            {
                Fill(draws, RhiViewport
                {
                    bounds.X, top, bounds.Width, std::min(kRowHeight, bottom - top),
                }, kRowHighlight);
            }

            PaintLabel(draws, *m_rows[index], bounds, top + 3);
        }
    }

    void EditorWorkspace::Install(const SharedRef<Widget>& root, const SharedRef<EditorRegion>& scene,
        const SharedRef<EditorRegion>& viewport, const SharedRef<EditorRegion>& properties)
    {
        const auto containsRegion = [&](const EditorRegion& region, EditorRegion::Kind kind)
        {
            auto* ancestor = static_cast<const Widget*>(&region);
            while (ancestor != nullptr && ancestor != root.Get())
            {
                ancestor = ancestor->GetParent();
            }

            return ancestor != nullptr && region.GetKind() == kind;
        };

        if (root->GetParent() != nullptr || s_pendingWorkspace ||
            !containsRegion(*scene, EditorRegion::Kind::Scene) ||
            !containsRegion(*viewport, EditorRegion::Kind::Viewport) ||
            !containsRegion(*properties, EditorRegion::Kind::Properties))
        {
            throw std::logic_error("The editor requires one detached layout containing its scene, viewport and properties.");
        }

        s_pendingWorkspace = std::make_unique<WorkspaceOverlay>(root, scene, viewport, properties);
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
