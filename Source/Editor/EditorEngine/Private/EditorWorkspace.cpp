#include "EditorWorkspace.h"
#include "AssetMetadata.h"
#include "AssetRegistry.h"
#include "EditorSelection.h"
#include "ScenePicking.h"
#include "CameraComponent.h"
#include "PlatformProcess.h"
#include "ProjectBrowser.h"
#include "StaticMeshComponent.h"
#include "TranslationGizmo.h"
#include "Engine.h"
#include "FontFace.h"
#include "RhiViewport.h"
#include "PropertiesEditor.h"
#include "PropertyDrawer.h"
#include "Splitter.h"
#include "Type.h"
#include "WeakPtr.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <string>

namespace libe
{
    namespace
    {
        constexpr uint32_t kInset = 12;
        constexpr uint32_t kTabBarHeight = 30;
        constexpr uint32_t kFirstRowTop = 8;
        constexpr uint32_t kRowHeight = 22;
        constexpr std::size_t kProjectHeaderRows = 3;
        struct ProjectAssetDrag
        {
            std::string Guid;
            String Name;
            MouseMoveEvent Start;
            bool IsActive = false;
        };
        constexpr uint32_t kMenuWidth = 160;
        constexpr uint32_t kMenuPadding = 4;
        constexpr std::array<float, 4> kMenuBackground
        {
            0.092f, 0.102f, 0.125f, 1.0f,
        };
        constexpr std::array<float, 4> kMenuBorder
        {
            0.19f, 0.21f, 0.25f, 1.0f,
        };
        struct ActorCreation
        {
            const char16_t* Name;
            const char16_t* Label;
            const char* MeshGuid;
            float Height = 0.0f;
        };
        constexpr ActorCreation kActorCreations[]
        {
            {
                u"Box", u"Create Box", "149344ad-a87f-45c9-bdf5-56beae41e9f6", 0.5f,
            },
            {
                u"Sphere", u"Create Sphere", "6817a6ba-433f-498b-92cf-97ea454fc1dd", 0.5f,
            },
            {
                u"Plane", u"Create Plane", "4eefa7e1-241d-4041-9933-1c2694855894",
            },
            {
                u"Camera", u"Create Camera", nullptr,
            },
        };
        constexpr auto kDeleteMenuRow = std::size(kActorCreations);
        constexpr std::array<float, 4> kTextColor
        {
            0.78f, 0.82f, 0.88f, 1,
        };
        constexpr std::array<float, 4> kRowHighlight
        {
            0.045f, 0.13f, 0.24f, 1,
        };
        constexpr std::array<float, 4> kFieldColor
        {
            0.052f, 0.057f, 0.070f, 1,
        };
        constexpr std::array<float, 4> kInspectorHeaderColor
        {
            0.037f, 0.041f, 0.053f, 1,
        };
        constexpr std::array<float, 4> kInspectorSectionColor
        {
            0.066f, 0.073f, 0.088f, 1,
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

        String GetOutlinerName(const Actor& actor, std::size_t row)
        {
            if (const auto& name = actor.GetName(); !name.IsEmpty())
            {
                return name;
            }

            const auto kind = actor.GetComponent<CameraComponent>() ? u"Camera" : u"Actor";
            return String::Format(u"{} {}", kind, row + 1);
        }

        String GetDisplayText(const String& text, const FontFace& font)
        {
            const auto units = text.View();
            std::optional<std::u16string> display;
            for (std::size_t index = 0; index < units.size();)
            {
                const auto first = index;
                char32_t scalar = units[index++];
                if (scalar >= 0xd800 && scalar <= 0xdbff && index < units.size() &&
                    units[index] >= 0xdc00 && units[index] <= 0xdfff)
                {
                    scalar = 0x10000 + ((scalar - 0xd800) << 10) + (units[index++] - 0xdc00);
                }
                const bool isPrintableAscii = scalar >= 0x20 && scalar <= 0x7e;
                const bool replace = !isPrintableAscii && (scalar < 0xa0 ||
                    (scalar >= 0xd800 && scalar <= 0xdfff) || !font.HasGlyph(scalar));
                if (replace)
                {
                    if (!display)
                    {
                        display.emplace(units.substr(0, first));
                    }
                    display->push_back(u'?');
                }
                else if (display)
                {
                    display->append(units.substr(first, index - first));
                }
            }
            return display ? String(*display) : text;
        }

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

        void PaintCheckbox(std::vector<SlateColorRect>& draws, const SlateRect& rect, uint32_t bottom, bool isChecked)
        {
            auto box = ToPixels(rect);
            if (box.IsEmpty() || box.Y >= bottom)
            {
                return;
            }

            box.Height = std::min(box.Height, bottom - box.Y);
            Fill(draws, box, isChecked ? kActiveHandleColor : kHandleColor);
            if (box.Width <= 2 || box.Height <= 2)
            {
                return;
            }

            Fill(draws, RhiViewport
            {
                box.X + 1, box.Y + 1, box.Width - 2, box.Height - 2,
            }, isChecked ? kRowHighlight : kFieldColor);
            if (isChecked && box.Width == 16 && box.Height == 16)
            {
                constexpr std::array<uint32_t, 8> kCheckmark
                {
                    7, 8, 9, 8, 7, 6, 5, 4,
                };
                for (uint32_t column = 0; column < kCheckmark.size(); ++column)
                {
                    Fill(draws, RhiViewport
                    {
                        box.X + 4 + column, box.Y + kCheckmark[column], 2, 2,
                    }, kTextColor);
                }
            }
        }

        void PaintLabel(std::vector<SlateColorRect>& draws, const TextBlock& text,
            const RhiViewport& clip, uint32_t y, uint32_t inset = kInset)
        {
            for (const auto& glyph : text.Paint(static_cast<int32_t>(clip.X + inset), static_cast<int32_t>(y)))
            {
                AppendClipped(draws, glyph, clip);
            }
        }

        EditorDockWindow* FindDockTabBar(Widget& widget, float x, float y) noexcept
        {
            if (!widget.GetBounds().Contains(x, y))
            {
                return nullptr;
            }

            if (auto* dock = dynamic_cast<EditorDockWindow*>(&widget); dock && dock->HitsTabBar(x, y))
            {
                return dock;
            }

            if (auto* panel = dynamic_cast<Panel*>(&widget))
            {
                for (std::size_t index = 0; index < panel->GetChildCount(); ++index)
                {
                    if (auto* dock = FindDockTabBar(*panel->GetChild(index), x, y))
                    {
                        return dock;
                    }
                }
            }

            return nullptr;
        }

        void PrepareTree(Widget& widget, const std::shared_ptr<FontFace>& font)
        {
            if (auto* region = dynamic_cast<EditorRegion*>(&widget))
            {
                region->Prepare(font);
            }
            else if (auto* dock = dynamic_cast<EditorDockWindow*>(&widget))
            {
                dock->Prepare(font);
            }
            if (auto* panel = dynamic_cast<Panel*>(&widget))
            {
                for (std::size_t index = 0; index < panel->GetChildCount(); ++index)
                {
                    PrepareTree(*panel->GetChild(index), font);
                }
            }
        }

        Splitter* FindSplitterHandle(Widget& widget, float x, float y) noexcept
        {
            if (!widget.GetBounds().Contains(x, y))
            {
                return nullptr;
            }

            if (auto* panel = dynamic_cast<Panel*>(&widget))
            {
                for (auto index = panel->GetChildCount(); index > 0; --index)
                {
                    if (auto* splitter = FindSplitterHandle(*panel->GetChild(index - 1), x, y))
                    {
                        return splitter;
                    }
                }
                if (auto* splitter = dynamic_cast<Splitter*>(panel); splitter && splitter->GetHandleBounds().Contains(x, y))
                {
                    return splitter;
                }
            }

            return nullptr;
        }

        class WorkspaceOverlay final : public EngineOverlay
        {
        public:
            WorkspaceOverlay(const SharedRef<Widget>& root, const SharedRef<EditorRegion>& outliner,
                const SharedRef<EditorRegion>& viewport, const SharedRef<EditorDockWindow>& viewportDock,
                const SharedRef<EditorRegion>& properties, const SharedRef<EditorRegion>& project,
                const ActorInspector& inspector, const std::filesystem::path& projectRoot)
                : m_root(root)
                , m_outlinerRegion(outliner)
                , m_viewport(viewport)
                , m_viewportDock(viewportDock)
                , m_properties(properties)
                , m_projectRegion(project)
                , m_projectBrowser(projectRoot)
                , m_assets({PlatformProcess::GetExecutablePath().parent_path() / "Assets", m_projectBrowser.GetRoot()})
                , m_inspector(inspector)
            {
            }

            virtual ~WorkspaceOverlay() override
            {
                m_root.Destroy();
            }

            void Prepare(Engine& engine)
            {
                m_drawers.RegisterAssembly(*EditorWorkspace::StaticType()->GetAssembly());
                static constexpr uint8_t kEditorFont[]
                {
#include <AbelRegular.inc>
                };
                const auto font = std::make_shared<FontFace>(std::as_bytes(std::span(kEditorFont)));
                PrepareTree(*m_root, font);
                m_root->Measure();
                m_noCameraLabel = MakeShared<TextBlock>(String(u"No camera"), font, 16.0f, kTextColor);
                m_propertiesEditor.AddHeading(String(u"No Actor selected"));
                m_projectBrowser.Refresh();

                if (m_projectBrowser.GetRoot().empty())
                {
                    return;
                }

                RefreshAssets();

                const auto scene = engine.GetScene();
                m_gameScene = scene;
                const auto actor = scene->CreateActor();
                actor->SetName(String(u"Main Camera"));
                actor->GetTransform().Position = Vector3f(0.0f, 2.0f, 5.0f);
                m_gameCamera = actor->AddComponent<CameraComponent>();

                if (const auto mesh = GetPrimitiveMesh(0))
                {
                    const auto box = scene->CreateActor();
                    box->SetName(String(u"Box"));
                    auto& boxTransform = box->GetTransform();
                    boxTransform.Position = Vector3f(1.0f, 0.5f, 0.0f);
                    boxTransform.Rotation = Quaternionf::FromAxisAngle(Vector3f(0.0f, 1.0f, 0.0f), -0.35f);
                    box->AddComponent<StaticMeshComponent>()->SetMesh(mesh);
                }

                for (std::size_t index = 0; index < kDeleteMenuRow; ++index)
                {
                    m_menuLabels[index] = MakeShared<TextBlock>(String(kActorCreations[index].Label), font, 16.0f, kTextColor);
                }
                m_menuLabels[kDeleteMenuRow] = MakeShared<TextBlock>(String(u"Delete Actor"), font, 16.0f, kTextColor);
                RebuildOutliner(*scene);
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
                    m_projectAssetDrag.reset();
                    m_gizmo.FinishDrag(true);
                    m_gizmo.Hide();
                    CloseMenu();
                    m_root->Arrange(bounds);
                    m_paintDirty = true;
                    m_cursorDirty = true;
                }
            }

            virtual InputCapture HandleInput(std::span<const PlatformEvent> events) override
            {
                InputCapture capture
                {
                    .Keyboard = m_isLooking || m_projectAssetDrag.has_value() || m_propertiesEditor.GetEditedField().has_value(),
                    .Mouse = m_isLooking || m_editorClick || m_projectAssetDrag.has_value() || !m_captured.IsExpired(),
                };
                for (const auto& event : events)
                {
                    if (HandleProjectAssetDrag(event, capture) || HandleGizmoInput(event, capture) || HandleMenuInput(event, capture))
                    {
                        continue;
                    }

                    const auto* button = std::get_if<MouseButtonEvent>(&event);
                    if (button && button->Button == MouseButton::Right)
                    {
                        const auto viewport = m_viewport.Lock();
                        const bool wasLooking = m_isLooking;
                        if (!button->IsDown)
                        {
                            m_isLooking = false;
                        }
                        else if (!m_isLooking && m_captured.IsExpired() && OpenOutlinerMenu(*button))
                        {
                            capture.Mouse = true;
                            capture.Keyboard = true;
                            continue;
                        }
                        else if (IsSceneView() && viewport && m_captured.IsExpired() &&
                            viewport->GetBounds().Contains(static_cast<float>(button->X), static_cast<float>(button->Y)))
                        {
                            m_propertiesEditor.FinishEdit(false);
                            m_lookPoint = MouseMoveEvent{button->X, button->Y};
                            m_isLooking = true;
                        }
                        capture.Keyboard |= wasLooking || m_isLooking;
                        capture.Mouse |= wasLooking || m_isLooking;
                    }
                    else if (button && button->Button == MouseButton::Left && !m_isLooking)
                    {
                        m_pointer = MouseMoveEvent{button->X, button->Y};
                        if (!button->IsDown)
                        {
                            if (m_propertiesEditor.IsDragging())
                            {
                                m_propertiesEditor.FinishEdit(false);
                            }
                            FinishDrag(false);
                            m_editorClick = false;
                        }
                        else if (m_captured.IsExpired() && m_root)
                        {
                            const auto x = static_cast<float>(button->X);
                            const auto y = static_cast<float>(button->Y);
                            m_propertiesEditor.FinishEdit(false);
                            if (auto* splitter = FindSplitterHandle(*m_root, x, y); splitter && splitter->BeginDrag(x, y))
                            {
                                m_captured = splitter->AsRef().AsPtr();
                                capture.Mouse = true;
                                m_paintDirty = true;
                            }
                            else if (ClickTab(x, y) || ClickProjectBrowser(x, y) || ClickRegion(button->X, button->Y) ||
                                ClickSceneView(button->X, button->Y))
                            {
                                m_editorClick = true;
                                capture.Mouse = true;
                                capture.Keyboard |= m_propertiesEditor.GetEditedField().has_value();
                            }
                        }
                    }
                    else if (const auto* move = std::get_if<MouseMoveEvent>(&event))
                    {
                        m_pointer = *move;
                        if (m_isLooking)
                        {
                            RotateSceneCamera(*move);
                        }
                        else if (auto splitter = m_captured.Lock())
                        {
                            m_paintDirty |= splitter->DragTo(static_cast<float>(move->X), static_cast<float>(move->Y));
                        }
                        else if (m_propertiesEditor.IsDragging())
                        {
                            m_propertiesEditor.DragTo(move->X);
                        }
                    }
                    else if (const auto* wheel = std::get_if<MouseWheelEvent>(&event);
                        wheel && m_pointer && !m_isLooking && m_captured.IsExpired())
                    {
                        if (const auto region = m_projectRegion.Lock(); region &&
                            region->GetBounds().Contains(static_cast<float>(m_pointer->X), static_cast<float>(m_pointer->Y)))
                        {
                            ScrollProjectBrowser(wheel->Vertical, region->GetBounds());
                            capture.Mouse = true;
                        }
                    }
                    else if (const auto* focus = std::get_if<FocusEvent>(&event); focus && !focus->IsFocused)
                    {
                        FinishDrag(true);
                        m_gizmo.FinishDrag(true);
                        CloseMenu();
                        m_propertiesEditor.FinishEdit(m_propertiesEditor.IsDragging());
                        m_editorClick = false;
                        m_isLooking = false;
                        m_pointer.reset();
                    }
                    else if (const auto* key = std::get_if<KeyEvent>(&event); key && key->IsDown)
                    {
                        if (m_isLooking)
                        {
                            if (key->KeyCode == Key::Escape)
                            {
                                m_isLooking = false;
                            }
                        }
                        else if (m_propertiesEditor.GetEditedField())
                        {
                            m_propertiesEditor.HandleKey(key->KeyCode);
                        }
                        else if (key->KeyCode == Key::Escape && !m_captured.IsExpired())
                        {
                            FinishDrag(true);
                            capture.Keyboard = true;
                        }
                    }
                    else if (const auto* text = std::get_if<TextInputEvent>(&event); text && m_propertiesEditor.GetEditedField())
                    {
                        m_propertiesEditor.HandleText(text->CodePoint);
                    }
                }

                if (m_cursorDirty || !events.empty())
                {
                    m_cursor = ResolveMouseCursor();
                    m_cursorDirty = false;
                }
                return capture;
            }

            virtual MouseCursor GetMouseCursor() const noexcept override
            {
                return m_cursor;
            }

            virtual std::optional<OverlayView> UpdateView(const InputState& input, float deltaTime) override
            {
                const auto viewportRegion = m_viewport.Lock();
                if (!viewportRegion)
                {
                    m_paintDirty |= m_gizmo.Hide();
                    return std::nullopt;
                }

                const auto viewport = ToPixels(viewportRegion->GetBounds());
                if (viewport.IsEmpty())
                {
                    m_paintDirty |= m_gizmo.Hide();
                    return std::nullopt;
                }
                if (IsSceneView())
                {
                    if (!input.IsMouseDown(MouseButton::Right))
                    {
                        m_isLooking = false;
                    }
                    if (m_isLooking)
                    {
                        MoveSceneCamera(input.GetKeyboard(), deltaTime);
                    }
                    const auto view = m_sceneCamera.CreateRenderView(m_scenePose, viewport);
                    if (const auto actor = m_selection.GetActor())
                    {
                        const auto pointer = m_pointer && !m_isLooking && !m_menu && !m_projectAssetDrag
                            ? std::optional(Vector2f(m_pointer->X, m_pointer->Y)) : std::nullopt;
                        m_paintDirty |= m_gizmo.Update(view, actor->GetTransform().Position, pointer);
                    }
                    else
                    {
                        m_paintDirty |= m_gizmo.Hide();
                    }
                    return OverlayView
                    {
                        .View = view,
                        .ShowsGroundGrid = true,
                    };
                }

                m_paintDirty |= m_gizmo.Hide();
                const auto camera = FindGameCamera();
                const bool hasCamera = static_cast<bool>(camera);
                m_paintDirty |= m_hasGameCamera != hasCamera;
                m_hasGameCamera = hasCamera;
                if (!hasCamera)
                {
                    return std::nullopt;
                }
                return OverlayView
                {
                    .View = camera->CreateRenderView(viewport),
                };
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
                        if (!IsSceneView() && !m_hasGameCamera)
                        {
                            if (const auto viewport = m_viewport.Lock())
                            {
                                const auto bounds = ToPixels(viewport->GetBounds());
                                PaintLabel(m_draws, *m_noCameraLabel, bounds, bounds.Y + kInset);
                            }
                        }
                        m_gizmo.Paint(m_draws);
                        PaintProjectAssetDropTarget();
                        PaintMenu();
                    }

                    m_paintDirty = false;
                }

                return m_draws;
            }

        private:
            bool HandleGizmoInput(const PlatformEvent& event, InputCapture& capture) noexcept
            {
                if (!m_gizmo.IsDragging())
                {
                    return false;
                }

                capture.Mouse = true;
                capture.Keyboard = true;
                if (const auto* move = std::get_if<MouseMoveEvent>(&event))
                {
                    m_pointer = *move;
                    m_gizmo.DragTo(Vector2f(move->X, move->Y));
                    return true;
                }
                if (const auto* button = std::get_if<MouseButtonEvent>(&event))
                {
                    if (button->Button == MouseButton::Left && !button->IsDown)
                    {
                        m_pointer = MouseMoveEvent
                        {
                            button->X, button->Y,
                        };
                        m_gizmo.FinishDrag(false);
                        m_editorClick = false;
                    }
                    return true;
                }
                if (const auto* key = std::get_if<KeyEvent>(&event))
                {
                    if (key->IsDown && key->KeyCode == Key::Escape)
                    {
                        m_gizmo.FinishDrag(true);
                    }
                    return true;
                }
                return std::holds_alternative<TextInputEvent>(event) || std::holds_alternative<MouseWheelEvent>(event);
            }

            void RebuildOutliner(Scene& scene)
            {
                const auto outliner = m_outlinerRegion.Lock();
                outliner->ClearRows();
                m_actors.clear();
                scene.ForEachActor([&](Actor& actor)
                {
                    const auto row = m_actors.size();
                    outliner->SetRow(row, GetOutlinerName(actor, row));
                    m_actors.emplace_back(actor.AsRef());
                });
                m_paintDirty = true;
            }

            std::size_t GetMenuRowCount() const noexcept
            {
                return kDeleteMenuRow + (m_selection.GetActor() ? 1 : 0);
            }

            bool OpenOutlinerMenu(const MouseButtonEvent& button)
            {
                const auto outliner = m_outlinerRegion.Lock();
                const auto x = static_cast<float>(button.X);
                const auto y = static_cast<float>(button.Y);
                if (m_gameScene.IsExpired() || !outliner || !outliner->GetBounds().Contains(x, y))
                {
                    return false;
                }

                m_propertiesEditor.FinishEdit(false);
                SelectOutlinerRow(*outliner, x, y);

                const auto root = ToPixels(m_root->GetBounds());
                const uint32_t height = static_cast<uint32_t>(GetMenuRowCount()) * kRowHeight + 2 * kMenuPadding;
                if (root.Width < kMenuWidth || root.Height < height)
                {
                    return true;
                }

                m_menu = RhiViewport
                {
                    .X = std::min(static_cast<uint32_t>(button.X), root.Width - kMenuWidth),
                    .Y = std::min(static_cast<uint32_t>(button.Y), root.Height - height),
                    .Width = kMenuWidth,
                    .Height = height,
                };
                m_pointer = MouseMoveEvent
                {
                    button.X, button.Y,
                };
                m_paintDirty = true;
                return true;
            }

            std::optional<std::size_t> GetMenuRowAt(int32_t x, int32_t y) const noexcept
            {
                const auto& menu = *m_menu;
                const auto left = static_cast<int32_t>(menu.X + kMenuPadding);
                const auto top = static_cast<int32_t>(menu.Y + kMenuPadding);
                if (x < left || x >= left + static_cast<int32_t>(menu.Width - 2 * kMenuPadding) ||
                    y < top || y >= top + static_cast<int32_t>(menu.Height - 2 * kMenuPadding))
                {
                    return std::nullopt;
                }

                return static_cast<std::size_t>(y - top) / kRowHeight;
            }

            void CloseMenu() noexcept
            {
                if (m_menu)
                {
                    m_menu.reset();
                    m_paintDirty = true;
                }
            }

            bool HandleMenuInput(const PlatformEvent& event, InputCapture& capture)
            {
                if (!m_menu)
                {
                    return false;
                }

                capture.Mouse = true;
                capture.Keyboard = true;
                if (const auto* button = std::get_if<MouseButtonEvent>(&event))
                {
                    if (button->IsDown)
                    {
                        const auto row = GetMenuRowAt(button->X, button->Y);
                        CloseMenu();
                        if (button->Button == MouseButton::Left)
                        {
                            m_editorClick = true;
                            if (row)
                            {
                                RunMenuAction(*row);
                            }
                        }
                    }
                    return true;
                }
                if (const auto* move = std::get_if<MouseMoveEvent>(&event))
                {
                    const auto previous = m_pointer ? GetMenuRowAt(m_pointer->X, m_pointer->Y) : std::nullopt;
                    m_pointer = *move;
                    m_paintDirty |= previous != GetMenuRowAt(move->X, move->Y);
                    return true;
                }
                if (const auto* key = std::get_if<KeyEvent>(&event))
                {
                    if (key->IsDown && key->KeyCode == Key::Escape)
                    {
                        CloseMenu();
                    }
                    return true;
                }
                return std::holds_alternative<TextInputEvent>(event);
            }

            SharedPtr<StaticMeshAsset> GetPrimitiveMesh(std::size_t row)
            {
                auto& mesh = m_primitiveMeshes[row];
                if (!mesh)
                {
                    try
                    {
                        mesh = m_assets.LoadStaticMesh(kActorCreations[row].MeshGuid);
                    }
                    catch (const std::runtime_error& error)
                    {
                        PlatformProcess::WriteError(error.what());
                    }
                }
                return mesh;
            }

            void RunMenuAction(std::size_t row)
            {
                const auto scene = m_gameScene.Lock();
                if (!scene)
                {
                    return;
                }
                if (row == kDeleteMenuRow)
                {
                    if (scene->DestroyActor(m_selection.GetActor()))
                    {
                        SelectActor(nullptr);
                        RebuildOutliner(*scene);
                    }
                    return;
                }

                const auto& item = kActorCreations[row];
                const auto actor = MakeShared<Actor>();
                actor->SetName(String(item.Name));
                if (item.MeshGuid)
                {
                    const auto mesh = GetPrimitiveMesh(row);
                    if (!mesh)
                    {
                        return;
                    }
                    actor->GetTransform().Position[1] = item.Height;
                    actor->AddComponent<StaticMeshComponent>()->SetMesh(mesh);
                }
                else
                {
                    actor->SetTransform(m_scenePose);
                    actor->AddComponent<CameraComponent>();
                }
                scene->AddActor(actor);
                RebuildOutliner(*scene);
                SelectActor(actor);
            }

            void PaintMenu()
            {
                if (!m_menu)
                {
                    return;
                }

                const auto& menu = *m_menu;
                Fill(m_draws, menu, kMenuBorder);
                Fill(m_draws, RhiViewport
                {
                    menu.X + 1, menu.Y + 1, menu.Width - 2, menu.Height - 2,
                }, kMenuBackground);
                const auto hover = m_pointer ? GetMenuRowAt(m_pointer->X, m_pointer->Y) : std::nullopt;
                for (std::size_t index = 0; index < GetMenuRowCount(); ++index)
                {
                    const RhiViewport row
                    {
                        menu.X + kMenuPadding, menu.Y + kMenuPadding + static_cast<uint32_t>(index) * kRowHeight,
                        menu.Width - 2 * kMenuPadding, kRowHeight,
                    };
                    if (hover == index)
                    {
                        Fill(m_draws, row, kRowHighlight);
                    }
                    PaintLabel(m_draws, *m_menuLabels[index], row, row.Y + 2, 8);
                }
            }

            bool IsSceneView() const noexcept
            {
                const auto dock = m_viewportDock.Lock();
                return dock && dock->IsSecondTabSelected();
            }

            bool ClickTab(float x, float y)
            {
                auto* dock = FindDockTabBar(*m_root, x, y);
                if (dock == nullptr)
                {
                    return false;
                }

                if (dock->SelectTab(x, y))
                {
                    m_isLooking = false;
                    m_paintDirty = true;
                }
                return true;
            }

            static std::size_t GetProjectCapacity(const SlateRect& bounds) noexcept
            {
                const auto rows = static_cast<std::size_t>(std::max(0.0f, bounds.Height - kFirstRowTop)) / kRowHeight;
                return rows > kProjectHeaderRows ? rows - kProjectHeaderRows : 0;
            }

            void ScrollProjectBrowser(float delta, const SlateRect& bounds)
            {
                const auto count = m_projectBrowser.GetEntries().size();
                const auto capacity = GetProjectCapacity(bounds);
                if (delta == 0.0f || capacity == 0 || count <= capacity)
                {
                    return;
                }

                const auto distance = static_cast<std::size_t>(std::clamp(std::ceil(std::abs(delta) * 3.0f), 1.0f, 32.0f));
                if (delta > 0.0f)
                {
                    m_projectScroll -= std::min(distance, m_projectScroll);
                }
                else
                {
                    m_projectScroll = std::min(m_projectScroll + distance, count - capacity);
                }
                m_projectRowsDirty = true;
                m_paintDirty = true;
            }

            void RefreshAssets()
            {
                for (const auto& issue : m_assets.Refresh())
                {
                    PlatformProcess::WriteError(issue);
                }
            }

            bool ClickProjectBrowser(float x, float y)
            {
                const auto region = m_projectRegion.Lock();
                if (!region || !region->GetBounds().Contains(x, y))
                {
                    return false;
                }
                const auto& entries = m_projectBrowser.GetEntries();
                const auto capacity = GetProjectCapacity(region->GetBounds());
                const auto row = region->GetRowAt(x, y, kProjectHeaderRows + capacity);
                if (!row || m_projectBrowser.GetRoot().empty())
                {
                    return true;
                }

                if (*row == 1 && m_projectBrowser.GetDirectory() != m_projectBrowser.GetRoot())
                {
                    m_projectBrowser.OpenParent();
                    m_projectScroll = 0;
                    m_projectRowsDirty = true;
                }
                else if (*row == 2)
                {
                    m_projectBrowser.Refresh();
                    RefreshAssets();
                    m_projectRowsDirty = true;
                }
                else if (*row >= kProjectHeaderRows && *row - kProjectHeaderRows + m_projectScroll < entries.size())
                {
                    const auto& entry = entries[*row - kProjectHeaderRows + m_projectScroll];
                    if (!entry.IsDirectory && entry.Path.extension() == ".libeasset")
                    {
                        try
                        {
                            auto metadata = LoadAssetMetadata(entry.Path);
                            if (metadata.Type == kStaticMeshAssetType)
                            {
                                m_projectAssetDrag = ProjectAssetDrag
                                {
                                    .Guid = std::move(metadata.Guid),
                                    .Name = String(entry.Path.stem().u16string()),
                                    .Start =
                                    {
                                        static_cast<int32_t>(x), static_cast<int32_t>(y),
                                    },
                                };
                            }
                        }
                        catch (const std::runtime_error& error)
                        {
                            PlatformProcess::WriteError(error.what());
                        }
                    }
                    const auto directory = m_projectBrowser.GetDirectory();
                    m_projectRowsDirty |= entry.IsDirectory;
                    m_projectBrowser.Activate(entry);
                    if (directory != m_projectBrowser.GetDirectory())
                    {
                        m_projectScroll = 0;
                    }
                }

                m_paintDirty = true;
                return true;
            }

            bool HandleProjectAssetDrag(const PlatformEvent& event, InputCapture& capture)
            {
                if (!m_projectAssetDrag)
                {
                    return false;
                }

                capture.Mouse = true;
                capture.Keyboard = true;
                if (const auto* focus = std::get_if<FocusEvent>(&event); focus && !focus->IsFocused)
                {
                    m_projectAssetDrag.reset();
                    m_paintDirty = true;
                    return false;
                }

                if (const auto* move = std::get_if<MouseMoveEvent>(&event))
                {
                    m_pointer = *move;
                    const Vector2f delta(static_cast<float>(move->X) - m_projectAssetDrag->Start.X,
                        static_cast<float>(move->Y) - m_projectAssetDrag->Start.Y);
                    constexpr float kDragThreshold = 5.0f;
                    m_projectAssetDrag->IsActive |= delta.LengthSquared() >= kDragThreshold * kDragThreshold;
                    m_paintDirty |= m_projectAssetDrag->IsActive;
                }
                else if (const auto* button = std::get_if<MouseButtonEvent>(&event);
                    button && button->Button == MouseButton::Left && !button->IsDown)
                {
                    m_pointer = MouseMoveEvent{button->X, button->Y};
                    auto drag = std::move(*m_projectAssetDrag);
                    m_projectAssetDrag.reset();
                    m_editorClick = false;
                    m_paintDirty = true;
                    if (drag.IsActive)
                    {
                        PlaceProjectMesh(drag, button->X, button->Y);
                    }
                }
                else if (const auto* key = std::get_if<KeyEvent>(&event); key && key->IsDown && key->KeyCode == Key::Escape)
                {
                    m_projectAssetDrag.reset();
                    m_editorClick = false;
                    m_paintDirty = true;
                }
                return true;
            }

            void PaintProjectAssetDropTarget()
            {
                if (!m_projectAssetDrag || !m_projectAssetDrag->IsActive || !m_pointer)
                {
                    return;
                }
                if (const auto viewport = GetSceneViewportAt(m_pointer->X, m_pointer->Y))
                {
                    Fill(m_draws, RhiViewport{viewport->X, viewport->Y, viewport->Width, 2}, kActiveHandleColor);
                }
            }

            void PlaceProjectMesh(const ProjectAssetDrag& drag, int32_t x, int32_t y)
            {
                const auto scene = m_gameScene.Lock();
                const auto viewport = GetSceneViewportAt(x, y);
                if (!scene || !viewport)
                {
                    return;
                }

                const auto view = m_sceneCamera.CreateRenderView(m_scenePose, *viewport);
                const auto position = FindScenePlacement(*scene, view, x, y);
                if (!position)
                {
                    return;
                }

                SharedPtr<StaticMeshAsset> mesh;
                try
                {
                    mesh = m_assets.LoadStaticMesh(drag.Guid);
                }
                catch (const std::runtime_error& error)
                {
                    PlatformProcess::WriteError(error.what());
                    return;
                }

                const auto actor = MakeShared<Actor>();
                actor->SetName(drag.Name);
                actor->GetTransform().Position = *position;
                actor->AddComponent<StaticMeshComponent>()->SetMesh(mesh);
                scene->AddActor(actor);
                RebuildOutliner(*scene);
                SelectActor(actor);
            }

            void PaintProjectBrowser(EditorRegion& region)
            {
                const auto capacity = GetProjectCapacity(region.GetBounds());
                const auto& entries = m_projectBrowser.GetEntries();
                if (m_projectRowsDirty || capacity != m_projectCapacity)
                {
                    m_projectCapacity = capacity;
                    m_projectRowsDirty = false;
                    region.ClearRows();
                    const auto& root = m_projectBrowser.GetRoot();
                    if (root.empty())
                    {
                        region.SetRow(0, String(u"Open a game project to browse assets"));
                    }
                    else
                    {
                        const auto& directory = m_projectBrowser.GetDirectory();
                        const bool atRoot = directory == root;
                        const auto breadcrumb = directory.lexically_relative(root.parent_path()).generic_u16string();
                        region.SetRow(0, String(breadcrumb));
                        region.SetRow(1, String(atRoot ? u"" : u"< Up one folder"));
                        region.SetRow(2, String(u"Refresh"));
                        m_projectScroll = std::min(m_projectScroll, entries.size() - std::min(entries.size(), capacity));
                        if (m_projectBrowser.HasReadError())
                        {
                            region.SetRow(kProjectHeaderRows, String(u"Unable to read folder"));
                        }
                        else if (entries.empty())
                        {
                            region.SetRow(kProjectHeaderRows, String(u"Folder is empty"));
                        }
                        else
                        {
                            for (std::size_t row = 0; row < capacity && m_projectScroll + row < entries.size(); ++row)
                            {
                                const auto& entry = entries[m_projectScroll + row];
                                auto name = entry.Path.filename().u16string();
                                if (entry.IsDirectory)
                                {
                                    name = u"[Folder] " + name;
                                }
                                region.SetRow(kProjectHeaderRows + row, String(name));
                            }
                        }
                    }
                }

                std::optional<std::size_t> highlight;
                if (const auto& selected = m_projectBrowser.GetSelectedFile(); !selected.empty())
                {
                    const auto first = entries.begin() + static_cast<std::ptrdiff_t>(m_projectScroll);
                    const auto last = first + static_cast<std::ptrdiff_t>(std::min(capacity, entries.size() - m_projectScroll));
                    const auto row = std::ranges::find(first, last, selected, &ProjectBrowser::Entry::Path);
                    if (row != last)
                    {
                        highlight = kProjectHeaderRows + static_cast<std::size_t>(row - first);
                    }
                }
                region.Paint(m_draws, highlight, nullptr);
            }

            SharedPtr<const CameraComponent> FindGameCamera()
            {
                if (const auto scene = m_gameScene.Lock())
                {
                    SharedPtr<const CameraComponent> camera = m_gameCamera.Lock();
                    const auto* owner = camera && camera->IsAttached() ? camera->GetOwner() : nullptr;
                    if (owner && owner->IsActive() && owner->GetScene() == scene.Get())
                    {
                        return camera;
                    }

                    camera.Reset();
                    std::as_const(*scene).ForEachActor([&](const Actor& actor)
                    {
                        if (!camera && actor.IsActive())
                        {
                            camera = actor.GetComponent<CameraComponent>();
                        }
                    });
                    m_gameCamera = camera;
                    return camera;
                }
                return {};
            }

            void RotateSceneCamera(const MouseMoveEvent& pointer)
            {
                constexpr float kRadiansPerPixel = 0.003f;
                constexpr float kPitchLimit = std::numbers::pi_v<float> / 2.0f - 0.01f;
                m_yaw = std::remainder(m_yaw - kRadiansPerPixel * (pointer.X - m_lookPoint.X),
                    2.0f * std::numbers::pi_v<float>);
                m_pitch = std::clamp(m_pitch - kRadiansPerPixel * (pointer.Y - m_lookPoint.Y),
                    -kPitchLimit, kPitchLimit);
                m_lookPoint = pointer;
                m_scenePose.Rotation = Quaternionf::FromAxisAngle(Vector3f(0.0f, 1.0f, 0.0f), m_yaw) *
                    Quaternionf::FromAxisAngle(Vector3f(1.0f, 0.0f, 0.0f), m_pitch);
            }

            void MoveSceneCamera(const KeyboardState& keyboard, float deltaTime)
            {
                const auto axis = [&](Key positive, Key negative)
                {
                    return static_cast<float>(keyboard.IsDown(positive)) - static_cast<float>(keyboard.IsDown(negative));
                };
                const auto horizontal = m_scenePose.Rotation.RotateVector(Vector3f(axis(Key::D, Key::A),
                    0.0f, axis(Key::S, Key::W)));
                const auto motion = horizontal + Vector3f(0.0f, axis(Key::Space, Key::LeftControl), 0.0f);
                const auto distance = motion.Length();
                if (distance > 0.0f)
                {
                    constexpr float kUnitsPerSecond = 5.0f;
                    m_scenePose.Position += motion * (std::min(deltaTime, 0.1f) * kUnitsPerSecond / std::max(distance, 1.0f));
                }
            }

            MouseCursor ResolveMouseCursor()
            {
                if (auto splitter = m_captured.Lock())
                {
                    return splitter->IsHorizontal() ? MouseCursor::ResizeHorizontal : MouseCursor::ResizeVertical;
                }
                if (m_propertiesEditor.IsDragging())
                {
                    return MouseCursor::ResizeHorizontal;
                }
                if (!m_pointer || !m_root)
                {
                    return MouseCursor::Arrow;
                }

                const auto x = static_cast<float>(m_pointer->X);
                const auto y = static_cast<float>(m_pointer->Y);
                if (const auto* splitter = FindSplitterHandle(*m_root, x, y))
                {
                    return splitter->IsHorizontal() ? MouseCursor::ResizeHorizontal : MouseCursor::ResizeVertical;
                }
                if (const auto properties = m_properties.Lock())
                {
                    const auto field = m_propertiesEditor.GetFieldAt(properties->GetBounds(), x, y);
                    if (field && field->IsLabel && m_propertiesEditor.IsFieldDraggable(field->Index))
                    {
                        return MouseCursor::ResizeHorizontal;
                    }
                }
                return MouseCursor::Arrow;
            }

            std::optional<std::size_t> FindOutlinerRow(const SharedPtr<Actor>& selected) const noexcept
            {
                if (!selected)
                {
                    return std::nullopt;
                }

                for (std::size_t row = 0; row < m_actors.size(); ++row)
                {
                    if (m_actors[row].Lock() == selected)
                    {
                        return row;
                    }
                }
                return std::nullopt;
            }

            void SelectOutlinerRow(const EditorRegion& outliner, float x, float y)
            {
                const auto row = outliner.GetRowAt(x, y, m_actors.size());
                SelectActor(row ? m_actors[*row].Lock() : nullptr);
            }

            void SelectActor(const SharedPtr<Actor>& actor)
            {
                if (actor == m_selection.GetActor() && (actor || !m_selectedName))
                {
                    return;
                }

                m_selection.SetActor(actor);
                m_gizmo.FinishDrag(true);
                m_gizmo.Hide();
                m_selectedName.reset();
                m_cursorDirty = true;
                m_paintDirty = true;
                m_propertiesEditor.Clear();
                if (auto properties = m_properties.Lock())
                {
                    properties->ClearRows();
                }

                if (!actor)
                {
                    m_propertiesEditor.AddHeading(String(u"No Actor selected"));
                    return;
                }

                m_selectedName = actor->GetName();
                const bool isCamera = static_cast<bool>(actor->GetComponent<CameraComponent>());
                m_inspector.Build(m_propertiesEditor, m_drawers, actor, isCamera);
            }

            std::optional<RhiViewport> GetSceneViewportAt(int32_t x, int32_t y) const
            {
                const auto region = m_viewport.Lock();
                if (!IsSceneView() || !region)
                {
                    return std::nullopt;
                }

                const auto viewport = ToPixels(region->GetBounds());
                if (x < 0 || y < 0 ||
                    static_cast<uint32_t>(x) < viewport.X || static_cast<uint32_t>(x) >= viewport.X + viewport.Width ||
                    static_cast<uint32_t>(y) < viewport.Y || static_cast<uint32_t>(y) >= viewport.Y + viewport.Height)
                {
                    return std::nullopt;
                }
                return viewport;
            }

            bool ClickSceneView(int32_t x, int32_t y)
            {
                const auto viewport = GetSceneViewportAt(x, y);
                if (!viewport)
                {
                    return false;
                }
                if (const auto scene = m_gameScene.Lock())
                {
                    if (const auto selected = m_selection.GetActor(); selected && m_gizmo.BeginDrag(selected, Vector2f(x, y)))
                    {
                        return true;
                    }

                    const auto view = m_sceneCamera.CreateRenderView(m_scenePose, *viewport);
                    const auto actor = PickSceneActor(*scene, view, x, y);
                    if (actor && !FindOutlinerRow(actor))
                    {
                        RebuildOutliner(*scene);
                    }
                    SelectActor(actor);
                }
                return true;
            }

            bool ClickRegion(int32_t mouseX, int32_t mouseY)
            {
                const auto x = static_cast<float>(mouseX);
                const auto y = static_cast<float>(mouseY);
                if (const auto outliner = m_outlinerRegion.Lock(); outliner && outliner->GetBounds().Contains(x, y))
                {
                    SelectOutlinerRow(*outliner, x, y);
                    return true;
                }

                if (const auto properties = m_properties.Lock(); properties && properties->GetBounds().Contains(x, y))
                {
                    if (const auto field = m_propertiesEditor.GetFieldAt(properties->GetBounds(), x, y))
                    {
                        m_propertiesEditor.BeginEdit(field->Index, field->IsLabel ? std::optional(mouseX) : std::nullopt);
                    }
                    return true;
                }

                return false;
            }

            void RefreshProperties()
            {
                if (const auto actor = m_selection.GetActor())
                {
                    const auto& name = actor->GetName();
                    if (m_selectedName != name)
                    {
                        const auto row = FindOutlinerRow(actor);
                        if (auto outliner = m_outlinerRegion.Lock(); outliner && row)
                        {
                            outliner->SetRow(*row, GetOutlinerName(*actor, *row));
                            m_paintDirty = true;
                        }
                        m_selectedName = name;
                    }
                }
                else if (m_selectedName)
                {
                    SelectActor(nullptr);
                }

                if (auto properties = m_properties.Lock())
                {
                    m_paintDirty |= m_propertiesEditor.Refresh(*properties);
                }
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
                    if (region->GetKind() == EditorRegion::Kind::Project)
                    {
                        if (const auto project = m_projectRegion.Lock())
                        {
                            PaintProjectBrowser(*project);
                        }
                        return;
                    }
                    std::optional<std::size_t> highlighted;
                    if (region->GetKind() == EditorRegion::Kind::Outliner)
                    {
                        highlighted = FindOutlinerRow(m_selection.GetActor());
                    }
                    region->Paint(m_draws, highlighted,
                        region->GetKind() == EditorRegion::Kind::Properties ? &m_propertiesEditor : nullptr);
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
            WeakPtr<EditorRegion> m_outlinerRegion;
            WeakPtr<EditorRegion> m_viewport;
            WeakPtr<EditorDockWindow> m_viewportDock;
            WeakPtr<EditorRegion> m_properties;
            WeakPtr<EditorRegion> m_projectRegion;
            ProjectBrowser m_projectBrowser;
            AssetRegistry m_assets;
            std::optional<ProjectAssetDrag> m_projectAssetDrag;
            std::size_t m_projectScroll = 0;
            std::size_t m_projectCapacity = 0;
            bool m_projectRowsDirty = true;
            WeakPtr<Splitter> m_captured;
            std::vector<WeakPtr<Actor>> m_actors;
            EditorSelection m_selection;
            TranslationGizmo m_gizmo;
            std::optional<String> m_selectedName;
            ActorInspector m_inspector;
            WeakPtr<Scene> m_gameScene;
            WeakPtr<const CameraComponent> m_gameCamera;
            SharedPtr<TextBlock> m_noCameraLabel;
            std::array<SharedPtr<TextBlock>, kDeleteMenuRow + 1> m_menuLabels;
            std::optional<RhiViewport> m_menu;
            Camera m_sceneCamera;
            Transformf m_scenePose
            {
                .Position = Vector3f(0.0f, 3.0f, 6.0f),
                .Rotation = Quaternionf::FromAxisAngle(Vector3f(1.0f, 0.0f, 0.0f), -0.20f),
            };
            MouseMoveEvent m_lookPoint;
            float m_yaw = 0.0f;
            float m_pitch = -0.20f;
            bool m_hasGameCamera = false;
            bool m_isLooking = false;
            std::array<SharedPtr<StaticMeshAsset>, kDeleteMenuRow - 1> m_primitiveMeshes;
            PropertyDrawerRegistry m_drawers;
            PropertiesEditor m_propertiesEditor;
            std::vector<SlateColorRect> m_draws;
            std::optional<MouseMoveEvent> m_pointer;
            MouseCursor m_cursor = MouseCursor::Arrow;
            bool m_cursorDirty = true;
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
        case static_cast<int>(EditorRegion::Kind::Outliner):
            m_titles[0] = String(u"Outliner");
            break;
        case static_cast<int>(EditorRegion::Kind::Viewport):
            m_titles[0] = String(u"Game View");
            m_titles[1] = String(u"Scene View");
            break;
        case static_cast<int>(EditorRegion::Kind::Properties):
            m_titles[0] = String(u"Properties");
            break;
        case static_cast<int>(EditorRegion::Kind::Project):
            m_titles[0] = String(u"Project");
            break;
        default:
            throw std::invalid_argument("Invalid editor dock tab.");
        }
    }

    void EditorDockWindow::Prepare(const std::shared_ptr<FontFace>& font)
    {
        for (std::size_t index = 0; index < m_titles.size(); ++index)
        {
            if (!m_titles[index].IsEmpty())
            {
                m_labels[index] = MakeShared<TextBlock>(m_titles[index], font, 16.0f, kTextColor);
            }
        }
    }

    SlateSize EditorDockWindow::MeasureContent() noexcept
    {
        float titleWidth = 0.0f;
        for (const auto& label : m_labels)
        {
            if (label)
            {
                titleWidth += label->Measure().Width + 2 * kInset;
            }
        }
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
        float x = bounds.X;
        for (std::size_t index = 0; index < m_labels.size(); ++index)
        {
            const auto& label = m_labels[index];
            const auto width = label ? std::min(bounds.X + bounds.Width - x,
                label->GetDesiredSize().Width + 2 * kInset) : 0.0f;
            m_tabButtons[index] = SlateRect
            {
                x, bounds.Y, width, headerHeight,
            };
            x += width;
        }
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

    bool EditorDockWindow::SelectTab(float x, float y) noexcept
    {
        for (std::size_t index = 0; index < m_tabButtons.size(); ++index)
        {
            if (m_tabButtons[index].Contains(x, y) && index != m_activeTab)
            {
                m_activeTab = index;
                return true;
            }
        }
        return false;
    }

    bool EditorDockWindow::IsSecondTabSelected() const noexcept
    {
        return m_activeTab == 1;
    }

    void EditorDockWindow::Paint(std::vector<SlateColorRect>& draws) const
    {
        Fill(draws, ToPixels(m_tabBar), kTabBarColor);
        for (std::size_t index = 0; index < m_labels.size(); ++index)
        {
            const auto button = ToPixels(m_tabButtons[index]);
            if (!m_labels[index] || button.IsEmpty())
            {
                continue;
            }

            if (index == m_activeTab)
            {
                Fill(draws, button, kTabColor);
                Fill(draws, RhiViewport
                {
                    button.X, button.Y + button.Height - 1, button.Width, 1,
                }, kActiveHandleColor);
            }
            if (button.Width > kInset && button.Height > 5)
            {
                PaintLabel(draws, *m_labels[index], button, button.Y + 5);
            }
        }
    }

    void EditorRegion::Configure(int kind)
    {
        if (kind < static_cast<int>(Kind::Outliner) || kind > static_cast<int>(Kind::Project))
        {
            throw std::invalid_argument("Invalid editor region kind.");
        }

        m_kind = static_cast<Kind>(kind);
    }

    EditorRegion::Kind EditorRegion::GetKind() const noexcept
    {
        return m_kind;
    }

    void EditorRegion::Prepare(const std::shared_ptr<FontFace>& font)
    {
        m_font = font;
    }

    void EditorRegion::SetRow(std::size_t index, String text)
    {
        text = GetDisplayText(text, *m_font);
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

    std::optional<std::size_t> EditorRegion::GetRowAt(float x, float y, std::size_t rowCount) const noexcept
    {
        const auto bounds = ToPixels(GetBounds());
        const auto rowTop = bounds.Y + kFirstRowTop;
        if (!GetBounds().Contains(x, y) || y < rowTop)
        {
            return {};
        }

        const auto row = static_cast<std::size_t>(y - rowTop) / kRowHeight;
        return row < rowCount ? std::optional(row) : std::nullopt;
    }

    void EditorRegion::Paint(std::vector<SlateColorRect>& draws, std::optional<std::size_t> highlighted,
        const PropertiesEditor* properties) const
    {
        if (m_kind == Kind::Viewport)
        {
            return;
        }

        const auto bounds = ToPixels(GetBounds());
        constexpr float kLevel = 0.027f;
        Fill(draws, bounds, std::array<float, 4>
        {
            kLevel, kLevel, kLevel * 1.18f, 1,
        });

        if (bounds.Width <= kInset || bounds.Height <= kInset)
        {
            return;
        }

        const auto bottom = bounds.Y + bounds.Height;
        if (properties != nullptr)
        {
            const auto edited = properties->GetEditedField();
            const auto paintCell = [&](const SlateRect& rect, const TextBlock& text,
                const std::array<float, 4>* color, uint32_t inset = 4)
            {
                auto clip = ToPixels(rect);
                if (clip.Y >= bottom || clip.IsEmpty())
                {
                    return;
                }
                clip.Height = std::min(clip.Height, bottom - clip.Y);
                if (color != nullptr)
                {
                    Fill(draws, clip, *color);
                }
                PaintLabel(draws, text, clip, clip.Y + 3, inset);
            };

            std::size_t textIndex = 0;
            for (std::size_t row = 0; row < properties->GetRowCount(); ++row)
            {
                const auto layout = properties->GetRowLayout(GetBounds(), row);
                if (layout.Label.Y >= static_cast<float>(bottom))
                {
                    break;
                }
                check(textIndex < m_rows.size());
                const auto* headerColor = layout.Kind == PropertiesEditor::RowKind::Section ? &kInspectorSectionColor :
                    (layout.Kind == PropertiesEditor::RowKind::Inline ? &kInspectorHeaderColor : nullptr);
                paintCell(layout.Label, *m_rows[textIndex++], headerColor, headerColor ? 8 : 4);
                const auto count = properties->GetFieldCount(row);
                for (std::size_t column = 0; column < count; ++column)
                {
                    const PropertiesEditor::FieldIndex index{row, column};
                    const auto field = properties->GetFieldLayout(layout, index);
                    const auto& color = edited == index ? kRowHighlight : kFieldColor;
                    check(textIndex + 1 < m_rows.size());
                    if (const auto isChecked = properties->GetCheckboxValue(index))
                    {
                        PaintCheckbox(draws, field.Value, bottom, *isChecked);
                        textIndex += 2;
                        continue;
                    }
                    paintCell(field.Label, *m_rows[textIndex++], nullptr, 1);
                    paintCell(field.Value, *m_rows[textIndex++], &color);
                }
            }
            return;
        }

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

    void EditorWorkspace::AddActorProperty(int property)
    {
        m_inspector.AddProperty(property);
    }

    void EditorWorkspace::SetActorPropertyDrawer(int property, int selectionKind,
        const SharedRef<InspectorDrawerLayout>& layout)
    {
        m_inspector.SetDrawer(property, selectionKind, layout->GetFields());
    }

    void EditorWorkspace::Install(const SharedRef<Widget>& root, const SharedRef<EditorRegion>& outliner,
        const SharedRef<EditorRegion>& viewport, const SharedRef<EditorRegion>& properties,
        const SharedRef<EditorRegion>& project, const EditorProjectPath& projectRoot)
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

        auto* viewportDock = dynamic_cast<EditorDockWindow*>(viewport->GetParent());
        if (root->GetParent() != nullptr || s_pendingWorkspace || viewportDock == nullptr ||
            !containsRegion(*outliner, EditorRegion::Kind::Outliner) ||
            !containsRegion(*viewport, EditorRegion::Kind::Viewport) ||
            !containsRegion(*properties, EditorRegion::Kind::Properties) ||
            !containsRegion(*project, EditorRegion::Kind::Project))
        {
            throw std::logic_error("The editor requires one detached layout containing its outliner, viewport and properties.");
        }

        s_pendingWorkspace = std::make_unique<WorkspaceOverlay>(root, outliner, viewport, viewportDock->AsRef(),
            properties, project, m_inspector, std::filesystem::path(projectRoot));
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
