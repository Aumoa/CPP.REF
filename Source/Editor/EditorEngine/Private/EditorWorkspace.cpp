#include "EditorWorkspace.h"
#include "ComponentInspector.h"
#include "EditorSelection.h"
#include "ScenePicking.h"
#include "CameraComponent.h"
#include "PrimitiveMeshes.h"
#include "StaticMeshComponent.h"
#include "TranslationGizmo.h"
#include "Engine.h"
#include "FontFace.h"
#include "RhiViewport.h"
#include "PlatformDefines.h"
#include "PropertiesEditor.h"
#include "PropertyDrawer.h"
#include "Splitter.h"
#include "Type.h"
#include "WeakPtr.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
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
            SharedRef<StaticMeshAsset> (*CreateMesh)();
            float Height = 0.0f;
        };
        constexpr ActorCreation kActorCreations[]
        {
            {
                u"Box", u"Create Box", primitives::CreateBox, 0.5f,
            },
            {
                u"Sphere", u"Create Sphere", primitives::CreateSphere, 0.5f,
            },
            {
                u"Plane", u"Create Plane", primitives::CreatePlane,
            },
            {
                u"Camera", u"Create Camera", nullptr,
            },
        };
        constexpr auto kDeleteMenuRow = std::size(kActorCreations);
        enum class MenuKind
        {
            Outliner,
            AddComponent,
            RemoveComponent,
        };

        struct WorkspaceMenu
        {
            RhiViewport Bounds;
            MenuKind Kind;
            WeakPtr<Component> ComponentTarget;
        };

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

        std::vector<std::shared_ptr<FontFace>> LoadEditorFallbackFonts()
        {
            std::vector<std::filesystem::path> paths;
#if PLATFORM_WINDOWS
            wchar_t* systemRoot = nullptr;
            std::size_t length = 0;
            const auto result = _wdupenv_s(&systemRoot, &length, L"SystemRoot");
            const std::unique_ptr<wchar_t, decltype(&std::free)> windows(systemRoot, &std::free);
            if (result == 0 && windows)
            {
                const auto fonts = std::filesystem::path(windows.get()) / "Fonts";
                paths = {fonts / "malgun.ttf", fonts / "meiryo.ttc", fonts / "msyh.ttc"};
            }
#elif PLATFORM_MACOS
            paths = {"/System/Library/Fonts/AppleSDGothicNeo.ttc", "/System/Library/Fonts/PingFang.ttc",
                "/System/Library/Fonts/ヒラギノ角ゴシック W3.ttc"};
#elif PLATFORM_LINUX
            paths = {"/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
                "/usr/share/fonts/truetype/nanum/NanumGothic.ttf",
                "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc"};
#endif
            std::vector<std::shared_ptr<FontFace>> fonts;
            for (const auto& path : paths)
            {
                std::error_code error;
                if (std::filesystem::is_regular_file(path, error))
                {
                    try
                    {
                        fonts.push_back(std::make_shared<FontFace>(path));
                    }
                    catch (const std::runtime_error&)
                    {
                        // System font files are optional.
                    }
                }
            }
            return fonts;
        }

        String GetDisplayText(const String& text, const FontFace& font,
            std::span<const std::shared_ptr<FontFace>> fallbackFonts)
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
                    (scalar >= 0xd800 && scalar <= 0xdfff) ||
                    (!font.HasGlyph(scalar) && std::ranges::none_of(fallbackFonts, [scalar](const auto& fallback)
                    {
                        return fallback->HasGlyph(scalar);
                    })));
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
            const RhiViewport& clip, uint32_t y, int32_t inset = kInset)
        {
            for (const auto& glyph : text.Paint(static_cast<int32_t>(clip.X) + inset, static_cast<int32_t>(y)))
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

        void PrepareTree(Widget& widget, const std::shared_ptr<FontFace>& font,
            std::span<const std::shared_ptr<FontFace>> fallbackFonts)
        {
            if (auto* region = dynamic_cast<EditorRegion*>(&widget))
            {
                region->Prepare(font, fallbackFonts);
            }
            else if (auto* dock = dynamic_cast<EditorDockWindow*>(&widget))
            {
                dock->Prepare(font);
            }
            if (auto* panel = dynamic_cast<Panel*>(&widget))
            {
                for (std::size_t index = 0; index < panel->GetChildCount(); ++index)
                {
                    PrepareTree(*panel->GetChild(index), font, fallbackFonts);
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
                const SharedRef<EditorRegion>& properties, const ActorInspector& inspector, bool openNewScene)
                : m_root(root)
                , m_outlinerRegion(outliner)
                , m_viewport(viewport)
                , m_viewportDock(viewportDock)
                , m_properties(properties)
                , m_inspector(inspector)
                , m_openNewScene(openNewScene)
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
                PrepareTree(*m_root, font, LoadEditorFallbackFonts());
                m_root->Measure();
                m_noCameraLabel = MakeShared<TextBlock>(String(u"No camera"), font, 16.0f, kTextColor);
                m_propertiesEditor.AddHeading(String(u"No Actor selected"));

                if (!m_openNewScene)
                {
                    return;
                }

                const auto scene = engine.GetScene();
                m_gameScene = scene;
                const auto actor = scene->CreateActor();
                actor->SetName(String(u"Main Camera"));
                actor->GetTransform().Position = Vector3f(0.0f, 2.0f, 5.0f);
                m_gameCamera = actor->AddComponent<CameraComponent>();

                const auto box = scene->CreateActor();
                box->SetName(String(u"Box"));
                auto& boxTransform = box->GetTransform();
                boxTransform.Position = Vector3f(1.0f, 0.5f, 0.0f);
                boxTransform.Rotation = Quaternionf::FromAxisAngle(Vector3f(0.0f, 1.0f, 0.0f), -0.35f);
                box->AddComponent<StaticMeshComponent>()->SetMesh(primitives::CreateBox());

                for (std::size_t index = 0; index < kDeleteMenuRow; ++index)
                {
                    m_menuLabels[index] = MakeShared<TextBlock>(String(kActorCreations[index].Label), font, 16.0f, kTextColor);
                }
                m_menuLabels[kDeleteMenuRow] = MakeShared<TextBlock>(String(u"Delete Actor"), font, 16.0f, kTextColor);
                const auto* componentType = Component::StaticType();
                for (const auto* type : componentType->GetAssembly()->GetTypes())
                {
                    if (type != componentType && componentType->IsAssignableFrom(*type) && type->CanCreateInstance())
                    {
                        m_addComponentTypes.push_back(type);
                    }
                }
                std::ranges::sort(m_addComponentTypes, {}, [](const Type* type)
                {
                    return type->GetName().View();
                });
                for (const auto* type : m_addComponentTypes)
                {
                    m_addComponentLabels.push_back(MakeShared<TextBlock>(type->GetName(), font, 16.0f, kTextColor));
                }
                m_removeComponentLabel = MakeShared<TextBlock>(String(u"Remove Component"), font, 16.0f, kTextColor);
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
                    m_gizmo.FinishDrag(true);
                    m_gizmo.Hide();
                    CloseMenu();
                    m_root->Arrange(bounds);
                    if (const auto outliner = m_outlinerRegion.Lock())
                    {
                        outliner->ScrollRows(0);
                    }
                    m_paintDirty = true;
                    m_cursorDirty = true;
                }
            }

            virtual InputCapture HandleInput(std::span<const PlatformEvent> events) override
            {
                InputCapture capture
                {
                    .Keyboard = m_isLooking || m_propertiesEditor.GetEditedField().has_value(),
                    .Mouse = m_isLooking || m_editorClick || !m_captured.IsExpired(),
                };
                for (const auto& event : events)
                {
                    if (const auto* key = std::get_if<KeyEvent>(&event))
                    {
                        m_editKeys.SetDown(key->KeyCode, key->IsDown);
                    }

                    if (HandleGizmoInput(event, capture) || HandleMenuInput(event, capture))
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
                            m_outlinerFocused = false;
                            const auto properties = m_properties.Lock();
                            if (properties && m_propertiesEditor.GetTextField())
                            {
                                const auto hit = m_propertiesEditor.GetFieldAt(properties->GetBounds(), x, y);
                                if (hit && hit->Index == m_propertiesEditor.GetTextField())
                                {
                                    PlaceTextCaret(*properties, hit->Index, x, true);
                                    m_editorClick = true;
                                    capture.Mouse = true;
                                    capture.Keyboard = true;
                                    continue;
                                }
                            }

                            m_propertiesEditor.FinishEdit(false);
                            if (auto* splitter = FindSplitterHandle(*m_root, x, y); splitter && splitter->BeginDrag(x, y))
                            {
                                m_captured = splitter->AsRef().AsPtr();
                                capture.Mouse = true;
                                m_paintDirty = true;
                            }
                            else if (ClickTab(x, y) || ClickRegion(button->X, button->Y) ||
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
                    else if (const auto* wheel = std::get_if<MouseWheelEvent>(&event); wheel && m_pointer)
                    {
                        if (const auto outliner = m_outlinerRegion.Lock(); outliner &&
                            outliner->GetBounds().Contains(static_cast<float>(m_pointer->X), static_cast<float>(m_pointer->Y)))
                        {
                            const auto steps = static_cast<int>(std::round(wheel->Vertical * 3.0f));
                            m_paintDirty |= outliner->ScrollRows(-steps);
                            capture.Mouse = true;
                        }
                        else if (const auto properties = m_properties.Lock(); properties &&
                            properties->GetBounds().Contains(static_cast<float>(m_pointer->X), static_cast<float>(m_pointer->Y)))
                        {
                            if (!m_propertiesEditor.GetEditedField())
                            {
                                const bool scrolled = m_propertiesEditor.Scroll(properties->GetBounds(), -wheel->Vertical);
                                m_cursorDirty |= scrolled;
                                m_paintDirty |= scrolled;
                            }
                            capture.Mouse = true;
                        }
                    }
                    else if (const auto* focus = std::get_if<FocusEvent>(&event); focus && !focus->IsFocused)
                    {
                        FinishDrag(true);
                        m_gizmo.FinishDrag(true);
                        CloseMenu();
                        m_editKeys.Clear();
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
                            const bool shift = m_editKeys.IsDown(Key::LeftShift) || m_editKeys.IsDown(Key::RightShift);
                            m_propertiesEditor.HandleKey(key->KeyCode, shift, key->HasShortcutModifier);
                            capture.Keyboard = true;
                        }
                        else if (key->KeyCode == Key::Escape && !m_captured.IsExpired())
                        {
                            FinishDrag(true);
                            capture.Keyboard = true;
                        }
                        else if (m_outlinerFocused && m_captured.IsExpired())
                        {
                            capture.Keyboard |= HandleOutlinerKey(*key);
                        }
                    }
                    else if (const auto* composition = std::get_if<TextCompositionEvent>(&event))
                    {
                        m_propertiesEditor.SetComposition(composition->Text);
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

            virtual std::optional<TextInputArea> GetTextInputArea() const noexcept override
            {
                const auto properties = m_properties.Lock();
                const auto index = m_propertiesEditor.GetTextField();
                if (!properties || !index)
                {
                    return std::nullopt;
                }

                const auto row = m_propertiesEditor.GetRowLayout(properties->GetBounds(), index->Row);
                const auto field = m_propertiesEditor.GetFieldLayout(row, *index);
                return TextInputArea
                {
                    static_cast<int32_t>(field.Value.X + 4),
                    static_cast<int32_t>(field.Value.Y + field.Value.Height),
                };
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
                        const auto pointer = m_pointer && !m_isLooking && !m_menu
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

            bool HandleOutlinerKey(const KeyEvent& key)
            {
                const auto selected = m_selection.GetActor();
                switch (key.KeyCode)
                {
                case Key::F2:
                    if (selected && !key.IsRepeat)
                    {
                        m_propertiesEditor.BeginNameEdit();
                    }
                    return true;
                case Key::Delete:
                    if (selected && !key.IsRepeat)
                    {
                        RunMenuAction(kDeleteMenuRow);
                    }
                    return true;
                case Key::Up:
                case Key::Down:
                    if (!m_actors.empty())
                    {
                        const auto current = FindOutlinerRow(selected);
                        auto row = current.value_or(key.KeyCode == Key::Up ? m_actors.size() - 1 : 0);
                        if (current)
                        {
                            row = key.KeyCode == Key::Up ? row - (row != 0) : std::min(row + 1, m_actors.size() - 1);
                        }
                        if (row != current)
                        {
                            SelectActor(m_actors[row].Lock());
                        }
                    }
                    return true;
                default:
                    return false;
                }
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
                m_outlinerFocused = true;
                SelectOutlinerRow(*outliner, x, y);
                OpenMenu(button.X, button.Y, MenuKind::Outliner, kDeleteMenuRow + (m_selection.GetActor() ? 1 : 0));
                return true;
            }

            void OpenMenu(int32_t x, int32_t y, MenuKind kind, std::size_t rowCount, WeakPtr<Component> target = {})
            {
                const auto root = ToPixels(m_root->GetBounds());
                const uint32_t height = static_cast<uint32_t>(rowCount) * kRowHeight + 2 * kMenuPadding;
                if (rowCount == 0 || root.Width < kMenuWidth || root.Height < height)
                {
                    return;
                }

                m_menu = WorkspaceMenu
                {
                    .Bounds =
                    {
                        .X = std::min(static_cast<uint32_t>(x), root.Width - kMenuWidth),
                        .Y = std::min(static_cast<uint32_t>(y), root.Height - height),
                        .Width = kMenuWidth,
                        .Height = height,
                    },
                    .Kind = kind,
                    .ComponentTarget = std::move(target),
                };
                m_pointer = MouseMoveEvent{x, y};
                m_paintDirty = true;
            }

            std::optional<std::size_t> GetMenuRowAt(int32_t x, int32_t y) const noexcept
            {
                const auto& menu = m_menu->Bounds;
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
                        const auto kind = m_menu->Kind;
                        auto component = std::move(m_menu->ComponentTarget);
                        CloseMenu();
                        if (button->Button == MouseButton::Right)
                        {
                            // Let the regular right-click route hit-test the underlying panel.
                            return false;
                        }
                        if (button->Button == MouseButton::Left)
                        {
                            m_editorClick = true;
                            if (row)
                            {
                                RunPopupAction(kind, *row, component);
                            }
                        }
                    }
                    return true;
                }
                if (std::holds_alternative<MouseWheelEvent>(event))
                {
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
                return std::holds_alternative<TextInputEvent>(event) ||
                    std::holds_alternative<TextCompositionEvent>(event);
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
                if (item.CreateMesh)
                {
                    actor->GetTransform().Position[1] = item.Height;
                    actor->AddComponent<StaticMeshComponent>()->SetMesh(item.CreateMesh());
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

            void RunPopupAction(MenuKind kind, std::size_t row, const WeakPtr<Component>& component)
            {
                if (kind == MenuKind::Outliner)
                {
                    RunMenuAction(row);
                }
                else if (const auto actor = m_selection.GetActor())
                {
                    if (kind == MenuKind::AddComponent)
                    {
                        actor->AddComponent(*m_addComponentTypes[row]);
                    }
                    else
                    {
                        actor->RemoveComponent(component.Lock());
                    }
                    if (const auto selected = m_selection.GetActor())
                    {
                        RebuildProperties(selected);
                    }
                }
            }

            void PaintMenu()
            {
                if (!m_menu)
                {
                    return;
                }

                const auto& menu = m_menu->Bounds;
                Fill(m_draws, menu, kMenuBorder);
                Fill(m_draws, RhiViewport
                {
                    menu.X + 1, menu.Y + 1, menu.Width - 2, menu.Height - 2,
                }, kMenuBackground);
                const auto hover = m_pointer ? GetMenuRowAt(m_pointer->X, m_pointer->Y) : std::nullopt;
                const auto rowCount = (menu.Height - 2 * kMenuPadding) / kRowHeight;
                for (uint32_t index = 0; index < rowCount; ++index)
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
                    const auto& label = m_menu->Kind == MenuKind::Outliner ? m_menuLabels[index] :
                        (m_menu->Kind == MenuKind::AddComponent ? m_addComponentLabels[index] : m_removeComponentLabel);
                    PaintLabel(m_draws, *label, row, row.Y + 2, 8);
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

                CloseMenu();
                m_selection.SetActor(actor);
                m_gizmo.FinishDrag(true);
                m_gizmo.Hide();
                m_selectedName.reset();
                m_cursorDirty = true;
                m_paintDirty = true;
                RebuildProperties(actor);

                if (!actor)
                {
                    return;
                }

                if (const auto row = FindOutlinerRow(actor))
                {
                    if (const auto outliner = m_outlinerRegion.Lock())
                    {
                        outliner->RevealRow(*row);
                    }
                }

                m_selectedName = actor->GetName();
            }

            void RebuildProperties(const SharedPtr<Actor>& actor)
            {
                m_propertiesEditor.FinishEdit(true);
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

                m_componentRevision = actor->GetComponentRevision();
                const bool isCamera = static_cast<bool>(actor->GetComponent<CameraComponent>());
                m_inspector.Build(m_propertiesEditor, m_drawers, actor, isCamera);
                m_componentInspector.Build(m_propertiesEditor, m_drawers, *actor);
                m_propertiesEditor.AddButton(String(u"Add Component"));
            }

            bool ClickSceneView(int32_t x, int32_t y)
            {
                const auto region = m_viewport.Lock();
                if (!IsSceneView() || !region)
                {
                    return false;
                }

                const auto viewport = ToPixels(region->GetBounds());
                if (x < 0 || y < 0 ||
                    static_cast<uint32_t>(x) < viewport.X || static_cast<uint32_t>(x) >= viewport.X + viewport.Width ||
                    static_cast<uint32_t>(y) < viewport.Y || static_cast<uint32_t>(y) >= viewport.Y + viewport.Height)
                {
                    return false;
                }

                if (const auto scene = m_gameScene.Lock())
                {
                    if (const auto selected = m_selection.GetActor(); selected && m_gizmo.BeginDrag(selected, Vector2f(x, y)))
                    {
                        return true;
                    }

                    const auto view = m_sceneCamera.CreateRenderView(m_scenePose, viewport);
                    const auto actor = PickSceneActor(*scene, view, x, y);
                    if (actor && !FindOutlinerRow(actor))
                    {
                        RebuildOutliner(*scene);
                    }
                    SelectActor(actor);
                }
                return true;
            }

            void PlaceTextCaret(const EditorRegion& region, PropertiesEditor::FieldIndex index, float x, bool alreadyFocused)
            {
                const auto row = m_propertiesEditor.GetRowLayout(region.GetBounds(), index.Row);
                const auto layout = m_propertiesEditor.GetFieldLayout(row, index);
                const auto offset = region.FindTextCaret(m_propertiesEditor.GetTextEditBuffer(), layout.Value.X,
                    x, alreadyFocused);
                m_propertiesEditor.PlaceTextCaret(offset);
            }

            bool ClickRegion(int32_t mouseX, int32_t mouseY)
            {
                const auto x = static_cast<float>(mouseX);
                const auto y = static_cast<float>(mouseY);
                if (const auto outliner = m_outlinerRegion.Lock(); outliner && outliner->GetBounds().Contains(x, y))
                {
                    m_outlinerFocused = true;
                    SelectOutlinerRow(*outliner, x, y);
                    return true;
                }

                if (const auto properties = m_properties.Lock(); properties && properties->GetBounds().Contains(x, y))
                {
                    const auto& bounds = properties->GetBounds();
                    if (const auto action = m_propertiesEditor.GetActionAt(bounds, x, y))
                    {
                        const auto layout = m_propertiesEditor.GetRowLayout(bounds, *action);
                        if (layout.Kind == PropertiesEditor::RowKind::Button)
                        {
                            OpenMenu(mouseX, mouseY, MenuKind::AddComponent, m_addComponentTypes.size());
                        }
                        else if (const auto component = m_componentInspector.GetComponentAt(*action))
                        {
                            OpenMenu(mouseX, mouseY, MenuKind::RemoveComponent, 1, component);
                        }
                    }
                    else if (const auto field = m_propertiesEditor.GetFieldAt(bounds, x, y))
                    {
                        m_propertiesEditor.BeginEdit(field->Index, field->IsLabel ? std::optional(mouseX) : std::nullopt);
                        if (m_propertiesEditor.GetTextField())
                        {
                            PlaceTextCaret(*properties, field->Index, x, false);
                        }
                    }
                    return true;
                }

                return false;
            }

            void RefreshProperties()
            {
                if (const auto actor = m_selection.GetActor())
                {
                    if (m_componentRevision != actor->GetComponentRevision())
                    {
                        RebuildProperties(actor);
                        m_cursorDirty = true;
                    }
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
            WeakPtr<Splitter> m_captured;
            std::vector<WeakPtr<Actor>> m_actors;
            EditorSelection m_selection;
            TranslationGizmo m_gizmo;
            std::optional<String> m_selectedName;
            ActorInspector m_inspector;
            ComponentInspector m_componentInspector;
            uint64_t m_componentRevision = 0;
            bool m_openNewScene;
            WeakPtr<Scene> m_gameScene;
            WeakPtr<const CameraComponent> m_gameCamera;
            SharedPtr<TextBlock> m_noCameraLabel;
            std::array<SharedPtr<TextBlock>, kDeleteMenuRow + 1> m_menuLabels;
            std::vector<const Type*> m_addComponentTypes;
            std::vector<SharedPtr<TextBlock>> m_addComponentLabels;
            SharedPtr<TextBlock> m_removeComponentLabel;
            std::optional<WorkspaceMenu> m_menu;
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
            PropertyDrawerRegistry m_drawers;
            PropertiesEditor m_propertiesEditor;
            std::vector<SlateColorRect> m_draws;
            std::optional<MouseMoveEvent> m_pointer;
            MouseCursor m_cursor = MouseCursor::Arrow;
            bool m_cursorDirty = true;
            KeyboardState m_editKeys;
            bool m_outlinerFocused = false;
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
        if (kind < static_cast<int>(Kind::Outliner) || kind > static_cast<int>(Kind::Properties))
        {
            throw std::invalid_argument("Invalid editor region kind.");
        }

        m_kind = static_cast<Kind>(kind);
    }

    EditorRegion::Kind EditorRegion::GetKind() const noexcept
    {
        return m_kind;
    }

    void EditorRegion::Prepare(const std::shared_ptr<FontFace>& font,
        std::span<const std::shared_ptr<FontFace>> fallbackFonts)
    {
        m_font = font;
        m_fallbackFonts.assign(fallbackFonts.begin(), fallbackFonts.end());
        if (m_kind == Kind::Properties)
        {
            m_caretPrefix = MakeShared<TextBlock>(String(), m_font, 16.0f, kTextColor, m_fallbackFonts);
        }
    }

    void EditorRegion::SetRow(std::size_t index, String text)
    {
        text = GetDisplayText(text, *m_font, m_fallbackFonts);
        check(index <= m_rows.size());
        if (index == m_rows.size())
        {
            m_rows.emplace_back(MakeShared<TextBlock>(std::move(text), m_font, 16.0f, kTextColor, m_fallbackFonts));
        }
        else
        {
            m_rows[index]->SetText(std::move(text));
        }
    }

    void EditorRegion::ClearRows() noexcept
    {
        m_rows.clear();
        m_firstVisibleRow = 0;
        m_textScroll = 0;
    }

    std::size_t EditorRegion::GetVisibleRowCount() const noexcept
    {
        const auto height = ToPixels(GetBounds()).Height;
        return height > kFirstRowTop ? std::max(1u, (height - kFirstRowTop) / kRowHeight) : 1;
    }

    bool EditorRegion::ScrollRows(int rows) noexcept
    {
        const auto previous = m_firstVisibleRow;
        const auto visible = GetVisibleRowCount();
        const auto limit = m_rows.size() > visible ? m_rows.size() - visible : 0;
        m_firstVisibleRow = static_cast<std::size_t>(std::clamp(
            static_cast<int64_t>(previous) + rows, int64_t{0}, static_cast<int64_t>(limit)));
        return previous != m_firstVisibleRow;
    }

    bool EditorRegion::RevealRow(std::size_t row) noexcept
    {
        const auto previous = m_firstVisibleRow;
        const auto visible = GetVisibleRowCount();
        if (row < previous)
        {
            m_firstVisibleRow = row;
        }
        else if (row - previous >= visible)
        {
            m_firstVisibleRow = row - visible + 1;
        }
        return previous != m_firstVisibleRow;
    }

    std::optional<std::size_t> EditorRegion::GetRowAt(float x, float y, std::size_t rowCount) const noexcept
    {
        const auto bounds = ToPixels(GetBounds());
        const auto rowTop = bounds.Y + kFirstRowTop;
        if (!GetBounds().Contains(x, y) || y < rowTop)
        {
            return {};
        }

        const auto row = m_firstVisibleRow + static_cast<std::size_t>(y - rowTop) / kRowHeight;
        return row < rowCount ? std::optional(row) : std::nullopt;
    }

    std::size_t EditorRegion::FindTextCaret(std::u16string_view text, float fieldX, float clickX, bool alreadyFocused) const
    {
        const auto target = clickX - fieldX - 4 + static_cast<float>(alreadyFocused ? m_textScroll : 0);
        const auto measure = [&](std::size_t offset)
        {
            m_caretPrefix->SetText(GetDisplayText(String(text.substr(0, offset)), *m_font, m_fallbackFonts));
            return m_caretPrefix->GetSize()[0];
        };
        const auto splitsSurrogate = [&](std::size_t offset)
        {
            return offset != 0 && offset < text.size() &&
                text[offset - 1] >= 0xd800 && text[offset - 1] <= 0xdbff &&
                text[offset] >= 0xdc00 && text[offset] <= 0xdfff;
        };

        std::size_t first = 0;
        auto last = text.size();
        while (first < last)
        {
            auto start = first + (last - first) / 2;
            if (splitsSurrogate(start))
            {
                --start;
            }
            auto end = start + 1;
            if (splitsSurrogate(end))
            {
                ++end;
            }

            if (target < (measure(start) + measure(end)) * 0.5f)
            {
                last = start;
            }
            else
            {
                first = end;
            }
        }
        return first;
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
                const std::array<float, 4>* color, int32_t inset = 4, bool focused = false, bool textEditing = false)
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
                if (!focused || clip.Height < 5)
                {
                    PaintLabel(draws, text, clip, clip.Y + 3, inset);
                    return;
                }

                constexpr std::array<float, 4> kFocusColor
                {
                    0.23f, 0.50f, 0.84f, 1.0f,
                };
                Fill(draws, RhiViewport{clip.X, clip.Y + clip.Height - 1, clip.Width, 1}, kFocusColor);

                int32_t beforeComposition = 0;
                auto advance = static_cast<int32_t>(std::lround(text.GetSize()[0]));
                bool hasComposition = false;
                if (textEditing)
                {
                    const auto decoration = properties->GetTextEditDecoration();
                    const auto measure = [&](std::u16string_view prefix)
                    {
                        m_caretPrefix->SetText(GetDisplayText(String(prefix), *m_font, m_fallbackFonts));
                        return static_cast<int32_t>(std::lround(m_caretPrefix->GetSize()[0]));
                    };
                    if (decoration.IsSelected && advance > 0)
                    {
                        const auto selection = std::min(inset + advance, static_cast<int32_t>(clip.Width) - 1);
                        if (selection > inset)
                        {
                            Fill(draws, RhiViewport{clip.X + static_cast<uint32_t>(inset), clip.Y + 2,
                                static_cast<uint32_t>(selection - inset), clip.Height - 4}, kRowHighlight);
                        }
                    }
                    else
                    {
                        advance = measure(decoration.BeforeCaret);
                        hasComposition = !decoration.Composition.empty();
                        if (hasComposition)
                        {
                            beforeComposition = advance;
                            auto throughComposition = std::u16string(decoration.BeforeCaret);
                            throughComposition.append(decoration.Composition);
                            advance = measure(throughComposition);
                        }
                    }
                }

                const auto caret = std::clamp(inset + advance, 0, static_cast<int32_t>(clip.Width) - 1);
                if (textEditing)
                {
                    m_textScroll = inset + advance - caret;
                }
                PaintLabel(draws, text, clip, clip.Y + 3, caret - advance);
                if (hasComposition)
                {
                    const auto start = std::max(0, caret - (advance - beforeComposition));
                    if (start < caret)
                    {
                        Fill(draws, RhiViewport{clip.X + static_cast<uint32_t>(start), clip.Y + clip.Height - 4,
                            static_cast<uint32_t>(caret - start), 1}, kTextColor);
                    }
                }
                if (!properties->IsDragging())
                {
                    Fill(draws, RhiViewport{clip.X + static_cast<uint32_t>(caret), clip.Y + 2, 1, clip.Height - 5}, kTextColor);
                }
            };

            std::size_t textIndex = 0;
            for (std::size_t row = 0; row < properties->GetRowCount(); ++row)
            {
                const auto layout = properties->GetRowLayout(GetBounds(), row);
                if (layout.Label.Y >= static_cast<float>(bottom))
                {
                    break;
                }
                if (layout.Label.Y < static_cast<float>(bounds.Y))
                {
                    textIndex += 1 + 2 * properties->GetFieldCount(row);
                    continue;
                }
                check(textIndex < m_rows.size());
                using RowKind = PropertiesEditor::RowKind;
                const auto* headerColor = layout.Kind == RowKind::Section || layout.Kind == RowKind::ComponentSection ?
                    &kInspectorSectionColor : (layout.Kind == RowKind::Inline ? &kInspectorHeaderColor : nullptr);
                const auto& label = *m_rows[textIndex++];
                if (layout.Kind == RowKind::Button)
                {
                    const auto inset = static_cast<int32_t>(std::max(4.0f, (layout.Label.Width - label.GetSize()[0]) * 0.5f));
                    paintCell(layout.Label, label, &kFieldColor, inset);
                }
                else
                {
                    paintCell(layout.Label, label, headerColor, headerColor ? 8 : 4);
                }
                if (layout.Kind == RowKind::ComponentSection)
                {
                    auto menu = ToPixels(layout.Content);
                    menu.Height = std::min(menu.Height, bottom - menu.Y);
                    Fill(draws, menu, kFieldColor);
                    if (menu.Width >= 12 && menu.Height >= 14)
                    {
                        const auto centerX = menu.X + menu.Width / 2;
                        const auto dotY = menu.Y + 12;
                        for (uint32_t x = centerX - 5; x <= centerX + 3; x += 4)
                        {
                            Fill(draws, RhiViewport{x, dotY, 2, 2}, kTextColor);
                        }
                    }
                }
                const auto count = properties->GetFieldCount(row);
                for (std::size_t column = 0; column < count; ++column)
                {
                    const PropertiesEditor::FieldIndex index{row, column};
                    const auto field = properties->GetFieldLayout(layout, index);
                    check(textIndex + 1 < m_rows.size());
                    if (const auto isChecked = properties->GetCheckboxValue(index))
                    {
                        PaintCheckbox(draws, field.Value, bottom, *isChecked);
                        textIndex += 2;
                        continue;
                    }
                    paintCell(field.Label, *m_rows[textIndex++], nullptr, 1);
                    paintCell(field.Value, *m_rows[textIndex++], &kFieldColor, 4, edited == index,
                        properties->GetTextField() == index);
                }
            }
            return;
        }

        auto top = bounds.Y + kFirstRowTop;
        for (std::size_t index = m_firstVisibleRow; index < m_rows.size() && top < bottom; ++index, top += kRowHeight)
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
        const SharedRef<EditorRegion>& viewport, const SharedRef<EditorRegion>& properties, bool openNewScene)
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
            !containsRegion(*properties, EditorRegion::Kind::Properties))
        {
            throw std::logic_error("The editor requires one detached layout containing its outliner, viewport and properties.");
        }

        s_pendingWorkspace = std::make_unique<WorkspaceOverlay>(root, outliner, viewport, viewportDock->AsRef(),
            properties, m_inspector, openNewScene);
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
