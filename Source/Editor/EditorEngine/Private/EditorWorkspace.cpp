#include "EditorWorkspace.h"
#include "AssetMetadata.h"
#include "AssetRegistry.h"
#include "BuildSettingsWindow.h"
#include "EditorWindowHost.h"
#include "GpuProfilerWindow.h"
#include "ConsoleWindow.h"
#include "Log.h"
#include "RenderSettingsWindow.h"
#include "ComponentInspector.h"
#include "DockLayout.h"
#include "EditorText.h"
#include "EditorSelection.h"
#include "EditHistory.h"
#include "SceneEdits.h"
#include "AssetEditor.h"
#include "ColorBlock.h"
#include "ScenePicking.h"
#include "SceneFile.h"
#include "CameraComponent.h"
#include "DirectionalLightComponent.h"
#include "PlayScene.h"
#include "NativeGamePlay.h"
#include "ScriptActorFactory.h"
#include "PlaySession.h"
#include "PlatformProcess.h"
#include "StaticMeshComponent.h"
#include "SkeletalMeshComponent.h"
#include "ViewportWindows.h"
#include "Engine.h"
#include "FontFace.h"
#include "GlyphOutline.h"
#include "PlatformDefines.h"
#include "RhiViewport.h"
#include "PropertiesEditor.h"
#include "PropertyDrawer.h"
#include "Splitter.h"
#include "Type.h"
#include "WeakPtr.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <numbers>
#include <stdexcept>
#include <ranges>
#include <string>
#include <utility>

namespace libe
{
    namespace
    {
        constinit PlaySessionFactory s_playSessionFactory = nullptr;
        constinit bool s_hasConflictingPlaySessions = false;

        constexpr uint32_t kInset = 12;
        constexpr uint32_t kToolbarHeight = 36;
        constexpr uint32_t kTabBarHeight = 30;
        constexpr std::array<float, 4> kTabDropColor
        {
            0.0f, 0.85f, 0.95f, 1.0f,
        };
        constexpr float kFirstRowTop = 8;
        constexpr uint32_t kRowHeight = 22;
        constexpr uint32_t kMenuWidth = 184;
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
            std::string_view Label;
            const char* MeshGuid;
            float Height = 0.0f;
            void (*Configure)(Actor&, const Transformf&) = nullptr;
        };

        void ConfigureCamera(Actor& actor, const Transformf& scenePose)
        {
            actor.SetTransform(scenePose);
            actor.AddComponent<CameraComponent>();
        }

        void ConfigureDirectionalLight(Actor& actor, const Transformf&)
        {
            actor.GetTransform().Rotation =
                Quaternionf::FromAxisAngle(Vector3f(0.0f, 1.0f, 0.0f), 0.65f) *
                Quaternionf::FromAxisAngle(Vector3f(1.0f, 0.0f, 0.0f), -0.55f);
            actor.AddComponent<DirectionalLightComponent>();
        }

        constexpr ActorCreation kActorCreations[]
        {
            {
                u"Box", "Create Box", "149344ad-a87f-45c9-bdf5-56beae41e9f6", 0.5f,
            },
            {
                u"Sphere", "Create Sphere", "6817a6ba-433f-498b-92cf-97ea454fc1dd", 0.5f,
            },
            {
                u"Plane", "Create Plane", "4eefa7e1-241d-4041-9933-1c2694855894",
            },
            {
                u"Camera", "Create Camera", nullptr, 0.0f, ConfigureCamera,
            },
            {
                u"Directional Light", "Create Directional Light", nullptr, 0.0f, ConfigureDirectionalLight,
            },
        };
        constexpr auto kDeleteMenuRow = std::size(kActorCreations);
        constexpr auto kParentMenuRow = kDeleteMenuRow + 1;
        enum class MenuKind
        {
            Outliner,
            AddComponent,
            RemoveComponent,
            Property,
            Tab,
            ActorParent,
            OpenScene,
        };

        enum class SceneCommand
        {
            New,
            Open,
            Save,
            SaveAs,
        };

        enum class MenuCommand
        {
            NewScene,
            OpenScene,
            OpenSelectedScene,
            SaveScene,
            SaveSceneAs,
            RefreshAssets,
            BuildSettings,
            RenameActor,
            DeleteActor,
            CreateActor,
            ShowWindow,
            Undo,
            Redo,
        };

        const String kOutlinerId(u"libe.outliner");
        const String kPropertiesId(u"libe.properties");
        const String kGameViewId(u"libe.game-view");
        const String kSceneViewId(u"libe.scene-view");
        const String kProjectId(u"libe.project");
        const String kBuildSettingsId(u"libe.build-settings");
        const String kRenderSettingsId(u"libe.render-settings");
        const String kConsoleId(u"libe.console");
        const String kGpuProfilerId(u"libe.gpu-profiler");

        struct MenuItem
        {
            std::string_view Label;
            MenuCommand Command;
            const String* WindowId = nullptr;
        };

        constexpr MenuItem kFileItems[]
        {
            {
                "New Scene", MenuCommand::NewScene,
            },
            {
                "Open Scene", MenuCommand::OpenScene,
            },
            {
                "Open Selected Scene", MenuCommand::OpenSelectedScene,
            },
            {
                "Save Scene", MenuCommand::SaveScene,
            },
            {
                "Save Scene As\u2026", MenuCommand::SaveSceneAs,
            },
            {
#if PLATFORM_MACOS
                "Refresh Assets (Cmd+R)", MenuCommand::RefreshAssets,
#else
                "Refresh Assets (Ctrl+R)", MenuCommand::RefreshAssets,
#endif
            },
            {
                "Build Settings", MenuCommand::BuildSettings,
            },
        };
        constexpr MenuItem kEditItems[]
        {
            {
                "Rename Actor", MenuCommand::RenameActor,
            },
            {
                "Delete Actor", MenuCommand::DeleteActor,
            },
            {
                "Undo", MenuCommand::Undo,
            },
            {
                "Redo", MenuCommand::Redo,
            },
        };
        constexpr auto kActorItems = []
        {
            std::array<MenuItem, std::size(kActorCreations)> items{};
            for (std::size_t row = 0; row < items.size(); ++row)
            {
                items[row] = MenuItem
                {
                    kActorCreations[row].Label, MenuCommand::CreateActor,
                };
            }
            return items;
        }();

        constexpr MenuItem kWindowItems[]
        {
            {
                "Outliner", MenuCommand::ShowWindow, &kOutlinerId,
            },
            {
                "Properties", MenuCommand::ShowWindow, &kPropertiesId,
            },
            {
                "Project", MenuCommand::ShowWindow, &kProjectId,
            },
            {
                "Scene View", MenuCommand::ShowWindow, &kSceneViewId,
            },
            {
                "Game View", MenuCommand::ShowWindow, &kGameViewId,
            },
            {
                "GPU Profiler", MenuCommand::ShowWindow, &kGpuProfilerId,
            },
            {
                "Rendering Settings", MenuCommand::ShowWindow, &kRenderSettingsId,
            },
            {
                "Console", MenuCommand::ShowWindow, &kConsoleId,
            },
        };

        struct MainMenu
        {
            std::string_view Label;
            std::span<const MenuItem> Items;
        };

        constexpr MainMenu kMainMenus[]
        {
            {
                "File", kFileItems,
            },
            {
                "Edit", kEditItems,
            },
            {
                "Actor", kActorItems,
            },
            {
                "Window", kWindowItems,
            },
        };

        constexpr uint16_t kMenuCommandStride = 32;

        constexpr uint16_t GetMenuCommandId(std::size_t menu, std::size_t row) noexcept
        {
            return static_cast<uint16_t>(menu * kMenuCommandStride + row + 1);
        }

        struct WorkspaceMenu
        {
            RhiViewport Bounds;
            MenuKind Kind;
            WeakPtr<Component> ComponentTarget;
            WeakPtr<EditorWindow> WindowTarget;
            std::size_t RowCount = 0;
            std::size_t FirstRow = 0;
        };

        struct SceneChoice
        {
            std::filesystem::path Path;
            SharedRef<TextBlock> Label;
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

        const std::shared_ptr<const GlyphOutline>& GetPlayIcon()
        {
            static const std::shared_ptr<const GlyphOutline> outline = []
            {
                const auto edge = [](std::array<float, 2> start, std::array<float, 2> end)
                {
                    return GlyphCurve
                    {
                        .Start = start,
                        .Control =
                        {
                            (start[0] + end[0]) * 0.5f, (start[1] + end[1]) * 0.5f,
                        },
                        .End = end,
                    };
                };
                auto triangle = std::make_shared<GlyphOutline>(GlyphOutline
                {
                    .Bounds =
                    {
                        0, 0, 1, 1,
                    },
                    .Curves =
                    {
                        edge({0, 1}, {0, 0}),
                        edge({0, 0}, {1, 0.5f}),
                        edge({1, 0.5f}, {0, 1}),
                    },
                });
                for (std::size_t band = 0; band < triangle->Bands.size(); ++band)
                {
                    // The vertical edge spans both halves; only one diagonal is active per band.
                    triangle->Bands[band] =
                    {
                        0, band < triangle->Bands.size() / 2 ? 1u : 2u,
                    };
                }
                return triangle;
            }();
            return outline;
        }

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

        const std::vector<std::shared_ptr<FontFace>>& GetEditorFallbackFonts()
        {
            static const auto fonts = LoadEditorFallbackFonts();
            return fonts;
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

        SlateGeometry GetWindowUiGeometry(const Widget& root) noexcept
        {
            const auto bounds = root.GetBounds();
            const auto& geometry = root.GetGeometry();
            return SlateGeometry
            {
                .LocalSize =
                {
                    bounds.X + bounds.Width, bounds.Y + bounds.Height,
                },
                .Origin =
                {
                    geometry.Origin.X - bounds.X * geometry.Scale,
                    geometry.Origin.Y - bounds.Y * geometry.Scale,
                },
                .Scale = geometry.Scale,
                .ClipRect = geometry.ClipRect,
            };
        }

        bool HitsWindowControl(const Widget& root, const SlateRect& rect, float x, float y) noexcept
        {
            const auto geometry = GetWindowUiGeometry(root);
            const SlatePoint point
            {
                x, y,
            };
            const auto local = geometry.RootToLocal(point);
            return geometry.Contains(point) && rect.Contains(local.X, local.Y);
        }

        TextInputArea ToTextInputArea(const Widget& widget, const SlateRect& rect, float inset) noexcept
        {
            const auto bounds = widget.GetBounds();
            const auto point = widget.GetGeometry().LocalToRoot(SlatePoint
            {
                rect.X - bounds.X + inset, rect.Y - bounds.Y + rect.Height,
            });
            return TextInputArea
            {
                static_cast<int32_t>(std::lround(point.X)), static_cast<int32_t>(std::lround(point.Y)),
            };
        }

        void Fill(SlatePaintContext& draws, const RhiViewport& bounds, const std::array<float, 4>& color)
        {
            if (!bounds.IsEmpty())
            {
                draws.AddLayoutRect(SlateColorRect
                {
                    .X = bounds.X,
                    .Y = bounds.Y,
                    .Width = bounds.Width,
                    .Height = bounds.Height,
                    .Color = color,
                });
            }
        }

        void PaintCheckbox(SlatePaintContext& draws, const SlateRect& rect, uint32_t bottom, bool isChecked)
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

        void PaintLabel(SlatePaintContext& draws, const TextBlock& text,
            const RhiViewport& clip, uint32_t y, int32_t inset = kInset)
        {
            auto context = draws.WithLayoutClip(SlateRect
            {
                static_cast<float>(clip.X), static_cast<float>(clip.Y),
                static_cast<float>(clip.Width), static_cast<float>(clip.Height),
            });
            text.Paint(context, context.GetLayoutGeometry(SlateRect
            {
                static_cast<float>(clip.X) + inset, static_cast<float>(y),
                static_cast<float>(clip.Width), static_cast<float>(clip.Height),
            }));
        }

        const EditorTabGroup* GetDockGroup(const EditorWindow& window) noexcept
        {
            const auto* host = dynamic_cast<const EditorWindowHost*>(window.GetParent());
            return host ? dynamic_cast<const EditorTabGroup*>(host->GetParent()) : nullptr;
        }

        EditorTabGroup* GetDockGroup(EditorWindow& window) noexcept
        {
            return const_cast<EditorTabGroup*>(GetDockGroup(std::as_const(window)));
        }

        EditorTabGroup* FindTabGroup(Widget& widget, float x, float y) noexcept
        {
            if (!widget.ContainsPoint(x, y))
            {
                return nullptr;
            }

            if (auto* dock = dynamic_cast<EditorTabGroup*>(&widget))
            {
                return dock;
            }

            if (auto* panel = dynamic_cast<Panel*>(&widget))
            {
                for (std::size_t index = 0; index < panel->GetChildCount(); ++index)
                {
                    if (auto* dock = FindTabGroup(*panel->GetChild(index), x, y))
                    {
                        return dock;
                    }
                }
            }

            return nullptr;
        }

        const std::shared_ptr<FontFace>& GetEditorFont()
        {
            static constexpr uint8_t kEditorFont[]
            {
#include <NotoSansRegular.inc>
            };
            static const auto font = std::make_shared<FontFace>(std::as_bytes(std::span(kEditorFont)));
            return font;
        }


        class TabTransition
        {
        public:
            explicit TabTransition(bool& changing)
                : m_changing(changing)
            {
                if (m_changing)
                {
                    throw std::logic_error("Cannot change a tab group from its window lifecycle callback.");
                }
                m_changing = true;
            }

            ~TabTransition()
            {
                m_changing = false;
            }

        private:
            bool& m_changing;
        };

        Splitter* FindSplitterHandle(Widget& widget, float x, float y) noexcept
        {
            if (!widget.ContainsPoint(x, y))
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
                if (auto* splitter = dynamic_cast<Splitter*>(panel); splitter && splitter->ContainsRect(splitter->GetHandleBounds(), x, y))
                {
                    return splitter;
                }
            }

            return nullptr;
        }

        class WorkspaceOverlay final : public EngineOverlay
        {
            struct FloatingWindow;
            struct ProjectAssetDrag;
            struct ProjectAssetClick
            {
                std::filesystem::path Path;
                std::string Guid;
                Vector2f Start;
                std::chrono::steady_clock::time_point PressedAt;
            };

            static constexpr auto kDoubleClickInterval = std::chrono::milliseconds(500);
            static constexpr float kAssetDragDistanceSquared = 25.0f;

        public:
            WorkspaceOverlay(const SharedRef<Widget>& root,
                const SharedRef<OutlinerWindow>& outliner, const SharedRef<PropertiesWindow>& properties,
                const SharedRef<SceneViewWindow>& sceneView, const SharedRef<GameViewWindow>& gameView,
                const SharedRef<ProjectBrowserWindow>& project,
                const ActorInspector& inspector, std::filesystem::path layoutPath, bool openNewScene,
                const SharedPtr<EditorBuildService>& buildService, SharedPtr<ScriptActorFactory> factory,
                SharedPtr<ScriptComponentInspectorBridge> componentInspectorBridge)
                : m_root(root)
                , m_outlinerRegion(outliner)
                , m_properties(properties)
                , m_sceneView(sceneView)
                , m_gameView(gameView)
                , m_project(project)
                , m_buildService(buildService)
                , m_assets(std::make_shared<AssetRegistry>(std::vector<std::filesystem::path>
                {
                    PlatformProcess::GetExecutablePath().parent_path() / "Assets", project->GetBrowser().GetRoot(),
                }, PlatformProcess::GetExecutablePath().parent_path() / "Shaders"))
                , m_scriptActorFactory(std::move(factory))
                , m_inspector(inspector)
                , m_sceneEdits(m_editHistory, m_scriptActorFactory.Get(), componentInspectorBridge.Get())
                , m_componentInspectorBridge(std::move(componentInspectorBridge))
                , m_layoutPath(std::move(layoutPath))
                , m_openNewScene(openNewScene)
            {
                m_assetEditorRegistry.RegisterOpenHandler(kSceneAssetType,
                    [this](const AssetMetadata&, const std::filesystem::path& path)
                    {
                        HandleSceneCommand(SceneCommand::Open, path);
                    });

                if (!m_layoutPath.empty())
                {
                    try
                    {
                        m_startupLayout = ReadDockLayout(m_layoutPath);
                    }
                    catch (const std::exception& error)
                    {
                        std::fprintf(stderr, "Could not read the editor layout: %s\n", error.what());
                    }
                }
            }

            std::optional<WindowPlacement> GetMainWindowPlacement() const noexcept
            {
                return m_startupLayout ? m_startupLayout->MainPlacement : std::nullopt;
            }

            virtual ~WorkspaceOverlay() override
            {
                StopPlay();
                m_root.Destroy();
                for (auto& group : m_detachedGroups)
                {
                    group.Destroy();
                }
            }

            void Prepare(Engine& engine)
            {
                m_engine = &engine;
                engine.SetSimulationScene(nullptr);
                m_mainApplication = &engine.GetApplication();
                m_scene = engine.GetScene();
                m_sceneEdits.SetAssets(m_assets);
                for (const auto* assembly : reflection::GetTargetAssemblies())
                {
                    m_drawers.RegisterAssembly(*assembly);
                    m_componentInspector.RegisterAssembly(*assembly);
                }
                m_root->Measure();
                const auto& font = GetEditorFont();
                m_playErrorLabel = MakeShared<TextBlock>(String(), font, 16.0f, kTextColor);
                m_gameView->Prepare(font);
                m_sceneView->Prepare(font);
                m_properties->Prepare();
                m_properties->GetEditor().AddHeading(String(u"No selection"));
                std::vector<SharedPtr<EditorTabGroup>> groups;
                CollectGroups(*m_root, groups);
                if (!groups.empty())
                {
                    m_renderSettingsWindow = MakeShared<RenderSettingsWindow>(engine, font);
                    groups.back()->Register(kRenderSettingsId, String(u"Rendering Settings"),
                        m_renderSettingsWindow.AsRef(), m_renderSettingsWindow->CreateContent());
                    m_console = MakeShared<ConsoleWindow>(font, GetEditorFallbackFonts());
                    auto* projectGroup = GetDockGroup(*m_project);
                    (projectGroup ? projectGroup : groups.back().Get())->Register(kConsoleId, String(u"Console"), m_console.AsRef());
                    m_gpuProfilerWindow = MakeShared<GpuProfilerWindow>(engine.GetGpuProfiler());
                    groups.back()->Register(kGpuProfilerId, String(u"GPU Profiler"),
                        m_gpuProfilerWindow.AsRef(), m_gpuProfilerWindow->CreateContent());
                }
                RestoreDockLayout();

                if (!m_openNewScene)
                {
                    return;
                }
                RefreshAssets();
                m_assetRevision = ReadAssetRevision();

                if (!RestoreLastScene())
                {
                    const auto scene = engine.GetScene();
                    scene->SetAssets(m_assets);
                    m_gameScene = scene;
                    PopulateDefaultScene(*scene);
                    m_savedScene = SerializeScene(*scene, m_scriptActorFactory.Get());
                    RebuildOutliner(*scene);
                }

                for (std::size_t index = 0; index < kDeleteMenuRow; ++index)
                {
                    const auto label = kActorCreations[index].Label;
                    m_menuLabels[index] = MakeShared<TextBlock>(String(std::u16string(label.begin(), label.end())),
                        font, 16.0f, kTextColor);
                }
                m_menuLabels[kDeleteMenuRow] = MakeShared<TextBlock>(String(u"Delete Actor"), font, 16.0f, kTextColor);
                m_menuLabels[kParentMenuRow] = MakeShared<TextBlock>(String(u"Set Parent…"), font, 16.0f, kTextColor);
                constexpr const char16_t* tabActions[]
                {
                    u"Close", u"Close Other Tabs", u"Close Tabs to the Right",
                };
                for (std::size_t index = 0; index < std::size(tabActions); ++index)
                {
                    m_tabMenuLabels[index] = MakeShared<TextBlock>(String(tabActions[index]), font, 16.0f, kTextColor);
                }
                RebuildComponentMenu(GetEditGameAssembly());
                m_removeComponentLabel = MakeShared<TextBlock>(String(u"Remove Component"), font, 16.0f, kTextColor);
            }

            void RebuildComponentMenu(const Assembly* gameAssembly)
            {
                m_addComponentTypes.clear();
                m_addComponentLabels.clear();
                const auto addTypes = [&](const Assembly& assembly)
                {
                    for (const auto* type : assembly.GetTypes())
                    {
                        if (IsSceneValueComponentType(*type) ||
                            type == StaticMeshComponent::StaticType() || type == SkeletalMeshComponent::StaticType())
                        {
                            m_addComponentTypes.push_back(type);
                        }
                    }
                };
                for (const auto* assembly : reflection::GetTargetAssemblies())
                {
                    addTypes(*assembly);
                }
                if (gameAssembly)
                {
                    addTypes(*gameAssembly);
                }
                std::ranges::sort(m_addComponentTypes, [](const Type* left, const Type* right)
                {
                    if (left->GetName() != right->GetName())
                    {
                        return left->GetName().View() < right->GetName().View();
                    }
                    return left->GetFullName().View() < right->GetFullName().View();
                });
                for (const auto* type : m_addComponentTypes)
                {
                    m_addComponentLabels.push_back(MakeShared<TextBlock>(type->GetName(), GetEditorFont(), 16.0f, kTextColor));
                }
            }

            virtual void OnMainWindowClose() noexcept override
            {
                if (m_refreshing)
                {
                    m_buildService->CancelPackage();
                }
                if (IsPackageModalOpen())
                {
                    m_buildSettings->CancelBuild();
                }
                StopPlay();
                if (m_layoutPath.empty())
                {
                    return;
                }

                try
                {
                    FinishDrag(true);
                    DockLayout layout
                    {
                        .Main = CaptureLayout(*m_root),
                        .Floating = {},
                        .MainPlacement = m_mainApplication->GetWindowPlacement(),
                    };
                    for (const auto& window : m_floatingWindows)
                    {
                        if (window->IsClosing || (!window->IsUtility && !FindGroup(*window->Root, true)))
                        {
                            continue;
                        }
                        if (const auto placement = window->Application.GetWindowPlacement())
                        {
                            layout.Floating.push_back(FloatingDockLayout
                            {
                                .Placement = *placement,
                                .Root = window->IsUtility ? DockLayoutNode
                                {
                                    .Tabs = {kBuildSettingsId},
                                } : CaptureLayout(*window->Root),
                            });
                        }
                    }
                    WriteDockLayout(m_layoutPath, layout);
                }
                catch (const std::exception& error)
                {
                    std::fprintf(stderr, "Could not save the editor layout: %s\n", error.what());
                }
            }

            virtual void Arrange(uint32_t width, uint32_t height, float dpiScale = 1) noexcept override
            {
                check(std::isfinite(dpiScale) && dpiScale > 0);
                m_outputWidth = width;
                m_outputHeight = height;
                m_dpiScale = dpiScale;
                const float logicalWidth = width / dpiScale;
                const float logicalHeight = height / dpiScale;
                const float menuHeight = std::min(logicalHeight, m_mainApplication->GetMenuBarHeight() / dpiScale);
                const float toolbarHeight = std::min(logicalHeight - menuHeight, static_cast<float>(kToolbarHeight));
                m_toolbarBounds = SlateRect
                {
                    .Y = menuHeight,
                    .Width = logicalWidth,
                    .Height = toolbarHeight,
                };
                const SlateRect bounds
                {
                    .Y = menuHeight + toolbarHeight,
                    .Width = logicalWidth,
                    .Height = logicalHeight - menuHeight - toolbarHeight,

                };
                const SlateGeometry geometry
                {
                    .LocalSize =
                    {
                        bounds.Width, bounds.Height,
                    },
                    .Origin =
                    {
                        0, bounds.Y * dpiScale,
                    },
                    .Scale = dpiScale,
                    .ClipRect =
                    {
                        0, 0, static_cast<float>(width), static_cast<float>(height),
                    },
                };
                if (m_root.Get() != nullptr && (m_root->GetBounds() != bounds || m_root->GetGeometry() != geometry))
                {
                    FinishDrag(true);
                    if (m_root->GetGeometry().Scale != dpiScale)
                    {
                        m_properties->GetEditor().FinishEdit(false);
                    }
                    CancelTabDrag();
                    CancelOutlinerDrag();
                    m_sceneView->ResetGizmo();
                    CloseMenu();
                    if (WantsMouseLook(*m_root))
                    {
                        m_sceneView->EndLook();
                    }
                    m_root->ArrangeGeometry(geometry, SlatePoint
                    {
                        bounds.X, bounds.Y,
                    });
                    m_pointer.reset();
                    m_paintDirty = true;
                    m_cursorDirty = true;
                }
            }

            virtual void RequestRedraw() noexcept override
            {
                // An edit can change a view in a different window, even one polled earlier.
                m_redrawRequested = true;
                for (auto& window : m_floatingWindows)
                {
                    window->RedrawRequested = true;
                }
            }

            virtual InputCapture HandleInput(std::span<const PlatformEvent> events) override
            {
                PollRefresh();
                CompactLayout(m_root);
                RestoreOpenedGroups();
                return HandleWindowInput(events, m_root, *m_mainApplication);
            }

            virtual bool HandleSimulationFailure(const SharedPtr<Scene>& scene, std::exception_ptr failure) override
            {
                if (m_playScene != scene)
                {
                    return false;
                }

                FailPlay("simulation tick", std::move(failure));
                return true;
            }

            InputCapture HandleWindowInput(std::span<const PlatformEvent> events, SharedPtr<Widget>& layout,
                const PlatformApplication& application)
            {
                m_inputLayout = &layout;
                m_inputApplication = &application;
                // Passive pointer movement only needs a redraw if hover feedback changes.
                if (!events.empty() && (m_editorClick || m_tabDrag || m_outlinerDrag || m_projectAssetDrag ||
                    !m_captured.IsExpired() || m_properties->GetEditor().IsDragging() || WantsMouseLook(*layout) ||
                    std::ranges::any_of(events, [](const PlatformEvent& event)
                    {
                        return !std::holds_alternative<MouseMoveEvent>(event);
                    })))
                {
                    RequestRedraw();
                }
                if (!events.empty() && m_pointerApplication != &application)
                {
                    CancelOutlinerDrag();
                    m_lastAssetClick.reset();
                    m_pointer.reset();
                    m_pointerApplication = &application;
                    CloseMenu();
                }

                InputCapture capture
                {
                    .Keyboard = WantsMouseLook(*layout) || BrowserHasFocus(*layout) ||
                        m_properties->GetEditor().GetEditedField().has_value(),
                    .Mouse = WantsMouseLook(*layout) || m_editorClick || m_tabDrag.has_value() ||
                        m_projectAssetDrag.has_value() || m_outlinerDrag.has_value() || !m_captured.IsExpired(),
                };
                std::optional<bool> playRequested;
                for (const auto& event : events)
                {
                    HandleGameViewFailure();
                    const auto* wheel = std::get_if<MouseWheelEvent>(&event);
                    if (wheel && wheel->Position)
                    {
                        m_pointer = wheel->Position;
                    }
                    const auto* button = std::get_if<MouseButtonEvent>(&event);
                    // Only the next press can complete the pair, even if another control consumes it.
                    std::optional<ProjectAssetClick> previousClick;
                    if (m_lastAssetClick && !std::holds_alternative<MouseMoveEvent>(event) &&
                        !std::holds_alternative<MouseDeltaEvent>(event))
                    {
                        previousClick = std::exchange(m_lastAssetClick, std::nullopt);
                    }
                    const bool hasPackageModal = IsPackageModalOpen();
                    if (m_playScene && m_gameViewApplication == &application)
                    {
                        const auto* focus = std::get_if<FocusEvent>(&event);
                        const bool canFocusGameView = button && button->IsDown && !hasPackageModal;
                        if (canFocusGameView)
                        {
                            m_gameViewKeyboardFocused = IsActiveTab(*m_gameView) && IsInLayout(*m_gameView, *layout) &&
                                (m_gameView->ContainsPoint(static_cast<float>(button->X), static_cast<float>(button->Y)) ||
                                    WantsGameMouseLook(*layout, application));
                        }
                        if ((focus && !focus->IsFocused) || (canFocusGameView && !m_gameViewKeyboardFocused))
                        {
                            m_gameViewKeyboardFocused = false;
                            m_gameView->CancelUiInput();
                            HandleGameViewFailure();
                        }
                        else if ((button && button->IsCanceled) || std::holds_alternative<WindowResizeEvent>(event))
                        {
                            m_gameView->CancelUiInput(false);
                            HandleGameViewFailure();
                        }
                        else if (button && !button->IsDown)
                        {
                            // Release a gameplay press even if editor UI owns the rest of this event.
                            if (auto viewport = m_playScene->GetGameViewport())
                            {
                                viewport->ReleaseGameplayMouseButton(button->Button);
                            }
                        }
                    }
                    if (hasPackageModal)
                    {
                        m_editorClick = false;
                        const auto* key = std::get_if<KeyEvent>(&event);
                        if ((key && key->KeyCode == Key::Escape && key->IsDown && !key->IsRepeat) ||
                            (button && button->Button == MouseButton::Left && button->IsDown && IsPackageModalHost(*layout) &&
                                HitsWindowControl(*layout, BuildSettingsWindow::GetCancelBounds(layout->GetBounds()),
                                    static_cast<float>(button->X), static_cast<float>(button->Y))))
                        {
                            m_buildSettings->CancelBuild();
                        }
                        continue;
                    }
                    if (const auto* menu = std::get_if<MenuCommandEvent>(&event); menu && &application == m_mainApplication)
                    {
                        CancelOutlinerDrag();
                        CloseMenu();
                        m_paintDirty |= m_project->GetBrowser().Blur();
                        m_properties->GetEditor().FinishEdit(false);
                        DispatchMenuCommand(menu->Command);
                        continue;
                    }
                    if (const auto* key = std::get_if<KeyEvent>(&event))
                    {
                        m_editKeys.SetDown(key->KeyCode, key->IsDown);
                        if (key->KeyCode == Key::F5 && !m_gameScene.IsExpired())
                        {
                            if (key->IsDown && !key->IsRepeat)
                            {
                                playRequested = !m_playScene;
                            }
                            capture.Keyboard = true;
                            continue;
                        }
                    }

                    if (HandleOutlinerDrag(event, capture) || HandleProjectAssetDrag(event, capture) || HandleTabDrag(event, capture))
                    {
                        continue;
                    }

                    if (HandleMenuInput(event, capture))
                    {
                        continue;
                    }

                    if (!m_playScene && IsSceneView() && m_sceneView->HandleGizmoInput(event, capture, m_sceneEdits))
                    {
                        RequestRedraw();
                        if (const auto* move = std::get_if<MouseMoveEvent>(&event))
                        {
                            m_pointer = *move;
                        }
                        else if (button && button->Button == MouseButton::Left && !button->IsDown)
                        {
                            m_pointer = MouseMoveEvent{button->X, button->Y};
                            m_editorClick = false;
                        }
                        continue;
                    }
                    if (&application == m_mainApplication && button && button->IsDown &&
                        !WantsMouseLook(*layout) && !WantsGameMouseLook(*layout, application) && m_captured.IsExpired())
                    {
                        const auto x = static_cast<float>(button->X);
                        const auto y = static_cast<float>(button->Y);
                        if (HitsWindowControl(*m_root, m_toolbarBounds, x, y))
                        {
                            CloseMenu();
                            capture.Mouse = true;
                            if (button->Button == MouseButton::Left && !m_gameScene.IsExpired() &&
                                HitsWindowControl(*m_root, GetPlayControl(), x, y))
                            {
                                playRequested = !m_playScene;
                            }
                            continue;
                        }
                    }
                    if (playRequested != false && RouteGameViewPointer(event, *layout, application))
                    {
                        capture.Mouse |= button || wheel || std::holds_alternative<MouseMoveEvent>(event);
                        capture.Keyboard |= std::holds_alternative<KeyEvent>(event) || std::holds_alternative<TextInputEvent>(event);
                        continue;
                    }

                    if (button && button->Button == MouseButton::Middle && button->IsDown && !WantsMouseLook(*layout))
                    {
                        const auto x = static_cast<float>(button->X);
                        const auto y = static_cast<float>(button->Y);
                        if (auto* dock = FindTabGroup(*m_inputLayout->Get(), x, y); dock && dock->HitsTabBar(x, y))
                        {
                            dock->CloseTab(x, y);
                            CollapseEmptyGroup(*dock, *m_inputLayout);
                            capture.Mouse = true;
                        }
                    }
                    else if (button && button->Button == MouseButton::Right)
                    {
                        if (button->IsDown)
                        {
                            m_paintDirty |= m_project->GetBrowser().Blur();
                        }
                        const bool wasLooking = WantsMouseLook(*layout);
                        if (!button->IsDown)
                        {
                            if (wasLooking)
                            {
                                m_sceneView->EndLook();
                            }
                        }
                        else if (!wasLooking && m_captured.IsExpired() && (OpenTabMenu(*button) || OpenOutlinerMenu(*button)))
                        {
                            capture.Mouse = true;
                            capture.Keyboard = true;
                            continue;
                        }
                        else if (IsSceneView() && m_captured.IsExpired() && m_sceneView->BeginLook(*button))
                        {
                            m_properties->GetEditor().FinishEdit(false);
                            m_pointer = MouseMoveEvent{button->X, button->Y};
                        }
                        capture.Keyboard |= wasLooking || WantsMouseLook(*layout);
                        capture.Mouse |= wasLooking || WantsMouseLook(*layout);
                    }
                    else if (button && button->Button == MouseButton::Left && !WantsMouseLook(*layout))
                    {
                        m_pointer = MouseMoveEvent{button->X, button->Y};
                        if (!button->IsDown)
                        {
                            if (m_properties->GetEditor().IsDragging())
                            {
                                m_properties->GetEditor().FinishEdit(false);
                            }
                            FinishDrag(false);
                            m_editorClick = false;
                        }
                        else if (m_captured.IsExpired() && *m_inputLayout)
                        {
                            const auto x = static_cast<float>(button->X);
                            const auto y = static_cast<float>(button->Y);
                            m_outlinerFocused = false;
                            auto& browser = m_project->GetBrowser();
                            if (!BrowserHasFocus(*layout) || !m_project->ContainsRect(browser.GetLayout().Search, x, y))
                            {
                                m_paintDirty |= browser.Blur();
                            }
                            const auto properties = m_properties;
                            if (IsInLayout(*properties, *layout) && IsActiveTab(*properties) && m_properties->GetEditor().GetTextField())
                            {
                                const auto hit = m_properties->GetEditor().GetFieldAt(*properties, x, y);
                                if (hit && !hit->IsLabel && hit->Index == m_properties->GetEditor().GetTextField())
                                {
                                    PlaceTextCaret(*properties, hit->Index, x, true);
                                    m_editorClick = true;
                                    capture.Mouse = true;
                                    capture.Keyboard = true;
                                    continue;
                                }
                            }

                            m_properties->GetEditor().FinishEdit(false);
                            if (auto* splitter = FindSplitterHandle(*m_inputLayout->Get(), x, y); splitter && splitter->BeginDrag(x, y))
                            {
                                m_captured = splitter->AsRef().AsPtr();
                                capture.Mouse = true;
                                m_paintDirty = true;
                            }
                            else if (m_console && IsActiveTab(*m_console) && IsInLayout(*m_console, *layout) &&
                                m_console->ContainsPoint(x, y))
                            {
                                m_console->Click(x, y);
                                m_editorClick = true;
                                capture.Mouse = true;
                            }
                            else if (BeginTabPress(x, y) || ClickRenderSettings(x, y) || ClickBuildSettings(x, y) ||
                                ClickProjectBrowser(x, y, previousClick) ||
                                ClickRegion(button->X, button->Y) ||
                                ClickSceneView(button->X, button->Y))
                            {
                                m_editorClick = true;
                                capture.Mouse = true;
                                capture.Keyboard |= BrowserHasFocus(*layout) ||
                                    m_properties->GetEditor().GetEditedField().has_value();
                            }
                        }
                    }
                    else if (const auto* delta = std::get_if<MouseDeltaEvent>(&event); delta && WantsMouseLook(*layout))
                    {
                        m_sceneView->RotateCamera(delta->X, delta->Y);
                    }
                    else if (const auto* move = std::get_if<MouseMoveEvent>(&event))
                    {
                        m_pointer = *move;
                        if (WantsMouseLook(*layout))
                        {
                            m_sceneView->RotateCamera(*move);
                        }
                        else if (auto splitter = m_captured.Lock())
                        {
                            m_paintDirty |= splitter->DragTo(static_cast<float>(move->X), static_cast<float>(move->Y));
                        }
                        else if (m_properties->GetEditor().IsDragging())
                        {
                            m_properties->GetEditor().DragTo(move->X);
                        }
                    }
                    else if (wheel && m_pointer)
                    {
                        const auto x = static_cast<float>(m_pointer->X);
                        const auto y = static_cast<float>(m_pointer->Y);
                        if (!WantsMouseLook(*layout))
                        {
                            const SlatePoint position
                            {
                                x, y,
                            };
                            if (layout->HasPendingLayout())
                            {
                                layout->Arrange(layout->GetBounds());
                            }
                            if (Widget::RoutePointerWheel(layout.AsRef(), position,
                                wheel->Horizontal, wheel->Vertical, wheel->IsPrecise))
                            {
                                if (m_outlinerDrag && m_outlinerDrag->IsActive)
                                {
                                    PreviewOutlinerDrop(x, y);
                                }
                                capture.Mouse = true;
                                m_paintDirty = true;
                                continue;
                            }
                        }
                        if (m_renderSettingsWindow && IsActiveTab(*m_renderSettingsWindow) &&
                            IsInLayout(*m_renderSettingsWindow, *layout) && m_renderSettingsWindow->ContainsPoint(x, y))
                        {
                            m_paintDirty |= m_renderSettingsWindow->Scroll(wheel->Vertical);
                            capture.Mouse = true;
                        }
                        else if (HitsBuildSettings(x, y))
                        {
                            m_paintDirty |= m_buildSettings->Scroll(wheel->Vertical);
                            capture.Mouse = true;
                        }
                        else if (IsActiveTab(*m_project) && IsInLayout(*m_project, *layout) &&
                            m_project->ContainsPoint(static_cast<float>(m_pointer->X), static_cast<float>(m_pointer->Y)))

                        {
                            m_paintDirty |= m_project->GetBrowser().Scroll(static_cast<float>(m_pointer->X),
                                static_cast<float>(m_pointer->Y), wheel->Vertical);
                            capture.Mouse = true;
                        }
                        else if (const auto outliner = m_outlinerRegion; IsInLayout(*outliner, *layout) && IsActiveTab(*outliner) &&
                            outliner->ContainsPoint(static_cast<float>(m_pointer->X), static_cast<float>(m_pointer->Y)))
                        {
                            capture.Mouse = true;
                        }
                        else if (const auto properties = m_properties; IsInLayout(*properties, *layout) && IsActiveTab(*properties) &&
                            properties->ContainsPoint(static_cast<float>(m_pointer->X), static_cast<float>(m_pointer->Y)))
                        {
                            if (!m_properties->GetEditor().GetEditedField())
                            {
                                const bool scrolled = m_properties->GetEditor().Scroll(properties->GetBounds(), -wheel->Vertical);
                                m_cursorDirty |= scrolled;
                                m_paintDirty |= scrolled;
                            }
                            capture.Mouse = true;
                        }
                    }
                    else if (const auto* focus = std::get_if<FocusEvent>(&event); focus && !focus->IsFocused)
                    {
                        FinishDrag(true);
                        if (m_tabDrag && m_tabDrag->SourceApplication == m_inputApplication)
                        {
                            CancelTabDrag();
                        }
                        m_sceneView->ResetGizmo();
                        CloseMenu();
                        m_editKeys.Clear();
                        m_outlinerFocused = false;
                        if (BrowserHasFocus(*layout))
                        {
                            m_paintDirty |= m_project->GetBrowser().Blur();
                        }
                        m_properties->GetEditor().FinishEdit(false);
                        m_editorClick = false;
                        if (WantsMouseLook(*layout))
                        {
                            m_sceneView->EndLook();
                        }
                        m_pointer.reset();
                    }
                    else if (const auto* key = std::get_if<KeyEvent>(&event); key && key->IsDown)
                    {
                        if (key->KeyCode == Key::Escape && (m_pendingSceneChange || m_sceneStatusIsError))
                        {
                            m_pendingSceneChange.reset();
                            SetSceneStatus(String());
                            capture.Keyboard = true;
                        }
                        if (WantsMouseLook(*layout))
                        {
                            if (key->KeyCode == Key::Escape)
                            {
                                m_sceneView->EndLook();
                            }
                        }
                        else if (key->KeyCode == Key::R && key->HasShortcutModifier)
                        {
                            if (!key->IsRepeat)
                            {
                                RequestRefresh();
                            }
                            capture.Keyboard = true;
                        }
                        else if (key->KeyCode == Key::S && key->HasShortcutModifier && !key->IsRepeat && !m_gameScene.IsExpired())
                        {
                            m_properties->GetEditor().FinishEdit(false);
                            m_project->GetBrowser().Blur();
                            const bool saveAs = m_editKeys.IsDown(Key::LeftShift) || m_editKeys.IsDown(Key::RightShift);
                            if (const auto editor = GetSelectedAssetEditor(); editor && !saveAs && !m_playScene)
                            {
                                editor->Save();
                            }
                            else
                            {
                                HandleSceneCommand(saveAs ? SceneCommand::SaveAs : SceneCommand::Save);
                            }
                            capture.Keyboard = true;
                        }
                        else if (BrowserHasFocus(*layout))
                        {
                            m_paintDirty |= m_project->GetBrowser().HandleKey(key->KeyCode);
                            capture.Keyboard = true;
                        }
                        else if (m_properties->GetEditor().GetEditedField())
                        {
                            const bool shift = m_editKeys.IsDown(Key::LeftShift) || m_editKeys.IsDown(Key::RightShift);
                            m_properties->GetEditor().HandleKey(key->KeyCode, shift, key->HasShortcutModifier);
                            capture.Keyboard = true;
                        }
                        else if (!m_playScene && key->HasShortcutModifier && !key->IsRepeat &&
                            (key->KeyCode == Key::Z || key->KeyCode == Key::Y))
                        {
                            const bool shift = m_editKeys.IsDown(Key::LeftShift) || m_editKeys.IsDown(Key::RightShift);
                            ApplyHistory(key->KeyCode == Key::Y || shift);
                            capture.Keyboard = true;
                        }
                        else if (!m_playScene && !key->IsRepeat && !key->HasShortcutModifier &&
                            !m_editKeys.IsDown(Key::LeftAlt) && !m_editKeys.IsDown(Key::RightAlt) &&
                            !m_menu && m_captured.IsExpired() && IsSceneView() && m_pointer &&
                            m_sceneView->ContainsPoint(static_cast<float>(m_pointer->X), static_cast<float>(m_pointer->Y)) &&
                            m_sceneView->HandleGizmoShortcut(key->KeyCode))
                        {
                            capture.Keyboard = true;
                        }
                        else if (key->KeyCode == Key::Escape && !m_captured.IsExpired())
                        {
                            FinishDrag(true);
                            capture.Keyboard = true;
                        }
                        else if (m_outlinerFocused && m_captured.IsExpired() && IsActiveTab(*m_outlinerRegion))
                        {
                            capture.Keyboard |= HandleOutlinerKey(*key);
                        }
                    }
                    else if (const auto* composition = std::get_if<TextCompositionEvent>(&event))
                    {
                        if (BrowserHasFocus(*layout))
                        {
                            m_paintDirty |= m_project->GetBrowser().SetComposition(composition->Text);
                        }
                        else
                        {
                            m_properties->GetEditor().SetComposition(composition->Text);
                        }
                    }
                    else if (const auto* text = std::get_if<TextInputEvent>(&event))
                    {
                        if (BrowserHasFocus(*layout))
                        {
                            m_paintDirty |= m_project->GetBrowser().HandleText(text->CodePoint);
                            capture.Keyboard = true;
                        }
                        else if (m_properties->GetEditor().GetEditedField())
                        {
                            m_properties->GetEditor().HandleText(text->CodePoint);
                        }
                    }
                }

                HandleGameViewFailure();
                if (!IsPackageModalOpen() && playRequested && *playRequested != static_cast<bool>(m_playScene))
                {
                    TogglePlay();
                }
                if (!events.empty() && m_mainApplication->HasWindow())
                {
                    UpdateNativeMenu();
                }
                if (m_cursorDirty || !events.empty())
                {
                    m_cursor = IsPackageModalOpen() ? MouseCursor::Arrow : ResolveMouseCursor();
                    m_cursorDirty = false;
                }
                if (IsPackageModalOpen())
                {
                    capture.Keyboard = true;
                    capture.Mouse = true;
                }
                return capture;
            }

            virtual std::optional<TextInputArea> GetTextInputArea() const noexcept override
            {
                return GetTextInputArea(*m_root);
            }

            std::optional<TextInputArea> GetTextInputArea(const Widget& root) const noexcept
            {
                if (IsPackageModalOpen())
                {
                    return std::nullopt;
                }
                if (BrowserHasFocus(root))
                {
                    const auto search = m_project->GetBrowser().GetLayout().Search;
                    return ToTextInputArea(*m_project, search, 5);
                }
                const auto properties = m_properties;
                const auto index = m_properties->GetEditor().GetTextField();
                if (!index || !IsInLayout(*properties, root) || !IsActiveTab(*properties))
                {
                    return std::nullopt;
                }

                const auto row = m_properties->GetEditor().GetRowLayout(properties->GetBounds(), index->Row);
                const auto field = m_properties->GetEditor().GetFieldLayout(row, *index);
                return ToTextInputArea(*properties, field.Value, 4);
            }

            virtual MouseCursor GetMouseCursor() const noexcept override
            {
                return m_cursor;
            }

            virtual bool WantsMouseLook() const noexcept override
            {
                return WantsMouseLook(*m_root) || WantsGameMouseLook(*m_root, *m_mainApplication);
            }

            virtual std::optional<MouseMoveEvent> GetMouseLookCapturePoint() const noexcept override
            {
                const auto viewport = GetGameMouseLookViewport(*m_root, *m_mainApplication);
                return viewport ? viewport->GetMouseLookCapturePoint() : std::nullopt;
            }

            bool WantsMouseLook(const Widget& root) const noexcept
            {
                return m_sceneView->IsLooking() && IsActiveTab(*m_sceneView) && IsInLayout(*m_sceneView, root);
            }

            bool WantsGameMouseLook(const Widget& root, const PlatformApplication& application) const noexcept
            {
                const auto viewport = GetGameMouseLookViewport(root, application);
                return viewport && viewport->GetMouseLookAnchor().has_value();
            }

            SharedPtr<GameViewport> GetGameMouseLookViewport(const Widget& root, const PlatformApplication& application) const noexcept
            {
                if (!m_playScene || m_gameViewApplication != &application ||
                    !IsActiveTab(*m_gameView) || !IsInLayout(*m_gameView, root))
                {
                    return nullptr;
                }

                return m_playScene->GetGameViewport();
            }

            virtual std::span<const OverlayView> UpdateViews(const InputState& input, float deltaTime) override
            {
                Arrange(m_outputWidth, m_outputHeight, m_dpiScale);
                if (m_gpuProfilerWindow)
                {
                    m_gpuProfilerWindow->Refresh();
                }
                RefreshProperties();
                if (m_root->HasPendingLayout())
                {
                    m_root->Arrange(m_root->GetBounds());
                    m_paintDirty = true;
                }
                m_paintDirty |= ConsumeLayoutPaintChange(*m_root);
                m_frameMode = UpdateWindowViews(*m_root, *m_mainApplication, input, deltaTime);
                if (m_frameMode == OverlayFrameMode::Idle && (m_redrawRequested || m_paintDirty || m_root->HasPendingPaint()))
                {
                    m_frameMode = OverlayFrameMode::Redraw;
                }
                m_redrawRequested = false;
                return m_views;
            }

            virtual OverlayFrameMode GetFrameMode() const noexcept override
            {
                return m_frameMode;
            }

            virtual SharedPtr<const Actor> GetOutlinedActor() const noexcept override
            {
                return m_playScene ? nullptr : m_selection.GetActor();
            }

            OverlayFrameMode UpdateWindowViews(const Widget& root, const PlatformApplication& application,
                const InputState& input, float deltaTime)
            {
                m_views.clear();
                if (m_console && IsActiveTab(*m_console) && IsInLayout(*m_console, root))
                {
                    m_console->Refresh();
                }
                const bool profiling = m_gpuProfilerWindow && IsActiveTab(*m_gpuProfilerWindow) &&
                    (&application == m_mainApplication || IsInLayout(*m_gpuProfilerWindow, root));
                auto mode = m_playScene || profiling ? OverlayFrameMode::Continuous : OverlayFrameMode::Idle;
                if (IsActiveTab(*m_sceneView) && IsInLayout(*m_sceneView, root))
                {
                    const auto pointer = m_pointerApplication == &application && m_pointer && !m_menu && !m_tabDrag
                        ? std::optional(Vector2f(m_pointer->X, m_pointer->Y)) : std::nullopt;
                    const auto selected = m_playScene ? nullptr : m_selection.GetActor();
                    bool changed = false;
                    const auto previousPosition = m_sceneView->GetCameraPose().Position;
                    const InputState noInput;
                    if (auto view = m_sceneView->UpdateView(IsPackageModalOpen() ? noInput : input,
                        deltaTime, selected, pointer, !m_playScene, changed))
                    {
                        if (!m_playScene && m_sceneView->IsAnimationPreviewPlaying())
                        {
                            mode = OverlayFrameMode::Continuous;
                        }
                        else if (mode == OverlayFrameMode::Idle && previousPosition != m_sceneView->GetCameraPose().Position)
                        {
                            mode = OverlayFrameMode::Redraw;
                        }
                        view->SnapExposure = !m_playScene && !m_sceneView->IsAnimationPreviewPlaying();
                        m_views.push_back(std::move(*view));
                    }
                    if (changed)
                    {
                        m_sceneView->InvalidatePaint();
                        m_paintDirty = true;
                    }
                }
                if (IsActiveTab(*m_gameView) && IsInLayout(*m_gameView, root))
                {
                    const auto scene = m_playScene ? m_playScene : m_gameScene.Lock();
                    m_gameViewApplication = &application;
                    bool changed = false;
                    if (auto view = m_gameView->UpdateView(scene, changed))
                    {
                        view->SnapExposure = !m_playScene;
                        m_views.push_back(std::move(*view));
                    }
                    if (changed)
                    {
                        m_gameView->InvalidatePaint();
                        m_paintDirty = true;
                    }
                }
                return mode;
            }

            virtual std::span<const SlateColorRect> Paint() override
            {
                if (m_paintDirty || m_root->HasPendingPaint() || m_playScene)
                {
                    PaintWindow(*m_root, *m_mainApplication, m_draws);
                    m_paintDirty = false;
                }
                return m_draws;
            }

            void PaintWindow(const Widget& root, const PlatformApplication& application, std::vector<SlateColorRect>& output)
            {
                output.clear();
                const auto windowGeometry = GetWindowUiGeometry(root);
                SlatePaintContext target(output, windowGeometry.ClipRect);
                auto draws = target.WithGeometry(windowGeometry, SlatePoint());
                m_outlinerRegion->GetTree()->SetSelectedItem(FindOutlinerItem(m_selection.GetActor()));
                root.PaintTree(draws);
                if (&application == m_mainApplication)
                {
                    PaintToolbar(draws);
                }
                if (m_projectAssetDrag && m_projectAssetDrag->Target == &application)
                {
                    auto bounds = m_sceneView->GetBounds();
                    if (const auto field = m_projectAssetDrag->MaterialField)
                    {
                        const auto& editor = m_properties->GetEditor();
                        const auto row = editor.GetRowLayout(m_properties->GetBounds(), field->Row);
                        bounds = editor.GetFieldLayout(row, *field).Value;
                    }
                    const auto viewport = ToPixels(bounds);
                    if (!viewport.IsEmpty())
                    {
                        Fill(draws, RhiViewport
                        {
                            viewport.X, viewport.Y, viewport.Width, 2,
                        }, kActiveHandleColor);
                    }
                }
                if (m_pointerApplication == &application)
                {
                    PaintMenu(draws);
                }
                if (m_tabDrag && m_tabDrag->MarkerApplication == &application)
                {
                    auto color = kTabDropColor;
                    if (m_tabDrag->ShowsSplit)
                    {
                        color[3] = 0.36f;
                    }
                    Fill(draws, ToPixels(m_tabDrag->Marker), color);
                }
                if ((m_refreshing || m_sceneStatusIsError || m_pendingSceneChange) && &application == m_mainApplication)
                {
                    const auto bounds = ToPixels(root.GetBounds());
                    constexpr uint32_t kBannerHeight = 28;
                    if (bounds.Width > 2 * kInset && bounds.Height > kBannerHeight + kInset)
                    {
                        const RhiViewport banner
                        {
                            bounds.X + kInset, bounds.Y + bounds.Height - kBannerHeight - kInset,
                            bounds.Width - 2 * kInset, kBannerHeight,
                        };
                        Fill(draws, banner, kMenuBackground);
                        PaintLabel(draws, m_project->GetBrowser().GetSceneStatusLabel(), banner, banner.Y + 5);
                    }
                }
                if (IsPackageModalOpen())
                {
                    constexpr std::array<float, 4> kModalShade
                    {
                        0.0f, 0.0f, 0.0f, 0.64f,
                    };
                    const SlateRect windowBounds
                    {
                        .Y = &application == m_mainApplication ? m_toolbarBounds.Y : 0.0f,
                        .Width = windowGeometry.LocalSize.Width,
                        .Height = windowGeometry.LocalSize.Height - (&application == m_mainApplication ? m_toolbarBounds.Y : 0.0f),
                    };
                    Fill(draws, ToPixels(windowBounds), kModalShade);
                    if (IsPackageModalHost(root))
                    {
                        m_buildSettings->PaintBuildModal(draws, root.GetBounds());
                    }
                }
            }

            virtual bool HasAdditionalWindows() const noexcept override
            {
                return !m_floatingWindows.empty() || IsPackageModalOpen() || m_refreshing;
            }

            virtual bool TickAdditionalWindows(float deltaTime) override
            {
                bool presented = false;
                if (m_scene.IsExpired())
                {
                    return false;
                }

                if (!m_floatingWindows.empty())
                {
                    RefreshProperties();
                }
                if (m_gpuProfilerWindow)
                {
                    m_gpuProfilerWindow->Refresh();
                }
                if (m_buildSettings)
                {
                    if (m_buildSettings->PollBuild())
                    {
                        RequestRedraw();
                        m_paintDirty = true;
                        if (m_mainApplication->HasWindow())
                        {
                            UpdateNativeMenu();
                        }
                    }
                    if (!m_buildSettingsHasWindow && !IsPackageModalOpen())
                    {
                        m_buildSettings.Reset();
                    }
                }
                const auto windowCount = m_floatingWindows.size();
                for (std::size_t index = 0; index < windowCount; ++index)
                {
                    auto& window = *m_floatingWindows[index];
                    if (!window.Application.PollEvents())
                    {
                        RequestRedraw();
                        if (m_outlinerDrag && m_outlinerDrag->Source == &window.Application)
                        {
                            CancelOutlinerDrag();
                        }
                        if (m_projectAssetDrag && m_projectAssetDrag->Source == &window.Application)
                        {
                            m_projectAssetDrag.reset();
                            m_editorClick = false;
                            m_paintDirty = true;
                        }
                        if (WantsMouseLook(*window.Root))
                        {
                            m_sceneView->EndLook();
                        }
                        if (!window.IsUtility)
                        {
                            DockClosedWindow(window);
                        }
                        window.IsClosing = true;
                        continue;
                    }

                    const auto surface = window.Application.GetWindowSurface();
                    const SlateRect bounds
                    {
                        .Width = surface.Width / surface.DpiScale,
                        .Height = surface.Height / surface.DpiScale,
                    };
                    const SlateGeometry geometry
                    {
                        .LocalSize =
                        {
                            bounds.Width, bounds.Height,
                        },
                        .Scale = surface.DpiScale,
                        .ClipRect =
                        {
                            0, 0, static_cast<float>(surface.Width), static_cast<float>(surface.Height),
                        },
                    };
                    if (window.Root->GetGeometry() != geometry)
                    {
                        if (WantsMouseLook(*window.Root))
                        {
                            m_sceneView->EndLook();
                        }
                        if (m_tabDrag && m_tabDrag->SourceApplication == &window.Application)
                        {
                            FinishDrag(true);
                            CancelTabDrag();
                        }
                        FinishDrag(true);
                        m_properties->GetEditor().FinishEdit(false);
                        CloseMenu();
                        window.Root->ArrangeGeometry(geometry);
                        window.RedrawRequested = true;
                        m_pointer.reset();
                    }

                    const auto events = window.Application.TakeEvents();
                    window.Input.BeginFrame();
                    window.Input.Apply(events);
                    if (!events.empty())
                    {
                        HandleWindowInput(events, window.Root, window.Application);
                        window.Application.SetMouseCursor(m_cursor);
                    }
                    window.Application.SetTextInputArea(GetTextInputArea(*window.Root));
                    CompactLayout(window.Root);
                    const auto viewport = GetGameMouseLookViewport(*window.Root, window.Application);
                    window.Application.SetMouseLook(surface.Width != 0 && surface.Height != 0 &&
                        (WantsMouseLook(*window.Root) || (viewport && viewport->GetMouseLookAnchor())),
                        viewport ? viewport->GetMouseLookCapturePoint() : std::nullopt);
                    if (!window.IsUtility && !FindGroup(*window.Root, true))
                    {
                        window.IsClosing = true;
                    }
                    if (!window.IsClosing && surface.Width != 0 && surface.Height != 0)
                    {
                        if (window.Root->HasPendingLayout())
                        {
                            window.Root->ArrangeGeometry(geometry);
                            window.RedrawRequested = true;
                        }
                        window.RedrawRequested |= window.Application.ConsumeRedrawRequest();
                        window.RedrawRequested |= ConsumeLayoutPaintChange(*window.Root);
                        const auto mode = UpdateWindowViews(*window.Root, window.Application, window.Input, deltaTime);
                        if (mode == OverlayFrameMode::Idle && !window.RedrawRequested && !window.Root->HasPendingPaint())
                        {
                            continue;
                        }
                        window.RedrawRequested = false;
                        PaintWindow(*window.Root, window.Application, window.Draws);
                        if (const auto scene = m_playScene ? m_playScene : m_scene.Lock())
                        {
                            const auto outlinedActor = GetOutlinedActor();
                            m_engine->SubmitWindowFrame(window.Renderer, CaptureRenderFrame(surface.Width, surface.Height, *scene,
                                m_views, window.Draws, outlinedActor.Get(), m_engine->GetRenderSettings(), deltaTime));
                            presented = true;
                        }
                    }
                }

                std::erase_if(m_floatingWindows, [&](const auto& window)
                {
                    if (!window->IsClosing)
                    {
                        return false;
                    }
                    if (m_tabDrag && m_tabDrag->SourceApplication == &window->Application)
                    {
                        CancelTabDrag();
                    }
                    if (m_pointerApplication == &window->Application)
                    {
                        m_pointerApplication = nullptr;
                        m_pointer.reset();
                        CloseMenu();
                    }
                    if (m_inputApplication == &window->Application)
                    {
                        m_inputApplication = m_mainApplication;
                        m_inputLayout = &m_root;
                        FinishDrag(true);
                        CancelTabDrag();
                    }
                    if (window->IsUtility)
                    {
                        m_buildSettingsHasWindow = false;
                        if (IsPackageModalOpen())
                        {
                            // The main window keeps the modal alive while the cancelled build drains.
                            static_cast<EditorWindowHost&>(*window->Root).RemoveChild(*m_buildSettings);
                            m_buildSettings->CancelBuild();
                            m_mainApplication->ActivateWindow();
                            m_paintDirty = true;
                        }
                        else
                        {
                            m_buildSettings.Reset();
                        }
                    }
                    return true;
                });
                return presented;
            }

        private:
            void PopulateDefaultScene(Scene& scene)
            {
                const auto actor = scene.CreateActor();
                actor->SetName(String(u"Main Camera"));
                actor->GetTransform().Position = Vector3f(0.0f, 2.0f, 5.0f);
                m_gameView->SetCamera(actor->AddComponent<CameraComponent>());

                const auto light = scene.CreateActor();
                light->SetName(String(u"Directional Light"));
                ConfigureDirectionalLight(*light, m_sceneView->GetCameraPose());
            }

            SlateRect GetPlayControl() const noexcept
            {
                constexpr float kButtonWidth = 36.0f;
                constexpr float kButtonHeight = 26.0f;
                if (m_toolbarBounds.Width < kButtonWidth || m_toolbarBounds.Height < kButtonHeight)
                {
                    return {};
                }

                return SlateRect
                {
                    .X = std::floor((m_toolbarBounds.Width - kButtonWidth) * 0.5f),
                    .Y = m_toolbarBounds.Y + (m_toolbarBounds.Height - kButtonHeight) * 0.5f,
                    .Width = kButtonWidth,
                    .Height = kButtonHeight,
                };
            }

            void PaintToolbar(SlatePaintContext& draws) const
            {
                Fill(draws, ToPixels(m_toolbarBounds), kTabBarColor);
                const auto button = ToPixels(GetPlayControl());
                if (button.IsEmpty())
                {
                    return;
                }

                const bool isPlaying = static_cast<bool>(m_playScene);
                Fill(draws, button, isPlaying ? kActiveHandleColor : kFieldColor);
                auto color = kTextColor;
                if (m_gameScene.IsExpired())
                {
                    color[3] = 0.45f;
                }
                constexpr uint32_t kIconSize = 12;
                draws.AddLayoutRect(SlateColorRect
                {
                    .X = button.X + (button.Width - kIconSize) / 2,
                    .Y = button.Y + (button.Height - kIconSize) / 2,
                    .Width = kIconSize,
                    .Height = kIconSize,
                    .Color = color,
                    .Outline = isPlaying ? nullptr : GetPlayIcon(),
                });

                const auto errorX = button.X + button.Width + kInset;
                const auto width = ToPixels(m_toolbarBounds).Width;
                if (!m_playErrorLabel->GetText().IsEmpty() && errorX < width)
                {
                    const RhiViewport error
                    {
                        .X = errorX,
                        .Y = button.Y,
                        .Width = width - errorX,
                        .Height = button.Height,
                    };
                    PaintLabel(draws, *m_playErrorLabel, error, error.Y + 4, 0);
                }
            }

            bool RouteGameViewPointer(const PlatformEvent& event, const Widget& layout, const PlatformApplication& application)
            {
                if (!m_playScene || m_gameViewApplication != &application || m_editorClick || !m_captured.IsExpired() ||
                    m_properties->GetEditor().IsDragging() || WantsMouseLook(layout) ||
                    !IsActiveTab(*m_gameView) || !IsInLayout(*m_gameView, layout))
                {
                    return false;
                }

                try
                {
                    const bool handledByUi = m_gameView->RouteUiInput(*m_playScene, event);
                    if (const auto* key = std::get_if<KeyEvent>(&event); key && m_gameViewKeyboardFocused)
                    {
                        if (auto viewport = m_playScene->GetGameViewport())
                        {
                            viewport->RouteGameplayKey(*key, handledByUi);
                        }
                        if (!handledByUi && !key->HasShortcutModifier)
                        {
                            return true;
                        }
                    }
                    if (handledByUi)
                    {
                        m_paintDirty = true;
                        return true;
                    }
                    if (const auto* button = std::get_if<MouseButtonEvent>(&event))
                    {
                        m_pointer = MouseMoveEvent{button->X, button->Y};
                        if (const auto viewport = m_playScene->GetGameViewport())
                        {
                            m_pointer = viewport->GetMouseLookAnchor().value_or(*m_pointer);
                        }
                    }
                    else if (const auto* move = std::get_if<MouseMoveEvent>(&event))
                    {
                        m_pointer = *move;
                    }
                    else if (!std::holds_alternative<MouseWheelEvent>(event))
                    {
                        return false;
                    }
                    if (!m_pointer || !m_gameView->RoutePointer(*m_playScene, m_playSession.get(), event, *m_pointer))
                    {
                        return false;
                    }
                }
                catch (...)
                {
                    FailPlay("Game View input", std::current_exception());
                    return true;
                }
                if (const auto* button = std::get_if<MouseButtonEvent>(&event); button && button->IsDown)
                {
                    m_outlinerFocused = false;
                    m_paintDirty |= m_project->GetBrowser().Blur();
                    m_properties->GetEditor().FinishEdit(false);
                }
                return true;
            }

            void HandleGameViewFailure()
            {
                if (auto failure = m_gameView->TakeUiInputFailure(); failure && m_playScene)
                {
                    FailPlay("Game View input cancellation", std::move(failure));
                }
            }

            void FailPlay(const char* operation, std::exception_ptr failure)
            {
                try
                {
                    std::rethrow_exception(failure);
                }
                catch (const std::exception& error)
                {
                    detail::LogException(u"Play In Editor failed", error.what(), u"PIE");
                    std::fprintf(stderr, "Play In Editor stopped after %s failed: %s\n", operation, error.what());
                }
                catch (...)
                {
                    Log::Error(u"Play In Editor failed with an unknown exception", u"PIE");
                    std::fprintf(stderr, "Play In Editor stopped after %s failed: unknown exception\n", operation);
                }

                StopPlay();
                m_paintDirty = true;
                m_cursorDirty = true;
                m_playErrorLabel->SetText(String(u"Play stopped after an error"));
            }

            void StopPlay() noexcept
            {
                if (m_playScene != SharedPtr<Scene>(nullptr) || m_playSession)
                {
                    if (m_playScene)
                    {
                        m_playScene->EndPlay();
                        Log::Info(u"Play stopped", u"PIE");
                    }
                    m_playSession.reset();
                    m_engine->SetSimulationScene(nullptr);
                    m_playScene.Destroy();
                    m_playScene.Reset();
                    m_nativeGamePlay.Stop();
                    ManageScriptSession(ScriptSessionOperation::EndPlay);
                    m_gameView->ClearInputView();
                    // The runtime viewport is already gone, but Game View still owns its cached HUD draws.
                    m_gameView->InvalidatePaint();
                    m_gameViewApplication = nullptr;
                }
            }

            void TogglePlay()
            {
                if (m_refreshing)
                {
                    SetSceneStatus(String(u"Wait for Refresh to finish before Play."));
                    return;
                }
                CloseMenu();
                FinishDrag(true);
                CancelTabDrag();
                CancelOutlinerDrag();
                if (m_projectAssetDrag)
                {
                    CancelProjectAssetDrag();
                }
                m_sceneView->ResetGizmo();
                m_sceneView->EndLook();
                m_outlinerFocused = false;
                m_cursorDirty = true;
                m_paintDirty = true;

                if (m_playScene)
                {
                    StopPlay();
                    return;
                }

                const auto source = m_gameScene.Lock();
                if (!source)
                {
                    return;
                }
                auto& properties = m_properties->GetEditor();
                properties.FinishEdit(false);
                m_playErrorLabel->SetText(String());
                SharedPtr<Scene> scene;
                try
                {
                    String unsupportedType;
                    if (s_hasConflictingPlaySessions)
                    {
                        m_playErrorLabel->SetText(String(u"Cannot play: multiple game sessions registered"));
                        return;
                    }
                    bool usedPreviousGameDll = false;
                    ManageScriptSession(ScriptSessionOperation::BeginPlay);
                    scene = m_nativeGamePlay.Start(*source, unsupportedType, m_scriptActorFactory.Get(), usedPreviousGameDll);
                    ManageScriptSession(ScriptSessionOperation::FinishPlayClone);
                    if (!scene)
                    {
                        ManageScriptSession(ScriptSessionOperation::EndPlay);
                        Log::Error(String(u"Cannot play: ") + unsupportedType, u"PIE");
                        m_playErrorLabel->SetText(String(u"Cannot play: ") + unsupportedType);
                        return;
                    }
                    if (auto* group = GetDockGroup(*m_gameView))
                    {
                        group->Open(kGameViewId);
                    }
                    m_engine->SetSimulationScene(scene);
                    if (s_playSessionFactory != nullptr)
                    {
                        m_playSession = s_playSessionFactory(*scene);
                    }
                    scene->SetAssets(m_assets);
                    scene->BeginPlay();
                    m_gameView->ClearInputView();
                    m_engine->SetSimulationScene(scene);
                    if (usedPreviousGameDll)
                    {
                        Log::Warning(u"Playing with the previous native game DLL", u"PIE");
                        m_playErrorLabel->SetText(String(u"Playing with the previous native game DLL"));
                    }
                    m_playScene = std::move(scene);
                    m_gameViewKeyboardFocused = true;
                    m_nativeGamePlay.Commit();
                    Log::Info(u"Play started", u"PIE");
                }
                catch (const std::exception& error)
                {
                    if (scene)
                    {
                        scene->EndPlay();
                    }
                    m_playSession.reset();
                    m_engine->SetSimulationScene(nullptr);
                    scene.Destroy();
                    m_nativeGamePlay.Stop();
                    ManageScriptSession(ScriptSessionOperation::EndPlay);
                    detail::LogException(u"Could not start Play In Editor", error.what(), u"PIE");
                    std::fprintf(stderr, "Could not start Play In Editor: %s\n", error.what());
                    m_playErrorLabel->SetText(String(u"Could not start Play In Editor"));
                }
                catch (...)
                {
                    if (scene)
                    {
                        scene->EndPlay();
                    }
                    m_playSession.reset();
                    m_engine->SetSimulationScene(nullptr);
                    scene.Destroy();
                    m_nativeGamePlay.Stop();
                    ManageScriptSession(ScriptSessionOperation::EndPlay);
                    Log::Error(u"Could not start Play In Editor: unknown exception", u"PIE");
                    std::fprintf(stderr, "Could not start Play In Editor: unknown exception\n");
                    m_playErrorLabel->SetText(String(u"Could not start Play In Editor"));
                }
            }

            void RebuildOutliner(Scene& scene)
            {
                std::vector<TreeView::Item> items;
                items.emplace_back(TreeView::Item
                {
                    .Key = 0,
                    .Depth = 0,
                    .Text = GetOutlinerSceneName(),
                    .Background = kTabBarColor,
                });
                std::vector<WeakPtr<Actor>> actors;
                std::vector<std::pair<SharedPtr<Actor>, uint32_t>> pending;
                scene.ForEachActor([&](Actor& actor)
                {
                    if (!actor.GetParent())
                    {
                        pending.emplace_back(actor.AsRef(), 0);
                    }
                });
                std::ranges::reverse(pending);
                while (!pending.empty())
                {
                    const auto [actor, depth] = std::move(pending.back());
                    pending.pop_back();
                    items.emplace_back(TreeView::Item
                    {
                        .Key = reinterpret_cast<TreeView::ItemKey>(actor->GetReferencer()),
                        .Depth = depth + 1,
                        .Text = GetOutlinerName(*actor, actors.size()),
                        .Background = std::nullopt,
                    });
                    actors.emplace_back(actor);
                    for (const auto& child : actor->GetChildren() | std::views::reverse)
                    {
                        if (auto live = child.Lock())
                        {
                            pending.emplace_back(std::move(live), depth + 1);
                        }
                    }
                }
                m_outlinerRegion->GetTree()->SetItems(std::move(items));
                m_actors = std::move(actors);
                m_paintDirty = true;
            }

            bool HandleOutlinerKey(const KeyEvent& key)
            {
                const auto selected = m_selection.GetActor();
                switch (key.KeyCode)
                {
                case Key::F2:
                    if (!m_playScene && selected && !key.IsRepeat)
                    {
                        if (IsActiveTab(*m_properties))
                        {
                            m_properties->GetEditor().BeginNameEdit();
                        }
                    }
                    return true;
                case Key::Delete:
                    if (!m_playScene && selected && !key.IsRepeat)
                    {
                        RunMenuAction(kDeleteMenuRow);
                    }
                    return true;
                case Key::Up:
                case Key::Down:
                {
                    const auto& tree = m_outlinerRegion->GetTree();
                    auto item = tree->GetAdjacentItem(FindOutlinerItem(selected), key.KeyCode == Key::Down);
                    if (item == 0 && !selected && key.KeyCode == Key::Down)
                    {
                        item = tree->GetAdjacentItem(item, true);
                    }
                    if (item && *item != 0)
                    {
                        SelectActor(m_actors[*item - 1].Lock());
                    }
                    return true;
                }
                case Key::Left:
                case Key::Right:
                    return NavigateOutlinerBranch(FindOutlinerItem(selected), key.KeyCode == Key::Right);
                default:
                    return false;
                }
            }

            bool NavigateOutlinerBranch(std::optional<std::size_t> selected, bool expand)
            {
                const auto& tree = m_outlinerRegion->GetTree();
                const auto item = selected ? selected : tree->GetAdjacentItem(std::nullopt, true);
                if (!item || tree->SetExpanded(*item, expand))
                {
                    return true;
                }

                const auto next = expand ? tree->GetAdjacentItem(item, true) : tree->GetParentItem(*item);
                if (next && *next != 0 && (!expand || tree->GetParentItem(*next) == item))
                {
                    SelectActor(m_actors[*next - 1].Lock());
                }
                return true;
            }

            bool OpenTabMenu(const MouseButtonEvent& button)
            {
                const auto x = static_cast<float>(button.X);
                const auto y = static_cast<float>(button.Y);
                auto* group = FindTabGroup(**m_inputLayout, x, y);
                auto* window = group ? group->GetTabAt(x, y) : nullptr;
                if (!window)
                {
                    return false;
                }

                m_properties->GetEditor().FinishEdit(false);
                OpenMenu(button.X, button.Y, MenuKind::Tab, m_tabMenuLabels.size());
                if (m_menu)
                {
                    m_menu->WindowTarget = window->AsRef().AsPtr();
                }
                return true;
            }

            void RunTabMenuAction(std::size_t row, const WeakPtr<EditorWindow>& target)
            {
                const auto window = target.Lock();
                auto* group = window ? GetDockGroup(*window) : nullptr;
                if (!group)
                {
                    return;
                }

                // Snapshot IDs: close callbacks can change the group's tab storage.
                const auto ids = group->GetOpenTabIds();
                bool isToRight = false;
                for (const auto& id : ids)
                {
                    const bool isTarget = group->FindOpenTab(id) == window.Get();
                    if ((row == 0 && isTarget) || (row == 1 && !isTarget) || (row == 2 && isToRight))
                    {
                        group->Close(id);
                    }
                    isToRight |= isTarget;
                }
                CollapseEmptyGroup(*group, *m_inputLayout);
                m_paintDirty = true;
                m_cursorDirty = true;
            }

            bool OpenOutlinerMenu(const MouseButtonEvent& button)
            {
                const auto outliner = m_outlinerRegion;
                const auto x = static_cast<float>(button.X);
                const auto y = static_cast<float>(button.Y);
                if (m_playScene || m_gameScene.IsExpired() || !outliner || !IsInLayout(*outliner, **m_inputLayout) ||
                    !IsActiveTab(*outliner) || !outliner->ContainsPoint(x, y))
                {
                    return false;
                }

                m_properties->GetEditor().FinishEdit(false);
                m_outlinerFocused = true;
                SelectOutlinerRow(*outliner, x, y);
                m_addActorTypes.clear();
                m_addActorLabels.clear();
                const auto addActorTypes = [&](const Assembly& assembly)
                {
                    for (const auto* type : assembly.GetTypes())
                    {
                        if (IsSceneActorType(*type))
                        {
                            m_addActorTypes.push_back(type);
                            m_addActorLabels.push_back(MakeShared<TextBlock>(type->GetFullName(),
                                GetEditorFont(), 16.0f, kTextColor));
                        }
                    }
                };
                for (const auto* assembly : reflection::GetTargetAssemblies())
                {
                    addActorTypes(*assembly);
                }
                if (const auto* assembly = GetEditGameAssembly())
                {
                    addActorTypes(*assembly);
                }
                m_builtInActorMenuRows = m_selection.GetActor() ? kParentMenuRow + 1 : kDeleteMenuRow;
                OpenMenu(button.X, button.Y, MenuKind::Outliner, m_builtInActorMenuRows + m_addActorTypes.size());
                return true;
            }

            void OpenMenu(int32_t x, int32_t y, MenuKind kind, std::size_t rowCount, WeakPtr<Component> target = {})
            {
                const auto point = (*m_inputLayout)->RootToLayout(SlatePoint
                {
                    static_cast<float>(x), static_cast<float>(y),
                });
                const auto root = ToPixels((*m_inputLayout)->GetBounds());
                if (rowCount == 0 || root.Width < kMenuWidth || root.Height < kRowHeight + 2 * kMenuPadding)
                {
                    return;
                }
                const auto visible = std::min(rowCount, static_cast<std::size_t>((root.Height - 2 * kMenuPadding) / kRowHeight));
                const uint32_t height = static_cast<uint32_t>(visible) * kRowHeight + 2 * kMenuPadding;
                const auto width = kind == MenuKind::OpenScene ? std::min(480u, root.Width) : kMenuWidth;

                m_menu = WorkspaceMenu
                {
                    .Bounds =
                    {
                        .X = std::clamp(static_cast<uint32_t>(std::max(0.0f, point.X)), root.X, root.X + root.Width - width),
                        .Y = std::clamp(static_cast<uint32_t>(std::max(0.0f, point.Y)), root.Y, root.Y + root.Height - height),
                        .Width = width,
                        .Height = height,
                    },
                    .Kind = kind,
                    .ComponentTarget = std::move(target),
                    .RowCount = rowCount,
                };
                m_pointer = MouseMoveEvent{x, y};
                m_pointerApplication = m_inputApplication;
                m_paintDirty = true;
            }

            std::optional<std::size_t> GetMenuRowAt(int32_t x, int32_t y) const noexcept
            {
                const auto point = (*m_inputLayout)->RootToLayout(SlatePoint
                {
                    static_cast<float>(x), static_cast<float>(y),
                });
                x = static_cast<int32_t>(point.X);
                y = static_cast<int32_t>(point.Y);
                const auto& menu = m_menu->Bounds;
                const auto left = static_cast<int32_t>(menu.X + kMenuPadding);
                const auto top = static_cast<int32_t>(menu.Y + kMenuPadding);
                if (x < left || x >= left + static_cast<int32_t>(menu.Width - 2 * kMenuPadding) ||
                    y < top || y >= top + static_cast<int32_t>(menu.Height - 2 * kMenuPadding))
                {
                    return std::nullopt;
                }

                return m_menu->FirstRow + static_cast<std::size_t>(y - top) / kRowHeight;
            }

            void CloseMenu() noexcept
            {
                if (m_menu)
                {
                    m_menu.reset();
                    RequestRedraw();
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
                        auto window = std::move(m_menu->WindowTarget);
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
                                if (kind == MenuKind::Tab)
                                {
                                    RunTabMenuAction(*row, window);
                                }
                                else
                                {
                                    RunPopupAction(kind, *row, component);
                                }
                            }
                        }
                    }
                    else if (button->Button == MouseButton::Left)
                    {
                        m_editorClick = false;
                    }
                    return true;
                }
                if (const auto* wheel = std::get_if<MouseWheelEvent>(&event))
                {
                    const auto visible = (m_menu->Bounds.Height - 2 * kMenuPadding) / kRowHeight;
                    const auto next = static_cast<int64_t>(m_menu->FirstRow) - static_cast<int64_t>(wheel->Vertical * 3);
                    m_menu->FirstRow = static_cast<std::size_t>(std::clamp(next, int64_t(0),
                        static_cast<int64_t>(m_menu->RowCount - visible)));
                    m_paintDirty = true;
                    return true;
                }
                if (const auto* move = std::get_if<MouseMoveEvent>(&event))
                {
                    const auto previous = m_pointer ? GetMenuRowAt(m_pointer->X, m_pointer->Y) : std::nullopt;
                    m_pointer = *move;
                    if (previous != GetMenuRowAt(move->X, move->Y))
                    {
                        RequestRedraw();
                        m_paintDirty = true;
                    }
                    return true;
                }
                if (const auto* key = std::get_if<KeyEvent>(&event))
                {
                    if (key->IsDown && key->KeyCode == Key::Escape)
                    {
                        if (m_menu->Kind == MenuKind::OpenScene && m_pendingSceneChange)
                        {
                            m_pendingSceneChange.reset();
                            SetSceneStatus(String());
                        }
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
                    try
                    {
                        if (m_sceneEdits.RemoveActor(*scene, m_selection.GetActor()))
                        {
                            SelectActor(nullptr);
                            RebuildOutliner(*scene);
                        }
                    }
                    catch (const std::exception& error)
                    {
                        ReportSceneError(u"Actor could not be deleted. See the editor log.", error);
                    }
                    return;
                }
                if (row == kParentMenuRow)
                {
                    OpenActorParentMenu();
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
                    item.Configure(*actor, m_sceneView->GetCameraPose());
                }
                m_sceneEdits.AddActor(*scene, actor);
                RebuildOutliner(*scene);
                SelectActor(actor);
            }

            void OpenActorParentMenu()
            {
                const auto child = m_selection.GetActor();
                if (!child || !m_pointer)
                {
                    return;
                }
                m_parentTarget = child;
                m_parentChoices.clear();
                m_parentLabels.clear();
                const auto addChoice = [&](const SharedPtr<Actor>& actor, String label)
                {
                    m_parentChoices.emplace_back(actor);
                    m_parentLabels.push_back(MakeShared<TextBlock>(std::move(label), GetEditorFont(), 16.0f, kTextColor));
                };
                addChoice(nullptr, String(u"Scene Root"));
                for (std::size_t index = 0; index < m_actors.size(); ++index)
                {
                    const auto candidate = m_actors[index].Lock();
                    auto ancestor = candidate;
                    while (ancestor && ancestor != child)
                    {
                        ancestor = ancestor->GetParent();
                    }
                    if (candidate && !ancestor)
                    {
                        addChoice(candidate, GetOutlinerName(*candidate, index));
                    }
                }
                OpenMenu(m_pointer->X, m_pointer->Y, MenuKind::ActorParent, m_parentChoices.size());
            }

        public:
            void InstallNativeMenu()
            {
                if (!m_mainApplication->HasWindow())
                {
                    return;
                }

                std::vector<MenuBarItem> items;
                for (std::size_t menu = 0; menu < std::size(kMainMenus); ++menu)
                {
                    const auto& group = kMainMenus[menu];
                    for (std::size_t row = 0; row < group.Items.size(); ++row)
                    {
                        const auto& item = group.Items[row];
                        const auto command = GetMenuCommandId(menu, row);
                        const bool enabled = IsMenuCommandEnabled(item.Command);
                        m_nativeMenuEnabled[command - 1] = enabled;
                        items.push_back(MenuBarItem
                        {
                            .Menu = group.Label,
                            .Label = item.Label,
                            .Command = command,
                            .IsEnabled = enabled,
                        });
                    }
                }

                try
                {
                    m_mainApplication->SetMenuBar(items);
                }
                catch (const std::exception& error)
                {
                    PlatformProcess::WriteError(error.what());
                }
            }

        private:
            void UpdateNativeMenu()
            {
                for (std::size_t menu = 0; menu < std::size(kMainMenus); ++menu)
                {
                    const auto& items = kMainMenus[menu].Items;
                    for (std::size_t row = 0; row < items.size(); ++row)
                    {
                        const auto command = GetMenuCommandId(menu, row);
                        const bool enabled = IsMenuCommandEnabled(items[row].Command);
                        if (m_nativeMenuEnabled[command - 1] != enabled)
                        {
                            m_mainApplication->SetMenuItemEnabled(command, enabled);
                            m_nativeMenuEnabled[command - 1] = enabled;
                        }
                    }
                }
            }

            void DispatchMenuCommand(uint16_t command)
            {
                if (command == 0)
                {
                    return;
                }
                const auto index = static_cast<std::size_t>(command - 1);
                const auto menu = index / kMenuCommandStride;
                const auto row = index % kMenuCommandStride;
                if (menu < std::size(kMainMenus) && row < kMainMenus[menu].Items.size())
                {
                    RunMainMenuCommand(kMainMenus[menu].Items[row], row);
                }
            }

            bool IsMenuCommandEnabled(MenuCommand command) const
            {
                if (IsPackageModalOpen())
                {
                    return false;
                }
                switch (command)
                {
                case MenuCommand::ShowWindow:
                    return true;
                case MenuCommand::RefreshAssets:
                    return !m_refreshing && !m_playScene && !m_gameScene.IsExpired();
                case MenuCommand::BuildSettings:
                    return m_openNewScene && m_mainApplication->HasWindow();
                default:
                    break;
                }

                if (m_playScene || m_gameScene.IsExpired())
                {
                    return false;
                }

                switch (command)
                {
                case MenuCommand::RenameActor:
                case MenuCommand::DeleteActor:
                    return static_cast<bool>(m_selection.GetActor());
                case MenuCommand::OpenSelectedScene:
                    return m_project->GetBrowser().GetSelectedFile().extension() == ".libeasset";
                case MenuCommand::Undo:
                    return m_editHistory.CanUndo();
                case MenuCommand::Redo:
                    return m_editHistory.CanRedo();
                default:
                    return true;
                }
            }

            void ApplyHistory(bool redo)
            {
                m_properties->GetEditor().FinishEdit(false);
                if (redo ? !m_editHistory.CanRedo() : !m_editHistory.CanUndo())
                {
                    return;
                }

                m_sceneView->ResetGizmo();
                const auto scene = m_gameScene.Lock();
                const auto actorCount = scene ? scene->GetActorCount() : 0;
                const auto hierarchyRevision = m_sceneEdits.GetHierarchyRevision();
                try
                {
                    if (redo)
                    {
                        m_editHistory.Redo();
                    }
                    else
                    {
                        m_editHistory.Undo();
                    }
                }
                catch (const std::exception& error)
                {
                    ReportSceneError(u"Edit history could not be applied. See the editor log.", error);
                }
                if (scene && (scene->GetActorCount() != actorCount || m_sceneEdits.GetHierarchyRevision() != hierarchyRevision))
                {
                    RebuildOutliner(*scene);
                    if (const auto item = FindOutlinerItem(m_selection.GetActor()))
                    {
                        m_outlinerRegion->GetTree()->RevealItem(*item);
                    }
                    else if (!m_selection.GetAsset())
                    {
                        SelectActor(nullptr);
                    }
                }
                RefreshAssetPropertiesSchema();
                m_paintDirty = true;
            }

            bool ShowEditorWindow(const String& id)
            {
                std::vector<SharedPtr<EditorTabGroup>> groups;
                CollectGroups(*m_root, groups);
                for (const auto& window : m_floatingWindows)
                {
                    if (!window->IsClosing)
                    {
                        CollectGroups(*window->Root, groups);
                    }
                }
                groups.insert(groups.end(), m_detachedGroups.begin(), m_detachedGroups.end());
                for (const auto& group : groups)
                {
                    if (group->Open(id))
                    {
                        RestoreOpenedGroups();
                        m_paintDirty = true;
                        return true;
                    }
                }
                return false;
            }

            void RunMainMenuCommand(const MenuItem& item, std::size_t row)
            {
                if (!IsMenuCommandEnabled(item.Command))
                {
                    return;
                }

                switch (item.Command)
                {
                case MenuCommand::Undo:
                    ApplyHistory(false);
                    break;
                case MenuCommand::Redo:
                    ApplyHistory(true);
                    break;
                case MenuCommand::NewScene:
                    HandleSceneCommand(SceneCommand::New);
                    break;
                case MenuCommand::OpenScene:
                    ShowScenePicker();
                    break;
                case MenuCommand::OpenSelectedScene:
                    HandleSceneCommand(SceneCommand::Open, m_project->GetBrowser().GetSelectedFile());
                    break;
                case MenuCommand::SaveScene:
                    HandleSceneCommand(SceneCommand::Save);
                    break;
                case MenuCommand::SaveSceneAs:
                    HandleSceneCommand(SceneCommand::SaveAs);
                    break;
                case MenuCommand::RefreshAssets:
                    RequestRefresh();
                    break;
                case MenuCommand::BuildSettings:
                    OpenBuildSettings();
                    break;
                case MenuCommand::RenameActor:
                    if (ShowEditorWindow(kPropertiesId))
                    {
                        m_properties->GetEditor().BeginNameEdit();
                    }
                    break;
                case MenuCommand::DeleteActor:
                    RunMenuAction(kDeleteMenuRow);
                    break;
                case MenuCommand::CreateActor:
                    RunMenuAction(row);
                    break;
                case MenuCommand::ShowWindow:
                    ShowEditorWindow(*item.WindowId);
                    break;
                }
            }

            void RunPopupAction(MenuKind kind, std::size_t row, const WeakPtr<Component>& component)
            {
                if (kind == MenuKind::Outliner)
                {
                    if (row < m_builtInActorMenuRows)
                    {
                        RunMenuAction(row);
                    }
                    else if (const auto scene = m_gameScene.Lock())
                    {
                        try
                        {
                            const auto& type = *m_addActorTypes[row - m_builtInActorMenuRows];
                            const auto actor = CreateSceneActor(type);
                            actor->SetName(type.GetName());
                            m_sceneEdits.AddActor(*scene, actor);
                            RebuildOutliner(*scene);
                            SelectActor(actor);
                        }
                        catch (const std::exception& error)
                        {
                            ReportSceneError(u"Actor could not be created. See the editor log.", error);
                        }
                    }
                }
                else if (kind == MenuKind::OpenScene)
                {
                    const auto& path = m_sceneChoices[row].Path;
                    if (!path.empty())
                    {
                        HandleSceneCommand(SceneCommand::Open, path);
                    }
                }
                else if (kind == MenuKind::ActorParent)
                {
                    const auto child = m_parentTarget.Lock();
                    const auto parent = m_parentChoices[row].Lock();
                    if (child && (row == 0 || parent))
                    {
                        ChangeActorParent(child.AsRef(), parent);
                    }
                }
                else if (kind == MenuKind::Property)
                {
                    const auto select = m_propertyChoices[row].Select;
                    select();
                    RefreshAssetPropertiesSchema();
                }
                else if (const auto actor = m_selection.GetActor())
                {
                    try
                    {
                        if (kind == MenuKind::AddComponent)
                        {
                            m_sceneEdits.AddComponent(*actor, *m_addComponentTypes[row]);
                        }
                        else
                        {
                            m_sceneEdits.RemoveComponent(*actor, component.Lock());
                        }
                    }
                    catch (const std::exception& error)
                    {
                        ReportSceneError(u"Component could not be changed. See the editor log.", error);
                    }
                    if (const auto selected = m_selection.GetActor())
                    {
                        RebuildProperties(selected);
                    }
                }
            }

            void PaintMenu(SlatePaintContext& draws)
            {
                if (!m_menu)
                {
                    return;
                }

                const auto& menu = m_menu->Bounds;
                Fill(draws, menu, kMenuBorder);
                Fill(draws, RhiViewport
                {
                    menu.X + 1, menu.Y + 1, menu.Width - 2, menu.Height - 2,
                }, kMenuBackground);
                const auto hover = m_pointer ? GetMenuRowAt(m_pointer->X, m_pointer->Y) : std::nullopt;
                const auto rowCount = (menu.Height - 2 * kMenuPadding) / kRowHeight;
                for (uint32_t visibleIndex = 0; visibleIndex < rowCount; ++visibleIndex)
                {
                    const auto index = m_menu->FirstRow + visibleIndex;
                    const RhiViewport row
                    {
                        menu.X + kMenuPadding, menu.Y + kMenuPadding + visibleIndex * kRowHeight,
                        menu.Width - 2 * kMenuPadding, kRowHeight,
                    };
                    if (hover == index)
                    {
                        Fill(draws, row, kRowHighlight);
                    }
                    const auto* label = m_menu->Kind == MenuKind::Property ? m_propertyChoiceLabels[index].Get() :
                        m_menu->Kind == MenuKind::Tab ? m_tabMenuLabels[index].Get() :
                        m_menu->Kind == MenuKind::OpenScene ? m_sceneChoices[index].Label.Get() :
                        m_menu->Kind == MenuKind::ActorParent ? m_parentLabels[index].Get() :
                        m_menu->Kind == MenuKind::Outliner ?
                            (index < m_builtInActorMenuRows ? m_menuLabels[index].Get() :
                                m_addActorLabels[index - m_builtInActorMenuRows].Get()) :
                        (m_menu->Kind == MenuKind::AddComponent ? m_addComponentLabels[index].Get() : m_removeComponentLabel.Get());
                    PaintLabel(draws, *label, row, row.Y + 2, 8);
                }
            }

            static bool IsActiveTab(const EditorWindow& window) noexcept
            {
                const auto* group = GetDockGroup(window);
                return group && group->GetActiveWindow() == &window;
            }

            static bool IsInLayout(const Widget& widget, const Widget& root) noexcept
            {
                for (const Widget* ancestor = &widget; ancestor; ancestor = ancestor->GetParent())
                {
                    if (ancestor == &root)
                    {
                        return true;
                    }
                }
                return false;
            }

            bool IsSceneView() const noexcept
            {
                return IsActiveTab(*m_sceneView) && IsInLayout(*m_sceneView, **m_inputLayout);
            }

            bool BrowserHasFocus(const Widget& layout) const noexcept
            {
                return m_project->GetBrowser().HasTextFocus() && IsActiveTab(*m_project) &&
                    IsInLayout(*m_project, layout);
            }

            using AssetRevision = std::map<std::filesystem::path,
                std::pair<std::filesystem::file_time_type, std::uintmax_t>>;

            AssetRevision ReadAssetRevision() const
            {
                namespace fs = std::filesystem;
                AssetRevision result;
                const auto directory = PlatformProcess::GetExecutablePath().parent_path();
                for (const auto& root : {m_project->GetBrowser().GetRoot(), directory / "Assets", directory / "Shaders"})
                {
                    std::error_code error;
                    const auto canonical = fs::canonical(root, error);
                    if (error)
                    {
                        continue;
                    }
                    for (fs::recursive_directory_iterator file(canonical, error), end; !error && file != end;
                        file.increment(error))
                    {
                        const auto status = file->symlink_status(error);
                        if (fs::is_directory(status) && fs::canonical(file->path(), error) != file->path())
                        {
                            file.disable_recursion_pending();
                        }
                        else if (fs::is_regular_file(status))
                        {
                            const auto time = file->last_write_time(error);
                            if (!error)
                            {
                                result.emplace(file->path(), std::pair(time, file->file_size(error)));
                            }
                        }
                    }
                }
                return result;
            }

            bool ManageScriptSession(ScriptSessionOperation operation)
            {
                return m_scriptActorFactory && m_scriptActorFactory->ManageSession(operation);
            }

            void RequestRefresh()
            {
                if (m_refreshing || IsPackageModalOpen() || m_gameScene.IsExpired())
                {
                    return;
                }
                if (m_playScene)
                {
                    SetSceneStatus(String(u"Stop Play before refreshing assets."));
                    return;
                }
                m_project->GetBrowser().Refresh();
                m_project->GetBrowser().Blur();
                m_properties->GetEditor().FinishEdit(false);
                RefreshAssets();
                try
                {
                    const bool buildGame =
#if defined(LIBE_NATIVE_GAME_MODULE_ID)
                        true;
#else
                        ManageScriptSession(ScriptSessionOperation::SupportsReload);
#endif
                    if (!buildGame)
                    {
                        ApplyRefresh();
                        return;
                    }
                    if (m_buildService && m_buildService->StartRefresh())
                    {
                        m_refreshing = true;
                        SetSceneStatus(String(u"Checking shaders and game code..."));
                        return;
                    }
                    SetSceneStatus(String(u"Could not start Refresh. Check the build service."), true);
                }
                catch (const std::exception& error)
                {
                    ReportSceneError(u"Could not start Refresh.", error);
                }
            }

            void PollRefresh()
            {
                if (!m_refreshing)
                {
                    return;
                }
                // Consume completion before processing input so a finished refresh cannot block Play.
                const auto state = m_buildService->GetBuildState();
                if (state == PackageBuildState::Running || state == PackageBuildState::Cancelling)
                {
                    return;
                }
                m_refreshing = false;
                RequestRedraw();
                if (state == PackageBuildState::Succeeded)
                {
                    ApplyRefresh();
                }
                else
                {
                    SetSceneStatus(String(u"Build failed. See Artifacts/Editor/Refresh.log"), true);
                }
                if (m_mainApplication->HasWindow())
                {
                    UpdateNativeMenu();
                }
            }

            void ApplyRefresh()
            {
                try
                {
                    ReloadWorkspace();
                }
                catch (const std::exception& error)
                {
                    ReportSceneError(u"Refresh failed. See the editor log.", error);
                }
                catch (...)
                {
                    SetSceneStatus(String(u"Game code failed during Refresh."), true);
                }
                // The exception itself can use the candidate DLL's destructor.
                m_nativeGamePlay.FinishRefresh(false);
                ManageScriptSession(ScriptSessionOperation::DiscardRefresh);
            }

            void ReloadWorkspace()
            {
                const auto current = m_gameScene.Lock();
                if (!current)
                {
                    return;
                }
                const auto* previous = GetEditGameAssembly();
                const auto* assembly = m_nativeGamePlay.PrepareRefresh();
                auto revision = ReadAssetRevision();
                const bool reloadAssets = revision != m_assetRevision;
                FinishDrag(true);
                m_properties->GetEditor().FinishEdit(false);
                auto assets = m_assets;
                if (reloadAssets)
                {
                    for (const auto& [guid, editor] : m_assetEditors)
                    {
                        if (editor && editor->IsDirty())
                        {
                            SetSceneStatus(String(u"Save or revert modified Materials, then refresh again."), true);
                            return;
                        }
                    }
                    const auto directory = PlatformProcess::GetExecutablePath().parent_path();
                    assets = std::make_shared<AssetRegistry>(std::vector<std::filesystem::path>
                    {
                        directory / "Assets", m_project->GetBrowser().GetRoot(),
                    }, directory / "Shaders");
                    for (const auto& issue : assets->Refresh())
                    {
                        detail::LogException(u"Asset refresh", issue, u"Assets");
                        PlatformProcess::WriteError(issue);
                    }
                }

                auto path = m_scenePath;
                if (!m_sceneGuid.empty())
                {
                    const auto resolved = assets->FindPath(m_sceneGuid);
                    if (!resolved || !IsInsideProjectAssets(resolved->parent_path()))
                    {
                        throw std::runtime_error("The open scene is missing or ambiguous. Use Save As before Refresh.");
                    }
                    path = *resolved;
                }
                auto* factory = m_scriptActorFactory.Get();
                const bool reloadScripts = ManageScriptSession(ScriptSessionOperation::PrepareRefresh);
                if (!reloadScripts && !reloadAssets && assembly == previous)
                {
                    SetSceneStatus(String(u"Assets and game code are up to date."));
                    return;
                }
                const auto snapshot = SerializeScene(*current, factory);
                const bool clean = snapshot == m_savedScene;
                const bool readSceneFile = clean && reloadAssets && !path.empty();
                const auto next = readSceneFile
                    ? LoadScene(path, *assets, factory, assembly)
                    : detail::DeserializeScene(snapshot, *assets, factory, assembly);
                auto saved = clean ? SerializeScene(*next, factory) : m_savedScene;

                // Keep the old scene, documents and history alive until the replacement is complete.
                const auto selected = m_selection.GetAsset();
                const auto row = FindOutlinerItem(m_selection.GetActor());
                CloseMenu();
                m_propertyChoices.clear();
                if (m_projectAssetDrag)
                {
                    CancelProjectAssetDrag();
                }
                InstallEditorScene(next, path, std::move(saved));
                ManageScriptSession(ScriptSessionOperation::CommitRefresh);
                if (reloadAssets)
                {
                    m_editHistory.Discard(EditHistory::Scope::Asset);
                    m_assetEditors.clear();
                    m_primitiveMeshes = {};
                    m_assets = std::move(assets);
                    next->SetAssets(m_assets);
                    m_sceneEdits.SetAssets(m_assets);
                    m_assetRevision = std::move(revision);
                }
                m_addActorTypes.clear();
                RebuildComponentMenu(assembly);
                m_nativeGamePlay.FinishRefresh(true);
                if (selected)
                {
                    if (const auto file = m_assets->FindPath(selected->Guid))
                    {
                        SelectAsset(LoadAssetMetadata(*file), *file);
                    }
                }
                else if (!readSceneFile && row && *row > 0 && *row <= m_actors.size())
                {
                    SelectActor(m_actors[*row - 1].Lock());
                }
                SetSceneStatus(String(u"Refresh complete."));
            }

            void RefreshAssets()
            {
                for (const auto& issue : m_assets->Refresh())
                {
                    detail::LogException(u"Asset refresh", issue, u"Assets");
                    PlatformProcess::WriteError(issue);
                }
                if (m_buildSettings)
                {
                    m_buildSettings->RefreshScenePaths();
                    m_paintDirty = true;
                }
            }

            void SetSceneStatus(const String& status, bool isError = false, const std::exception* error = nullptr)
            {
                if (error)
                {
                    detail::LogException(status, error->what(), u"Editor");
                }
                else if (isError)
                {
                    Log::Error(status, u"Editor");
                }
                else if (!status.IsEmpty())
                {
                    Log::Info(status, u"Editor");
                }
                m_project->GetBrowser().SetSceneStatus(status);
                m_sceneStatusIsError = isError;
                m_paintDirty = true;
            }

            bool CanReplaceScene(const std::filesystem::path& path)
            {
                if (m_pendingSceneChange && *m_pendingSceneChange == path)
                {
                    m_pendingSceneChange.reset();
                    return true;
                }

                const auto current = m_gameScene.Lock();
                try
                {
                    if (current && SerializeScene(*current, m_scriptActorFactory.Get()) == m_savedScene)
                    {
                        return true;
                    }
                }
                catch (const std::exception&)
                {
                    // Unserializable edits still require an explicit discard.
                }

                m_pendingSceneChange = path;
                SetSceneStatus(path.empty() ? String(u"Unsaved changes. Repeat New to discard.") :
                    String(u"Unsaved changes. Repeat Open to discard."));
                return false;
            }

            void InstallEditorScene(const SharedRef<Scene>& next, std::filesystem::path path, std::string snapshot)
            {
                auto guid = path.empty() ? std::string() : LoadAssetMetadata(path).Guid;
                CancelOutlinerDrag();
                SelectActor(nullptr);
                m_sceneEdits.Discard();
                m_sceneGuid = std::move(guid);
                next->SetAssets(m_assets);
                m_engine->ReplaceScene(next);
                m_scene = next;
                m_gameScene = next;
                m_scenePath = std::move(path);
                m_outlinerRegion->GetTree()->SetItems({});
                RebuildOutliner(*next);
                m_savedScene = std::move(snapshot);
                m_pendingSceneChange.reset();
                SetSceneStatus(m_scenePath.empty() ? String(u"New scene (unsaved)") :
                    String(u"Opened ") + String(m_scenePath.stem().u16string()));
            }

            std::filesystem::path GetLastScenePath() const
            {
                auto path = m_layoutPath;
                path.replace_extension(".last-scene");
                return path;
            }

            bool RestoreLastScene()
            {
                if (m_layoutPath.empty())
                {
                    return false;
                }
                try
                {
                    const auto statePath = GetLastScenePath();
                    if (!std::filesystem::exists(statePath))
                    {
                        return false;
                    }

                    std::array<char, 36> guid;
                    std::ifstream state(statePath, std::ios::binary);
                    if (!state.read(guid.data(), static_cast<std::streamsize>(guid.size())) ||
                        state.peek() != std::char_traits<char>::eof() || state.bad() ||
                        !IsAssetGuid(std::string_view(guid.data(), guid.size())))
                    {
                        throw std::runtime_error("The local scene GUID is invalid.");
                    }

                    const auto path = m_assets->FindPath(std::string_view(guid.data(), guid.size()));
                    if (!path || !IsInsideProjectAssets(path->parent_path()))
                    {
                        throw std::runtime_error("The last scene could not be found in the project.");
                    }
                    const auto scene = LoadScene(*path, *m_assets, m_scriptActorFactory.Get(), GetEditGameAssembly());
                    auto snapshot = SerializeScene(*scene, m_scriptActorFactory.Get());
                    m_project->GetBrowser().RevealFile(*path);
                    InstallEditorScene(scene, *path, std::move(snapshot));
                    return true;
                }
                catch (const std::exception& error)
                {
                    PlatformProcess::WriteError("Could not restore the last scene.");
                    PlatformProcess::WriteError(error.what());
                    return false;
                }
            }

            void RememberScene() const
            {
                if (m_layoutPath.empty())
                {
                    return;
                }

                std::filesystem::path temporary;
                try
                {
                    const auto metadata = LoadAssetMetadata(m_scenePath);
                    const auto path = GetLastScenePath();
                    std::filesystem::create_directories(path.parent_path());
                    temporary = path;
                    temporary += "." + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".tmp";
                    std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
                    file.exceptions(std::ios::failbit | std::ios::badbit);
                    file.write(metadata.Guid.data(), static_cast<std::streamsize>(metadata.Guid.size()));
                    file.close();
                    std::filesystem::rename(temporary, path);
                }
                catch (const std::exception& error)
                {
                    if (!temporary.empty())
                    {
                        std::error_code ignored;
                        std::filesystem::remove(temporary, ignored);
                    }
                    PlatformProcess::WriteError("Could not remember the last scene.");
                    PlatformProcess::WriteError(error.what());
                }
            }

            void NewEditorScene()
            {
                if (!CanReplaceScene({}))
                {
                    return;
                }
                const auto scene = MakeShared<Scene>();
                PopulateDefaultScene(*scene);
                InstallEditorScene(scene, {}, SerializeScene(*scene, m_scriptActorFactory.Get()));
            }

            void ShowScenePicker()
            {
                namespace fs = std::filesystem;
                try
                {
                    RefreshAssets();
                    const auto root = fs::weakly_canonical(m_project->GetBrowser().GetRoot());
                    std::vector<fs::path> paths;
                    for (const auto& guid : m_assets->FindAssets(kSceneAssetType))
                    {
                        const auto path = m_assets->FindPath(guid);
                        if (path)
                        {
                            const auto relative = path->lexically_relative(root);
                            if (!relative.empty() && *relative.begin() != "..")
                            {
                                paths.push_back(relative);
                            }
                        }
                    }
                    std::ranges::sort(paths);

                    m_sceneChoices.clear();
                    const auto& font = GetEditorFont();
                    for (const auto& path : paths)
                    {
                        auto label = path;
                        label.replace_extension();
                        m_sceneChoices.push_back(SceneChoice
                        {
                            .Path = root / path,
                            .Label = MakeShared<TextBlock>(String(label.generic_u16string()),
                                font, 15.0f, kTextColor, GetEditorFallbackFonts()),
                        });
                    }
                    if (m_sceneChoices.empty())
                    {
                        m_sceneChoices.push_back(SceneChoice
                        {
                            .Path = {},
                            .Label = MakeShared<TextBlock>(String(u"No scenes in Assets"), font, 15.0f, kTextColor),
                        });
                    }

                    const auto point = (*m_inputLayout)->GetGeometry().LocalToRoot(SlatePoint
                    {
                        8, 8,
                    });
                    OpenMenu(static_cast<int32_t>(point.X), static_cast<int32_t>(point.Y),
                        MenuKind::OpenScene, m_sceneChoices.size());
                }
                catch (const std::exception& error)
                {
                    ReportSceneError(u"Could not list the project's scenes. See the editor log.", error);
                }
            }

            const Assembly* GetEditGameAssembly()
            {
                try
                {
                    return m_nativeGamePlay.GetEditAssembly();
                }
                catch (const std::exception& error)
                {
                    std::fprintf(stderr, "Could not load editor native game types: %s\n", error.what());
                    return nullptr;
                }
            }

            void OpenEditorScene(const std::filesystem::path& path)
            {
                if (path.extension() != ".libeasset")
                {
                    throw std::runtime_error("Select a scene asset to open.");
                }
                RefreshAssets();
                const auto scene = LoadScene(path, *m_assets, m_scriptActorFactory.Get(), GetEditGameAssembly());
                if (CanReplaceScene(path))
                {
                    InstallEditorScene(scene, path, SerializeScene(*scene, m_scriptActorFactory.Get()));
                    RememberScene();
                }
            }

            void SaveEditorScene(std::filesystem::path path, bool isNewFile)
            {
                const auto scene = m_gameScene.Lock();
                if (!scene)
                {
                    throw std::runtime_error("No game scene to save.");
                }
                if (isNewFile && (std::filesystem::exists(std::filesystem::symlink_status(path)) ||
                    std::filesystem::exists(std::filesystem::symlink_status(GetAssetMetadataPath(path)))))
                {
                    SetSceneStatus(String(u"A file with that name already exists. Choose a new name."), true);
                    return;
                }
                if (!isNewFile && !std::filesystem::is_regular_file(std::filesystem::symlink_status(path)))
                {
                    SetSceneStatus(String(u"Scene file moved or was removed. Use Save As."), true);
                    return;
                }

                m_savedScene = SaveScene(path, *scene, m_scriptActorFactory.Get());
                m_scenePath = std::move(path);
                m_sceneGuid = LoadAssetMetadata(m_scenePath).Guid;
                RememberScene();
                m_outlinerRegion->GetTree()->SetItemText(0, GetOutlinerSceneName());
                m_pendingSceneChange.reset();
                auto& browser = m_project->GetBrowser();
                browser.RevealFile(m_scenePath);
                RefreshAssets();
                SetSceneStatus(String(u"Saved ") + String(m_scenePath.stem().u16string()));
            }

            String GetOutlinerSceneName() const
            {
                return m_scenePath.empty() ? String(u"Untitled") : String(m_scenePath.stem().u16string());
            }

            bool IsInsideProjectAssets(const std::filesystem::path& directory)
            {
                const auto root = std::filesystem::canonical(m_project->GetBrowser().GetRoot());
                const auto relative = directory.lexically_relative(root);
                return !relative.empty() && *relative.begin() != "..";
            }

            void ShowSceneSaveDialog()
            {
                namespace fs = std::filesystem;

                const auto* owner = m_inputApplication;
                if (!owner->HasWindow())
                {
                    return;
                }

                auto& browser = m_project->GetBrowser();
                const auto directory = fs::canonical(browser.GetSceneSaveDirectory());
                auto path = owner->ShowSaveFileDialog(directory / (m_scenePath.empty() ?
                    fs::path("Untitled.libeasset") : m_scenePath.filename()));
                m_engine->ResetFrameTimer();
                m_editKeys.Clear();
                if (!path)
                {
                    return;
                }

                const auto parent = fs::canonical(path->parent_path());
                if (!IsInsideProjectAssets(parent))
                {
                    SetSceneStatus(String(u"Scene was not saved. Choose a folder inside the project's Assets folder."), true);
                    return;
                }

                auto destination = parent / path->filename();
                if (destination.extension() != ".libeasset")
                {
                    destination += ".libeasset";
                }
                SaveEditorScene(std::move(destination), true);
            }

            void ReportSceneError(const char16_t* status, const std::exception& error)
            {
                PlatformProcess::WriteError(error.what());
                SetSceneStatus(String(status), true, &error);
            }

            void HandleSceneCommand(SceneCommand action, std::filesystem::path path = {})
            {
                if (m_playScene)
                {
                    m_playErrorLabel->SetText(String(u"Stop Play before saving or changing scenes."));
                    m_paintDirty = true;
                    return;
                }

                try
                {
                    if (action == SceneCommand::New)
                    {
                        NewEditorScene();
                    }
                    else if (action == SceneCommand::Open)
                    {
                        OpenEditorScene(path);
                    }
                    else if (action == SceneCommand::Save && !m_scenePath.empty())
                    {
                        SaveEditorScene(m_scenePath, false);
                    }
                    else
                    {
                        ShowSceneSaveDialog();
                    }
                }
                catch (const std::exception& error)
                {
                    m_pendingSceneChange.reset();
                    ReportSceneError(action == SceneCommand::Open ? u"Open failed. Current scene kept." :
                        u"Scene command failed. See the editor log.", error);
                }
            }

            SharedPtr<StaticMesh> GetPrimitiveMesh(std::size_t row)
            {
                auto& mesh = m_primitiveMeshes[row];
                if (!mesh)
                {
                    try
                    {
                        mesh = m_assets->LoadStaticMesh(kActorCreations[row].MeshGuid);
                    }
                    catch (const std::runtime_error& error)
                    {
                        PlatformProcess::WriteError(error.what());
                    }
                }
                return mesh;
            }

            bool IsPackageModalOpen() const noexcept
            {
                return m_buildSettings && m_buildSettings->IsBuilding();
            }

            bool IsPackageModalHost(const Widget& root) const noexcept
            {
                return m_buildSettingsHasWindow ? &root == m_buildSettings->GetParent() : &root == m_root.Get();
            }

            bool HitsBuildSettings(float x, float y) const noexcept
            {
                return m_buildSettings && m_buildSettings->GetParent() == m_inputLayout->Get() &&
                    m_buildSettings->ContainsPoint(x, y);
            }

            bool ClickRenderSettings(float x, float y)
            {
                if (!m_renderSettingsWindow || !IsActiveTab(*m_renderSettingsWindow) ||
                    !IsInLayout(*m_renderSettingsWindow, **m_inputLayout) || !m_renderSettingsWindow->ContainsPoint(x, y))
                {
                    return false;
                }
                m_renderSettingsWindow->Click(x, y);
                m_paintDirty = true;
                return true;
            }

            bool ClickBuildSettings(float x, float y)
            {
                if (!HitsBuildSettings(x, y))
                {
                    return false;
                }

                if (m_refreshing)
                {
                    SetSceneStatus(String(u"Wait for Refresh to finish before building."));
                    return true;
                }
                m_buildSettings->Click(x, y, m_scenePath, m_project->GetBrowser().GetSelectedFile(), m_inputApplication);
                if (IsPackageModalOpen())
                {
                    CloseMenu();
                    FinishDrag(true);
                    CancelTabDrag();
                    m_sceneView->ResetGizmo();
                    m_sceneView->EndLook();
                    m_editKeys.Clear();
                    m_pointer.reset();
                    m_project->GetBrowser().Blur();
                    m_properties->GetEditor().FinishEdit(false);
                    if (m_playScene)
                    {
                        m_gameView->CancelUiInput();
                        HandleGameViewFailure();
                    }
                }
                m_paintDirty = true;
                return true;
            }

            bool ClickProjectBrowser(float x, float y, const std::optional<ProjectAssetClick>& previousClick)
            {
                if (!IsActiveTab(*m_project) || !IsInLayout(*m_project, **m_inputLayout) ||
                    !m_project->ContainsPoint(x, y))
                {
                    m_pendingSceneChange.reset();
                    return false;
                }

                auto& browser = m_project->GetBrowser();
                const auto action = browser.Click(x, y);
                const auto& path = browser.GetSelectedFile();
                // Keep a pending discard prompt across both clicks of a repeated Open.
                if (action != ProjectBrowser::ClickResult::File || m_pendingSceneChange != path)
                {
                    m_pendingSceneChange.reset();
                }
                if (action == ProjectBrowser::ClickResult::Refresh)
                {
                    RequestRefresh();
                }
                else if (action == ProjectBrowser::ClickResult::File && !m_playScene && path.extension() == ".libeasset")
                {
                    try
                    {
                        const auto start = Vector2f(x, y);
                        const auto pressedAt = std::chrono::steady_clock::now();
                        auto metadata = LoadAssetMetadata(path);
                        const bool isDoubleClick = previousClick && previousClick->Path == path &&
                            previousClick->Guid == metadata.Guid && pressedAt - previousClick->PressedAt <= kDoubleClickInterval &&
                            (start - previousClick->Start).LengthSquared() < kAssetDragDistanceSquared;

                        // Wait for release so a second press can still start a drag.
                        m_projectAssetDrag.emplace(ProjectAssetDrag
                        {
                            .Metadata = std::move(metadata),
                            .Path = path,
                            .Start = start,
                            .PressedAt = pressedAt,
                            .IsDoubleClick = isDoubleClick,
                            .Source = m_inputApplication,
                        });
                    }
                    catch (const std::exception& error)
                    {
                        ReportSceneError(u"Could not read asset metadata. See the editor log.", error);
                    }
                }

                m_paintDirty = true;
                return true;
            }

            struct AssetDrop
            {
                const PlatformApplication* Application = nullptr;
                WindowPoint Point;
                bool IsScene = false;
                std::optional<PropertiesEditor::FieldIndex> MaterialField;
            };

            std::optional<PropertiesEditor::FieldIndex> FindMaterialField(const Widget& layout, float x, float y) const noexcept
            {
                if (m_playScene || !m_selection.GetActor() || !IsActiveTab(*m_properties) ||
                    !IsInLayout(*m_properties, layout))
                {
                    return std::nullopt;
                }

                const auto hit = m_properties->GetEditor().GetFieldAt(*m_properties, x, y);
                if (hit && !hit->IsLabel && m_componentInspector.GetMaterialTargetAt(hit->Index.Row))
                {
                    return hit->Index;
                }
                return std::nullopt;
            }

            AssetDrop FindAssetDrop(WindowPoint client, bool acceptsMaterial) const noexcept
            {
                const auto screen = m_inputApplication->HasWindow() ? m_inputApplication->ToScreen(client) : client;
                const auto tryWindow = [&](const Widget& layout, const PlatformApplication& application)
                {
                    const auto point = application.HasWindow() ? application.FromScreen(screen) : screen;
                    const auto x = static_cast<float>(point.X);
                    const auto y = static_cast<float>(point.Y);
                    if (!layout.ContainsPoint(x, y))
                    {
                        return AssetDrop();
                    }
                    return AssetDrop
                    {
                        .Application = &application,
                        .Point = point,
                        .IsScene = IsActiveTab(*m_sceneView) && IsInLayout(*m_sceneView, layout) &&
                            m_sceneView->ContainsPoint(x, y),
                        .MaterialField = acceptsMaterial ? FindMaterialField(layout, x, y) : std::nullopt,
                    };
                };

                if (const auto drop = tryWindow(**m_inputLayout, *m_inputApplication); drop.Application)
                {
                    return drop;
                }
                for (auto iterator = m_floatingWindows.rbegin(); iterator != m_floatingWindows.rend(); ++iterator)
                {
                    const auto& window = **iterator;
                    if (!window.IsClosing && &window.Application != m_inputApplication)
                    {
                        if (const auto drop = tryWindow(*window.Root, window.Application); drop.Application)
                        {
                            return drop;
                        }
                    }
                }
                return m_inputApplication == m_mainApplication ? AssetDrop() : tryWindow(*m_root, *m_mainApplication);
            }

            bool HandleProjectAssetDrag(const PlatformEvent& event, InputCapture& capture)
            {
                if (!m_projectAssetDrag || m_projectAssetDrag->Source != m_inputApplication)
                {
                    return false;
                }

                capture.Mouse = true;
                capture.Keyboard = true;
                if (const auto* move = std::get_if<MouseMoveEvent>(&event))
                {
                    m_pointer = *move;
                    const auto point = Vector2f(move->X, move->Y);
                    auto& drag = *m_projectAssetDrag;
                    drag.IsActive |= (point - drag.Start).LengthSquared() >= kAssetDragDistanceSquared;
                    if (drag.IsActive && !drag.CanDrop())
                    {
                        CancelProjectAssetDrag();
                        return true;
                    }
                    const WindowPoint client
                    {
                        point[0], point[1],
                    };
                    const auto drop = drag.IsActive ?
                        FindAssetDrop(client, drag.Metadata.Type == kMaterialAssetType) : AssetDrop();
                    const auto* target = drop.IsScene || drop.MaterialField ? drop.Application : nullptr;
                    m_paintDirty |= drag.Target != target || drag.MaterialField != drop.MaterialField;
                    drag.Target = target;
                    drag.MaterialField = drop.MaterialField;
                }
                else if (const auto* button = std::get_if<MouseButtonEvent>(&event);
                    button && button->Button == MouseButton::Left && !button->IsDown)
                {
                    m_pointer = MouseMoveEvent(button->X, button->Y);
                    auto drag = std::move(*m_projectAssetDrag);
                    CancelProjectAssetDrag();
                    if (button->IsCanceled)
                    {
                        return true;
                    }
                    if (!drag.IsActive)
                    {
                        const auto end = Vector2f(button->X, button->Y);
                        if ((end - drag.Start).LengthSquared() >= kAssetDragDistanceSquared)
                        {
                            return true;
                        }
                        try
                        {
                            SelectAsset(drag.Metadata, drag.Path);
                            if (drag.IsDoubleClick)
                            {
                                m_assetEditorRegistry.Open(drag.Metadata, drag.Path);
                            }
                            else
                            {
                                m_lastAssetClick.emplace(ProjectAssetClick
                                {
                                    .Path = std::move(drag.Path),
                                    .Guid = std::move(drag.Metadata.Guid),
                                    .Start = drag.Start,
                                    .PressedAt = drag.PressedAt,
                                });
                            }
                        }
                        catch (const std::exception& error)
                        {
                            ReportSceneError(u"Could not open asset. See the editor log.", error);
                        }
                    }
                    else
                    {
                        const WindowPoint point
                        {
                            static_cast<float>(button->X), static_cast<float>(button->Y),
                        };
                        const auto drop = FindAssetDrop(point, drag.Metadata.Type == kMaterialAssetType);
                        if (const auto field = drop.MaterialField)
                        {
                            AssignProjectMaterial(drag.Metadata.Guid, m_componentInspector.GetMaterialTargetAt(field->Row));
                        }
                        else if (drop.IsScene)
                        {
                            const auto x = static_cast<int32_t>(drop.Point.X);
                            const auto y = static_cast<int32_t>(drop.Point.Y);
                            if (drag.Metadata.Type == kMaterialAssetType)
                            {
                                ApplyProjectMaterial(drag.Metadata.Guid, x, y);
                            }
                            else if (drag.Metadata.Type == kAnimationClipAssetType)
                            {
                                ApplyProjectAnimation(drag.Metadata.Guid, x, y);
                            }
                            else
                            {
                                PlaceProjectMesh(drag, x, y);
                            }
                        }
                    }
                }
                else if (const auto* key = std::get_if<KeyEvent>(&event); key && key->IsDown && key->KeyCode == Key::Escape)
                {
                    CancelProjectAssetDrag();
                }
                else if (const auto* focus = std::get_if<FocusEvent>(&event); focus && !focus->IsFocused)
                {
                    CancelProjectAssetDrag();
                    return false;
                }
                else if (std::holds_alternative<WindowResizeEvent>(event))
                {
                    CancelProjectAssetDrag();
                    return false;
                }
                return true;
            }

            void CancelProjectAssetDrag() noexcept
            {
                m_projectAssetDrag.reset();
                m_editorClick = false;
                m_paintDirty = true;
            }

            void PlaceProjectMesh(const ProjectAssetDrag& drag, int32_t x, int32_t y)
            {
                const auto scene = m_gameScene.Lock();
                if (!scene)
                {
                    return;
                }
                const auto position = m_sceneView->FindPlacement(*scene, x, y);
                if (!position)
                {
                    return;
                }

                try
                {
                    const auto actor = MakeShared<Actor>();
                    actor->SetName(String(drag.Path.stem().u16string()));
                    actor->GetTransform().Position = *position;
                    if (drag.Metadata.Type == kSkeletalMeshAssetType)
                    {
                        const auto mesh = m_assets->LoadSkeletalMesh(drag.Metadata.Guid);
                        actor->AddComponent<SkeletalMeshComponent>()->SetMesh(mesh);
                    }
                    else
                    {
                        const auto mesh = m_assets->LoadStaticMesh(drag.Metadata.Guid);
                        actor->AddComponent<StaticMeshComponent>()->SetMesh(mesh);
                    }
                    m_sceneEdits.AddActor(*scene, actor);
                    RebuildOutliner(*scene);
                    SelectActor(actor);
                }
                catch (const std::runtime_error& error)
                {
                    PlatformProcess::WriteError(error.what());
                }
            }

            void ApplyProjectMaterial(std::string_view guid, int32_t x, int32_t y)
            {
                const auto scene = m_gameScene.Lock();
                if (!scene)
                {
                    return;
                }
                const auto picked = m_sceneView->Pick(*scene, nullptr, x, y);
                if (!picked || !*picked)
                {
                    return;
                }
                SharedPtr<Component> mesh = (*picked)->GetComponent<StaticMeshComponent>();
                if (!mesh)
                {
                    mesh = (*picked)->GetComponent<SkeletalMeshComponent>();
                }
                if (AssignProjectMaterial(guid, mesh))
                {
                    SelectActor(picked->AsRef());
                }
            }

            bool AssignProjectMaterial(std::string_view guid, const SharedPtr<Component>& component)
            {
                if (!component)
                {
                    return false;
                }
                try
                {
                    const auto material = m_assets->LoadMaterial(guid);
                    if (const auto mesh = dynamic_pointer_cast<StaticMeshComponent>(component))
                    {
                        m_sceneEdits.AssignMaterial(mesh.AsRef(), material);
                    }
                    else if (const auto skeletal = dynamic_pointer_cast<SkeletalMeshComponent>(component))
                    {
                        m_sceneEdits.AssignMaterial(skeletal.AsRef(), material);
                    }
                    else
                    {
                        return false;
                    }
                    m_paintDirty = true;
                    return true;
                }
                catch (const std::exception& error)
                {
                    ReportSceneError(u"Material could not be applied. See the editor log.", error);
                    return false;
                }
            }

            void RevealProjectMaterial(const Component& component)
            {
                SharedPtr<Material> material = nullptr;
                if (const auto* mesh = dynamic_cast<const StaticMeshComponent*>(&component))
                {
                    material = mesh->GetMaterial();
                }
                else if (const auto* skeletal = dynamic_cast<const SkeletalMeshComponent*>(&component))
                {
                    material = skeletal->GetMaterial();
                }

                if (!ShowEditorWindow(kProjectId))
                {
                    return;
                }
                if (material)
                {
                    if (const auto path = m_assets->FindPath(material->GetGuid()))
                    {
                        m_project->GetBrowser().RevealFile(*path);
                    }
                }
                for (const auto& window : m_floatingWindows)
                {
                    if (!window->IsClosing && IsInLayout(*m_project, *window->Root))
                    {
                        window->Application.ActivateWindow();
                        return;
                    }
                }
                if (m_inputApplication != m_mainApplication && IsInLayout(*m_project, *m_root))
                {
                    m_mainApplication->ActivateWindow();
                }
            }

            void ApplyProjectAnimation(std::string_view guid, int32_t x, int32_t y)
            {
                const auto scene = m_gameScene.Lock();
                if (!scene)
                {
                    return;
                }
                const auto picked = m_sceneView->Pick(*scene, nullptr, x, y);
                if (!picked || !*picked)
                {
                    return;
                }
                try
                {
                    const auto clip = m_assets->LoadAnimationClip(guid);
                    const auto skeleton = clip->GetSkeletonGuid();
                    bool applied = false;
                    (*picked)->ForEachComponent([&](Component& component)
                    {
                        auto* meshComponent = dynamic_cast<SkeletalMeshComponent*>(&component);
                        if (meshComponent == nullptr)
                        {
                            return;
                        }
                        const auto mesh = meshComponent->GetMesh();
                        if (mesh && mesh->GetSkeleton().GetGuid() == skeleton)
                        {
                            meshComponent->SetClip(clip);
                            meshComponent->SetTickEnabled(true);
                            applied = true;
                        }
                    });
                    if (!applied)
                    {
                        throw std::invalid_argument("The Actor has no mesh using the animation's skeleton.");
                    }
                    SelectActor(picked->AsRef());
                }
                catch (const std::exception& error)
                {
                    ReportSceneError(u"Animation could not be applied. See the editor log.", error);
                }
            }

            bool BeginTabPress(float x, float y)
            {
                auto* group = FindTabGroup(*m_inputLayout->Get(), x, y);
                if (!group || !group->HitsTabBar(x, y))
                {
                    return false;
                }

                if (auto* tab = group->GetTabAt(x, y))
                {
                    m_tabDrag.emplace(TabDrag
                    {
                        .Window = tab->AsRef().AsPtr(),
                        .Origin = Vector2f(x, y),
                        .SourceApplication = m_inputApplication,
                    });
                }
                return true;
            }

            void CancelTabDrag() noexcept
            {
                if (m_tabDrag)
                {
                    if (m_tabDrag->ShowsPreview)
                    {
                        m_tabDrag->SourceApplication->HideDragPreview();
                    }
                    m_tabDrag.reset();
                    m_editorClick = false;
                    m_paintDirty = true;
                }
            }

            enum class DockEdge
            {
                None,
                Left,
                Right,
                Top,
                Bottom,
            };

            struct TabDrop
            {
                EditorTabGroup* Group = nullptr;
                SharedPtr<Widget>* Layout = nullptr;
                const PlatformApplication* Application = nullptr;
                DockEdge Edge = DockEdge::None;
                std::size_t Index = 0;
                SlateRect Marker;
            };

            TabDrop FindTabDrop(Widget& root, EditorTabGroup& source, EditorWindow& window, float x, float y)
            {
                auto* group = FindTabGroup(root, x, y);
                if (!group)
                {
                    return {};
                }

                const auto bounds = group->GetBounds();
                DockEdge edge = DockEdge::None;
                if (!group->HitsTabBar(x, y) && group->GetActiveWindow() &&
                    (group != &source || source.GetChildCount() > 1))
                {
                    const auto local = group->GetGeometry().RootToLocal(SlatePoint
                    {
                        x, y,
                    });
                    const auto left = local.X / bounds.Width;
                    const auto top = local.Y / bounds.Height;
                    auto nearest = 0.2f;
                    const auto consider = [&](float distance, DockEdge candidate)
                    {
                        if (distance < nearest)
                        {
                            nearest = distance;
                            edge = candidate;
                        }
                    };
                    if (bounds.Width >= 200.0f)
                    {
                        consider(left, DockEdge::Left);
                        consider(1.0f - left, DockEdge::Right);
                    }
                    if (bounds.Height >= 140.0f)
                    {
                        consider(top, DockEdge::Top);
                        consider(1.0f - top, DockEdge::Bottom);
                    }
                }
                if (edge != DockEdge::None)
                {
                    auto marker = bounds;
                    if (edge == DockEdge::Left || edge == DockEdge::Right)
                    {
                        marker.Width = std::floor((bounds.Width - Splitter::kHandleSize) * 0.5f);
                        if (edge == DockEdge::Right)
                        {
                            marker.X += bounds.Width - marker.Width;
                        }
                    }
                    else
                    {
                        marker.Height = std::floor((bounds.Height - Splitter::kHandleSize) * 0.5f);
                        if (edge == DockEdge::Bottom)
                        {
                            marker.Y += bounds.Height - marker.Height;
                        }
                    }
                    return TabDrop
                    {
                        .Group = group,
                        .Edge = edge,
                        .Marker = marker,
                    };
                }

                if (!source.CanMoveTab(window, *group))
                {
                    return {};
                }
                const auto index = group->GetInsertionIndex(x, y);
                return TabDrop
                {
                    .Group = group,
                    .Index = index,
                    .Marker = group->GetInsertionMarker(index),
                };
            }

            TabDrop FindDesktopDrop(EditorTabGroup& source, EditorWindow& window, WindowPoint screen)
            {
                const auto tryWindow = [&](SharedPtr<Widget>& layout, const PlatformApplication& application)
                {
                    const auto point = application.HasWindow() ? application.FromScreen(screen) : screen;
                    const auto x = static_cast<float>(point.X);
                    const auto y = static_cast<float>(point.Y);
                    if (!layout->ContainsPoint(x, y))
                    {
                        if (&application == m_mainApplication && HitsWindowControl(*m_root, m_toolbarBounds, x, y))
                        {
                            return TabDrop
                            {
                                .Application = &application,
                                .Marker = SlateRect(),
                            };
                        }
                        return TabDrop();
                    }

                    auto drop = FindTabDrop(*layout, source, window, x, y);
                    drop.Layout = &layout;
                    drop.Application = &application;
                    return drop;
                };

                if (auto drop = tryWindow(*m_inputLayout, *m_inputApplication); drop.Application)
                {
                    return drop;
                }

                for (auto iterator = m_floatingWindows.rbegin(); iterator != m_floatingWindows.rend(); ++iterator)
                {
                    auto& floating = **iterator;
                    if (floating.IsClosing || &floating.Application == m_inputApplication)
                    {
                        continue;
                    }
                    if (auto drop = tryWindow(floating.Root, floating.Application); drop.Application)
                    {
                        return drop;
                    }
                }

                return m_inputApplication != m_mainApplication ? tryWindow(m_root, *m_mainApplication) : TabDrop();
            }

            static DockLayoutNode CaptureLayout(const Widget& widget)
            {
                if (const auto* group = dynamic_cast<const EditorTabGroup*>(&widget))
                {
                    DockLayoutNode node;
                    node.Tabs = group->GetOpenTabIds();
                    if (const auto* active = group->GetActiveTabId())
                    {
                        node.ActiveTab = static_cast<std::size_t>(std::ranges::find(node.Tabs, *active) - node.Tabs.begin());
                    }
                    return node;
                }
                if (const auto* splitter = dynamic_cast<const Splitter*>(&widget); splitter && splitter->GetChildCount() == 2)
                {
                    return DockLayoutNode
                    {
                        .Children =
                        {
                            std::make_unique<DockLayoutNode>(CaptureLayout(*splitter->GetChild(0))),
                            std::make_unique<DockLayoutNode>(CaptureLayout(*splitter->GetChild(1))),
                        },
                        .IsHorizontal = splitter->IsHorizontal(),
                        .Ratio = splitter->GetRatio(),
                        .MinimumSizes = splitter->GetMinimumSizes(),
                        .Tabs = {},
                    };
                }

                throw std::runtime_error("Unsupported widget in an editor dock layout.");
            }

            static void CollectGroups(Widget& widget, std::vector<SharedPtr<EditorTabGroup>>& groups)
            {
                if (auto* group = dynamic_cast<EditorTabGroup*>(&widget))
                {
                    groups.push_back(group->AsRef().AsPtr());
                }
                else if (auto* panel = dynamic_cast<Panel*>(&widget))
                {
                    for (std::size_t index = 0; index < panel->GetChildCount(); ++index)
                    {
                        CollectGroups(*panel->GetChild(index), groups);
                    }
                }
            }

            struct StagedTabGroup
            {
                const DockLayoutNode* Layout;
                SharedPtr<EditorTabGroup> Group;
            };

            static SharedRef<Widget> StageLayout(const DockLayoutNode& node, std::vector<StagedTabGroup>& groups)
            {
                if (node.Children[0])
                {
                    const auto splitter = MakeShared<Splitter>();
                    splitter->SetHorizontal(node.IsHorizontal);
                    splitter->SetRatio(node.Ratio);
                    splitter->SetMinimumSizes(node.MinimumSizes[0], node.MinimumSizes[1]);
                    for (const auto& child : node.Children)
                    {
                        splitter->AddChild(StageLayout(*child, groups));
                    }
                    return splitter;
                }

                const auto group = MakeShared<EditorTabGroup>();
                groups.push_back(StagedTabGroup
                {
                    .Layout = &node,
                    .Group = group,
                });
                return group;
            }

            std::unique_ptr<FloatingWindow> CreateFloatingWindow(const SharedRef<Widget>& root,
                const WindowGeometry& bounds, std::string title = "libeEngine - Floating",
                std::optional<WindowPlacement> placement = std::nullopt)
            {
                auto window = std::make_unique<FloatingWindow>();
                window->Owner = m_engine;
                window->Root = root;
                window->Application.OpenWindow(WindowDesc
                {
                    .Title = std::move(title),
                    .Width = bounds.Width,
                    .Height = bounds.Height,
                    .Position = bounds.Position,
                    .Placement = placement,
                });

                const auto surface = window->Application.GetWindowSurface();
                window->Renderer.Initialize(surface);
                root->Arrange(SlateRect
                {
                    .Width = static_cast<float>(surface.Width),
                    .Height = static_cast<float>(surface.Height),
                });
                return window;
            }

            std::unique_ptr<FloatingWindow> CreateBuildSettings(const WindowGeometry& bounds,
                std::optional<WindowPlacement> placement = std::nullopt)
            {
                const auto settings = MakeShared<BuildSettingsWindow>(
                    m_project->GetBrowser().GetRoot().parent_path(), m_buildService);
                settings->OnOpen();
                auto window = CreateFloatingWindow(MakeShared<EditorWindowHost>(settings), bounds, "Build Settings", placement);
                window->IsUtility = true;
                m_buildSettings = settings;
                m_buildSettingsHasWindow = true;
                return window;
            }

            void OpenBuildSettings()
            {
                for (const auto& window : m_floatingWindows)
                {
                    if (window->IsUtility && !window->IsClosing)
                    {
                        window->Application.ActivateWindow();
                        return;
                    }
                }

                try
                {
                    const auto main = m_mainApplication->GetWindowGeometry();
                    auto window = CreateBuildSettings(WindowGeometry
                    {
                        .Position =
                        {
                            main.Position.X + 100, main.Position.Y + 80,
                        },
                        .Width = 600,
                        .Height = 420,
                    });
                    m_floatingWindows.push_back(std::move(window));
                }
                catch (const std::exception& error)
                {
                    ReportSceneError(u"Could not open Build Settings. See the editor log.", error);
                }
            }

            void RestoreDockLayout()
            {
                auto layout = std::exchange(m_startupLayout, std::nullopt);
                if (!layout)
                {
                    return;
                }

                std::vector<SharedPtr<EditorTabGroup>> sources;
                std::vector<StagedTabGroup> targets;
                std::vector<std::unique_ptr<FloatingWindow>> floating;
                SharedPtr<Widget> root;
                const auto sourceOf = [&](const String& id)
                {
                    const auto source = std::ranges::find_if(sources, [&](const auto& group)
                    {
                        return group->FindRegisteredWindow(id) != nullptr;
                    });
                    return source == sources.end() ? nullptr : source->Get();
                };
                try
                {
                    if (layout->IsLegacy)
                    {
                        AddProjectToLegacyLayout(*layout);
                    }

                    CollectGroups(*m_root, sources);
                    PruneDockLayout(*layout, [&](const String& id)
                    {
                        return sourceOf(id) || id == kBuildSettingsId;
                    });
                    // Offscreen hosts restore the main tree without opening OS windows.
                    if (!m_mainApplication->HasWindow() && !layout->Floating.empty())
                    {
                        return;
                    }
                    root = StageLayout(layout->Main, targets);
                    for (const auto& window : layout->Floating)
                    {
                        const auto placement = layout->HasFramePlacements
                            ? std::optional(window.Placement) : std::nullopt;
                        if (window.Root.Tabs == std::vector<String>{kBuildSettingsId})
                        {
                            floating.push_back(CreateBuildSettings(window.Placement.Normal, placement));
                        }
                        else
                        {
                            floating.push_back(CreateFloatingWindow(StageLayout(window.Root, targets),
                                window.Placement.Normal, "libeEngine - Floating", placement));
                        }
                    }

                    std::set<String> used;
                    for (const auto& target : targets)
                    {
                        for (const auto& id : target.Layout->Tabs)
                        {
                            if (!sourceOf(id) || !used.insert(id).second)
                            {
                                throw std::runtime_error("The layout contains an unavailable or duplicate editor tab ID.");
                            }
                        }
                    }
                    for (const auto& id : used)
                    {
                        if (!sourceOf(id)->Open(id))
                        {
                            throw std::runtime_error("Could not reopen a saved editor window.");
                        }
                    }
                }
                catch (const std::exception& error)
                {
                    std::fprintf(stderr, "Could not restore the editor layout: %s\n", error.what());
                    return;
                }

                for (const auto& target : targets)
                {
                    const auto& tabs = target.Layout->Tabs;
                    for (std::size_t index = 0; index < tabs.size(); ++index)
                    {
                        const auto& id = tabs[index];
                        auto* source = sourceOf(id);
                        source->MoveTab(*source->FindOpenTab(id), *target.Group, index);
                    }
                    if (!tabs.empty())
                    {
                        target.Group->Open(tabs[target.Layout->ActiveTab]);
                    }
                }

                for (const auto& source : sources)
                {
                    for (const auto& id : source->GetOpenTabIds())
                    {
                        source->Close(id);
                    }
                    if (source->HasRegisteredWindows())
                    {
                        if (auto* parent = source->GetParent())
                        {
                            parent->RemoveChild(*source);
                        }
                        m_detachedGroups.push_back(source);
                    }
                }

                auto previous = std::exchange(m_root, std::move(root));
                if (std::ranges::none_of(m_detachedGroups, [&](const auto& group)
                {
                    return group.Get() == previous.Get();
                }))
                {
                    previous.Destroy();
                }
                m_floatingWindows = std::move(floating);
                m_root->Measure();
                m_paintDirty = true;
            }

            static void AddProjectToLegacyLayout(DockLayout& layout)
            {
                const auto findOutliner = [](this const auto& find, DockLayoutNode& node) -> DockLayoutNode*
                {
                    if (std::ranges::find(node.Tabs, kOutlinerId) != node.Tabs.end())
                    {
                        return &node;
                    }
                    for (auto& child : node.Children)
                    {
                        if (child)
                        {
                            if (auto* match = find(*child))
                            {
                                return match;
                            }
                        }
                    }
                    return nullptr;
                };

                auto* location = findOutliner(layout.Main);
                for (auto& window : layout.Floating)
                {
                    if (!location)
                    {
                        location = findOutliner(window.Root);
                    }
                }
                if (!location)
                {
                    location = &layout.Main;
                }

                auto previous = std::make_unique<DockLayoutNode>(std::move(*location));
                auto project = std::make_unique<DockLayoutNode>();
                project->Tabs.push_back(kProjectId);
                *location = DockLayoutNode
                {
                    .Children =
                    {
                        std::move(previous), std::move(project),
                    },
                    .IsHorizontal = false,
                    .Ratio = 0.6f,
                    .MinimumSizes =
                    {
                        160.0f, 130.0f,
                    },
                    .Tabs = {},
                };
            }

            void FloatTab(EditorTabGroup& source, EditorWindow& window, WindowPoint position)
            {
                const auto group = MakeShared<EditorTabGroup>();
                const auto size = source.GetBounds();
                auto floating = CreateFloatingWindow(group, WindowGeometry
                {
                    .Position = position,
                    .Width = static_cast<uint32_t>(std::clamp(size.Width, 320.0f, 800.0f)),
                    .Height = static_cast<uint32_t>(std::clamp(size.Height, 240.0f, 560.0f)),
                });
                floating->Home = source.AsRef().AsPtr();
                m_floatingWindows.reserve(m_floatingWindows.size() + 1);
                source.MoveTab(window, *group, 0);
                m_floatingWindows.push_back(std::move(floating));
            }

            static EditorTabGroup* FindGroup(Widget& widget, bool requireOpen) noexcept
            {
                if (auto* group = dynamic_cast<EditorTabGroup*>(&widget))
                {
                    return !requireOpen || group->GetChildCount() != 0 ? group : nullptr;
                }
                if (auto* panel = dynamic_cast<Panel*>(&widget))
                {
                    for (std::size_t index = 0; index < panel->GetChildCount(); ++index)
                    {
                        if (auto* group = FindGroup(*panel->GetChild(index), requireOpen))
                        {
                            return group;
                        }
                    }
                }
                return nullptr;
            }

            void DockClosedWindow(FloatingWindow& window)
            {
                const auto home = window.Home.Lock();
                const auto activeGroup = FindGroup(*m_root, false);
                auto& target = home && IsInLayout(*home, *m_root) ? *home : *activeGroup;
                while (auto* source = FindGroup(*window.Root, true))
                {
                    auto& host = static_cast<EditorWindowHost&>(*source->GetChild(0));
                    source->MoveTab(*host.GetWindow(), target, target.GetInsertionIndex(-1, -1));
                }
            }

            void SplitTabGroup(EditorTabGroup& source, EditorWindow& window, const TabDrop& drop)
            {
                const auto retainedGroup = drop.Group->AsRef();
                const auto splitter = MakeShared<Splitter>();
                const auto group = MakeShared<EditorTabGroup>();
                const bool horizontal = drop.Edge == DockEdge::Left || drop.Edge == DockEdge::Right;
                const bool first = drop.Edge == DockEdge::Left || drop.Edge == DockEdge::Top;
                splitter->SetHorizontal(horizontal);
                splitter->SetMinimumSizes(horizontal ? 96.0f : 64.0f, horizontal ? 96.0f : 64.0f);

                const auto bounds = (*drop.Layout)->GetBounds();
                auto* parent = drop.Group->GetParent();
                splitter->AddChild(group);
                if (parent)
                {
                    parent->ReplaceChild(*drop.Group, splitter);
                }
                else
                {
                    *drop.Layout = splitter;
                }

                try
                {
                    if (!first)
                    {
                        splitter->RemoveChild(*group);
                    }
                    splitter->AddChild(retainedGroup);
                    if (!first)
                    {
                        splitter->AddChild(group);
                    }
                    source.MoveTab(window, *group, 0);
                }
                catch (...)
                {
                    if (retainedGroup->GetParent() == splitter.Get())
                    {
                        splitter->RemoveChild(*retainedGroup);
                    }
                    if (parent)
                    {
                        parent->ReplaceChild(*splitter, retainedGroup);
                    }
                    else
                    {
                        *drop.Layout = retainedGroup;
                    }
                    (*drop.Layout)->Measure();
                    (*drop.Layout)->Arrange(bounds);
                    throw;
                }
                (*drop.Layout)->Measure();
                (*drop.Layout)->Arrange(bounds);
                m_paintDirty = true;
            }

            void CollapseEmptyGroup(EditorTabGroup& group, SharedPtr<Widget>& layout)
            {
                if (group.GetChildCount() != 0)
                {
                    return;
                }
                auto* splitter = dynamic_cast<Splitter*>(group.GetParent());
                if (!splitter || splitter->GetChildCount() != 2)
                {
                    return;
                }

                const auto retained = splitter->AsRef().AsPtr();
                const auto bounds = layout->GetBounds();
                auto* sibling = splitter->GetChild(splitter->GetChild(0) == &group ? 1 : 0);
                if (group.HasRegisteredWindows())
                {
                    m_detachedGroups.push_back(group.AsRef().AsPtr());
                    splitter->RemoveChild(group);
                }
                const auto replacement = splitter->RemoveChild(*sibling).AsRef();
                if (auto* parent = splitter->GetParent())
                {
                    parent->ReplaceChild(*splitter, replacement);
                }
                else
                {
                    layout = replacement;
                }
                retained.Destroy();
                layout->Measure();
                layout->Arrange(bounds);
                m_paintDirty = true;
            }

            static EditorTabGroup* FindEmptySplitGroup(Widget& widget) noexcept
            {
                if (auto* group = dynamic_cast<EditorTabGroup*>(&widget))
                {
                    const auto* parent = dynamic_cast<const Splitter*>(group->GetParent());
                    return group->GetChildCount() == 0 && parent && parent->GetChildCount() == 2 ? group : nullptr;
                }
                if (auto* panel = dynamic_cast<Panel*>(&widget))
                {
                    for (std::size_t index = 0; index < panel->GetChildCount(); ++index)
                    {
                        if (auto* group = FindEmptySplitGroup(*panel->GetChild(index)))
                        {
                            return group;
                        }
                    }
                }
                return nullptr;
            }

            void CompactLayout(SharedPtr<Widget>& layout)
            {
                while (auto* empty = FindEmptySplitGroup(*layout))
                {
                    CollapseEmptyGroup(*empty, layout);
                }
            }

            void RestoreOpenedGroups()
            {
                const auto opened = std::ranges::find_if(m_detachedGroups, [](const auto& group)
                {
                    return group && group->GetChildCount() != 0;
                });
                if (opened == m_detachedGroups.end())
                {
                    return;
                }

                const auto group = opened->AsRef();
                const auto bounds = m_root->GetBounds();
                if (auto* empty = dynamic_cast<EditorTabGroup*>(m_root.Get()); empty && empty->GetChildCount() == 0)
                {
                    const auto previous = empty->AsRef().AsPtr();
                    if (empty->HasRegisteredWindows())
                    {
                        *opened = previous;
                    }
                    else
                    {
                        m_detachedGroups.erase(opened);
                    }
                    m_root = group;
                }
                else
                {
                    const auto splitter = MakeShared<Splitter>();
                    splitter->SetRatio(0.65f);
                    splitter->AddChild(m_root.AsRef());
                    try
                    {
                        splitter->AddChild(group);
                    }
                    catch (...)
                    {
                        splitter->RemoveChild(*m_root);
                        throw;
                    }
                    m_root = splitter;
                    m_detachedGroups.erase(opened);
                }

                m_root->Measure();
                m_root->Arrange(bounds);
                m_paintDirty = true;
            }

            bool HandleTabDrag(const PlatformEvent& event, InputCapture& capture)
            {
                if (!m_tabDrag || m_tabDrag->SourceApplication != m_inputApplication)
                {
                    return false;
                }

                const auto window = m_tabDrag->Window.Lock();
                auto* source = window ? GetDockGroup(*window) : nullptr;
                if (!source)
                {
                    CancelTabDrag();
                    return false;
                }

                capture.Mouse = true;
                capture.Keyboard = true;
                if (const auto* move = std::get_if<MouseMoveEvent>(&event))
                {
                    m_pointer = *move;
                    const auto x = static_cast<float>(move->X);
                    const auto y = static_cast<float>(move->Y);
                    constexpr float kDragThreshold = 5.0f;
                    m_tabDrag->IsDragging |=
                        std::max(std::abs(x - m_tabDrag->Origin[0]), std::abs(y - m_tabDrag->Origin[1])) >= kDragThreshold;

                    const bool hasWindow = m_inputApplication->HasWindow();
                    const WindowPoint client{x, y};
                    const auto screen = hasWindow ? m_inputApplication->ToScreen(client) : client;
                    const auto drop = m_tabDrag->IsDragging ? FindDesktopDrop(*source, *window, screen) : TabDrop();
                    m_paintDirty |= drop.Marker != m_tabDrag->Marker || drop.Application != m_tabDrag->MarkerApplication ||
                        (drop.Edge != DockEdge::None) != m_tabDrag->ShowsSplit;
                    m_tabDrag->Marker = drop.Marker;
                    m_tabDrag->MarkerApplication = drop.Application;
                    m_tabDrag->ShowsSplit = drop.Edge != DockEdge::None;
                    const bool showsPreview = hasWindow && m_tabDrag->IsDragging && !drop.Application;
                    if (showsPreview)
                    {
                        m_inputApplication->ShowDragPreview(screen);
                    }
                    else if (m_tabDrag->ShowsPreview)
                    {
                        m_inputApplication->HideDragPreview();
                    }
                    m_tabDrag->ShowsPreview = showsPreview;
                    return true;
                }

                if (const auto* button = std::get_if<MouseButtonEvent>(&event))
                {
                    if (button->Button == MouseButton::Left && !button->IsDown)
                    {
                        const auto x = static_cast<float>(button->X);
                        const auto y = static_cast<float>(button->Y);
                        const bool dragging = m_tabDrag->IsDragging;
                        CancelTabDrag();
                        if (button->IsCanceled)
                        {
                            return true;
                        }

                        if (dragging)
                        {
                            const bool hasWindow = m_inputApplication->HasWindow();
                            const WindowPoint client{x, y};
                            const auto screen = hasWindow ? m_inputApplication->ToScreen(client) : client;
                            const auto drop = FindDesktopDrop(*source, *window, screen);
                            if (drop.Edge != DockEdge::None)
                            {
                                SplitTabGroup(*source, *window, drop);
                            }
                            else if (drop.Group)
                            {
                                source->MoveTab(*window, *drop.Group, drop.Index);
                            }
                            else if (hasWindow && !drop.Application)
                            {
                                FloatTab(*source, *window, screen);
                            }
                            CollapseEmptyGroup(*source, *m_inputLayout);
                        }
                        else if (source->GetTabAt(x, y) == window.Get())
                        {
                            source->SelectTab(x, y);
                        }
                    }
                    return true;
                }

                if (const auto* key = std::get_if<KeyEvent>(&event); key && key->IsDown && key->KeyCode == Key::Escape)
                {
                    CancelTabDrag();
                }
                return !std::holds_alternative<FocusEvent>(event);
            }

            MouseCursor ResolveMouseCursor()
            {
                if (m_menu)
                {
                    return MouseCursor::Arrow;
                }
                if (auto splitter = m_captured.Lock())
                {
                    return splitter->IsHorizontal() ? MouseCursor::ResizeHorizontal : MouseCursor::ResizeVertical;
                }
                if (m_properties->GetEditor().IsDragging())
                {
                    return MouseCursor::ResizeHorizontal;
                }
                if (m_pointerApplication != m_inputApplication || !m_pointer || !*m_inputLayout)
                {
                    return MouseCursor::Arrow;
                }

                const auto x = static_cast<float>(m_pointer->X);
                const auto y = static_cast<float>(m_pointer->Y);
                if (const auto* splitter = FindSplitterHandle(*m_inputLayout->Get(), x, y))
                {
                    return splitter->IsHorizontal() ? MouseCursor::ResizeHorizontal : MouseCursor::ResizeVertical;
                }
                if (const auto properties = m_properties; IsInLayout(*properties, **m_inputLayout) && IsActiveTab(*properties))
                {
                    const auto field = m_properties->GetEditor().GetFieldAt(*properties, x, y);
                    if (field && field->IsLabel && m_properties->GetEditor().IsFieldDraggable(field->Index))
                    {
                        return MouseCursor::ResizeHorizontal;
                    }
                }
                return MouseCursor::Arrow;
            }

            std::optional<std::size_t> FindOutlinerItem(const SharedPtr<Actor>& selected) const noexcept
            {
                if (!selected)
                {
                    return std::nullopt;
                }

                for (std::size_t row = 0; row < m_actors.size(); ++row)
                {
                    if (m_actors[row].Lock() == selected)
                    {
                        return row + 1;
                    }
                }
                return std::nullopt;
            }

            void SelectOutlinerRow(const OutlinerWindow& outliner, float x, float y)
            {
                const auto item = outliner.GetTree()->HitTest(x, y);
                SelectActor(item && *item != 0 ? m_actors[*item - 1].Lock() : nullptr);
            }

            struct OutlinerDrop
            {
                SharedPtr<Actor> Parent;
                SharedPtr<Actor> Sibling;
                TreeView::DropTarget Indicator;
            };

            std::optional<OutlinerDrop> FindOutlinerDrop(const Actor& child, float x, float y) const
            {
                const auto& outliner = *m_outlinerRegion;
                if (!IsActiveTab(outliner) || !IsInLayout(outliner, **m_inputLayout))
                {
                    return std::nullopt;
                }

                const auto& tree = outliner.GetTree();
                const auto target = tree->FindDropTarget(x, y);
                if (!target)
                {
                    return std::nullopt;
                }

                SharedPtr<Actor> parent;
                SharedPtr<Actor> sibling;
                if (target->Item && *target->Item != 0)
                {
                    auto row = *target->Item;
                    const auto actor = m_actors[row - 1].Lock();
                    if (!actor || actor->GetScene() != child.GetScene())
                    {
                        return std::nullopt;
                    }
                    if (target->Zone == TreeView::DropZone::On)
                    {
                        // Dropping into the indentation selects a shallower parent.
                        const auto depth = std::max(1u, target->Depth);
                        auto rowDepth = uint32_t{1};
                        for (auto ancestor = actor->GetParent(); ancestor; ancestor = ancestor->GetParent())
                        {
                            ++rowDepth;
                        }
                        if (depth < rowDepth)
                        {
                            for (auto n = rowDepth - depth + 1; n != 0; --n)
                            {
                                row = *tree->GetParentItem(row);
                            }
                        }
                        if (row != 0)
                        {
                            parent = m_actors[row - 1].Lock();
                        }
                    }
                    else
                    {
                        if (actor.Get() == &child)
                        {
                            return std::nullopt;
                        }
                        sibling = actor;
                        parent = actor->GetParent();
                    }
                }
                if (!sibling && parent == child.GetParent())
                {
                    return std::nullopt;
                }
                for (auto ancestor = parent; ancestor; ancestor = ancestor->GetParent())
                {
                    if (ancestor.Get() == &child)
                    {
                        return std::nullopt;
                    }
                }

                return OutlinerDrop
                {
                    .Parent = parent,
                    .Sibling = sibling,
                    .Indicator = sibling ? *target : TreeView::DropTarget
                    {
                        .Item = parent ? FindOutlinerItem(parent) : std::optional<std::size_t>(0),
                    },
                };
            }

            void PreviewOutlinerDrop(float x, float y)
            {
                const auto child = m_outlinerDrag->Child.Lock();
                const auto drop = child ? FindOutlinerDrop(*child, x, y) : std::nullopt;
                m_outlinerRegion->GetTree()->SetDropIndicator(drop ? std::optional(drop->Indicator) : std::nullopt);
            }

            bool HandleOutlinerDrag(const PlatformEvent& event, InputCapture& capture)
            {
                if (!m_outlinerDrag || m_outlinerDrag->Source != m_inputApplication)
                {
                    return false;
                }

                if (const auto* focus = std::get_if<FocusEvent>(&event); focus && !focus->IsFocused)
                {
                    CancelOutlinerDrag();
                    return false;
                }
                if (std::holds_alternative<WindowResizeEvent>(event))
                {
                    CancelOutlinerDrag();
                    return false;
                }
                if (std::holds_alternative<MouseWheelEvent>(event))
                {
                    return false;
                }
                if (const auto* button = std::get_if<MouseButtonEvent>(&event);
                    button && button->IsDown && button->Button != MouseButton::Left)
                {
                    CancelOutlinerDrag();
                    return true;
                }

                capture.Mouse = true;
                capture.Keyboard = true;
                if (const auto* move = std::get_if<MouseMoveEvent>(&event))
                {
                    m_pointer = *move;
                    auto& drag = *m_outlinerDrag;
                    const auto point = m_outlinerRegion->RootToLayout(SlatePoint
                    {
                        static_cast<float>(move->X), static_cast<float>(move->Y),
                    });
                    constexpr float kDragThreshold = 5.0f;
                    drag.IsActive |= (Vector2f(point.X, point.Y) - drag.Origin).LengthSquared() >=
                        kDragThreshold * kDragThreshold;
                    if (drag.IsActive)
                    {
                        PreviewOutlinerDrop(static_cast<float>(move->X), static_cast<float>(move->Y));
                    }
                }
                else if (const auto* button = std::get_if<MouseButtonEvent>(&event);
                    button && button->Button == MouseButton::Left && !button->IsDown)
                {
                    m_pointer = MouseMoveEvent
                    {
                        button->X, button->Y,
                    };
                    const auto child = m_outlinerDrag->Child.Lock();
                    const bool commit = m_outlinerDrag->IsActive && !button->IsCanceled;
                    CancelOutlinerDrag();
                    if (commit && child)
                    {
                        const auto drop = FindOutlinerDrop(*child, static_cast<float>(button->X), static_cast<float>(button->Y));
                        if (drop)
                        {
                            ChangeActorParent(child.AsRef(), drop->Parent, drop->Sibling,
                                drop->Indicator.Zone == TreeView::DropZone::After);
                        }
                    }
                }
                else if (const auto* key = std::get_if<KeyEvent>(&event);
                    key && key->IsDown && key->KeyCode == Key::Escape)
                {
                    CancelOutlinerDrag();
                }
                return true;
            }

            void CancelOutlinerDrag() noexcept
            {
                if (m_outlinerDrag)
                {
                    m_outlinerDrag.reset();
                    m_outlinerRegion->GetTree()->SetDropIndicator(std::nullopt);
                    m_editorClick = false;
                }
            }

            void ChangeActorParent(const SharedRef<Actor>& child, const SharedPtr<Actor>& parent,
                const SharedPtr<Actor>& sibling = nullptr, bool afterSibling = false)
            {
                const auto scene = m_gameScene.Lock();
                if (!scene || m_playScene || !scene->ContainsActor(child))
                {
                    return;
                }

                try
                {
                    if (m_sceneEdits.SetActorParent(child, parent, sibling, afterSibling))
                    {
                        RebuildOutliner(*scene);
                        SelectActor(child.AsPtr());
                    }
                }
                catch (const std::exception& error)
                {
                    ReportSceneError(u"Actor hierarchy could not be changed. See the editor log.", error);
                }
            }

            void SelectActor(const SharedPtr<Actor>& actor)
            {
                if (const auto item = FindOutlinerItem(actor))
                {
                    m_outlinerRegion->GetTree()->RevealItem(*item);
                }
                if (!m_selection.GetAsset() && actor == m_selection.GetActor() && (actor || !m_selectedName))
                {
                    return;
                }

                CloseMenu();
                m_selection.SetActor(actor);
                m_sceneView->ResetGizmo();
                m_selectedName.reset();
                m_cursorDirty = true;
                m_paintDirty = true;
                RebuildProperties(actor);

                if (!actor)
                {
                    return;
                }

                m_selectedName = actor->GetName();
            }

            AssetEditor* GetSelectedAssetEditor() const
            {
                const auto& asset = m_selection.GetAsset();
                if (asset)
                {
                    const auto found = m_assetEditors.find(asset->Guid);
                    if (found != m_assetEditors.end())
                    {
                        return found->second.get();
                    }
                }
                return nullptr;
            }

            void SelectAsset(const AssetMetadata& metadata, const std::filesystem::path& path)
            {
                m_properties->GetEditor().FinishEdit(false);
                CloseMenu();
                m_sceneView->ResetGizmo();
                m_selectedName.reset();
                m_selection.SetAsset(metadata);
                m_properties->GetEditor().Clear();
                m_properties->ClearRows();
                m_paintDirty = true;
                m_cursorDirty = true;
                auto& editor = m_assetEditors[metadata.Guid];
                if (!editor)
                {
                    editor = m_assetEditorRegistry.Create(metadata.Type, *m_assets,
                        metadata.Guid, m_project->GetBrowser().GetRoot(), m_editHistory);
                }
                if (editor)
                {
                    editor->Build(m_properties->GetEditor(), m_drawers);
                    return;
                }
                m_properties->GetEditor().AddSection(String(path.stem().u16string()));
                m_properties->GetEditor().AddText(String(u"Type"),
                {
                    .Read = [type = String(std::u16string(metadata.Type.begin(), metadata.Type.end()))]
                    {
                        return type;
                    },
                    .Write = {},
                });
                m_properties->GetEditor().AddText(String(u"File"),
                {
                    .Read = [name = String(path.filename().u16string())]
                    {
                        return name;
                    },
                    .Write = {},
                });
                m_properties->GetEditor().AddHeading(String(metadata.Type == kSceneAssetType ?
                    u"Use Open Scene to edit this scene" : u"No asset editor is registered for this type"));
            }

            void RebuildProperties(const SharedPtr<Actor>& actor)
            {
                m_properties->GetEditor().FinishEdit(false);
                m_properties->GetEditor().Clear();
                m_paintDirty = true;
                m_properties->ClearRows();
                if (!actor)
                {
                    m_properties->GetEditor().AddHeading(String(u"No selection"));
                    return;
                }

                m_drawers.SetAssetRegistry(m_assets);
                m_componentRevision = actor->GetComponentRevision();
                const bool isCamera = static_cast<bool>(actor->GetComponent<CameraComponent>());
                m_inspector.Build(m_properties->GetEditor(), m_drawers, actor, isCamera, m_sceneEdits);
                if (!actor->GetManagedType() && IsSceneActorType(*actor->GetType()))
                {
                    auto& editor = m_properties->GetEditor();
                    const auto firstRow = editor.GetRowCount();
                    DrawReflectedActorFields(editor, m_drawers, *actor);
                    m_sceneEdits.TrackObjectEdits(editor, firstRow, actor.AsRef());
                }
                m_componentInspector.Build(m_properties->GetEditor(), m_drawers, *actor, m_componentInspectorBridge,
                    m_sceneEdits);
                m_properties->GetEditor().AddButton(String(u"Add Component"));
            }

            bool ClickSceneView(int32_t x, int32_t y)
            {
                if (!IsSceneView() || !m_sceneView->ContainsPoint(static_cast<float>(x), static_cast<float>(y)))
                {
                    return false;
                }

                if (m_playScene)
                {
                    return true;
                }
                if (const auto scene = m_gameScene.Lock())
                {
                    if (m_sceneView->ClickAnimationPreview(static_cast<float>(x), static_cast<float>(y)))
                    {
                        m_paintDirty = true;
                        return true;
                    }
                    if (const auto picked = m_sceneView->Pick(*scene, m_selection.GetActor(), x, y))
                    {
                        if (*picked && !FindOutlinerItem(*picked))
                        {
                            RebuildOutliner(*scene);
                        }
                        SelectActor(*picked);
                    }
                }
                return true;
            }

            void PlaceTextCaret(const PropertiesWindow& region, PropertiesEditor::FieldIndex index, float x, bool alreadyFocused)
            {
                const auto row = m_properties->GetEditor().GetRowLayout(region.GetBounds(), index.Row);
                const auto layout = m_properties->GetEditor().GetFieldLayout(row, index);
                const auto offset = region.FindTextCaret(m_properties->GetEditor().GetTextEditBuffer(), layout.Value.X,
                    region.RootToLayout(SlatePoint
                    {
                        x, 0,
                    }).X, alreadyFocused);
                m_properties->GetEditor().PlaceTextCaret(offset);
            }

            bool ClickRegion(int32_t mouseX, int32_t mouseY)
            {
                const auto x = static_cast<float>(mouseX);
                const auto y = static_cast<float>(mouseY);
                if (const auto outliner = m_outlinerRegion; IsInLayout(*outliner, **m_inputLayout) && IsActiveTab(*outliner) && outliner->ContainsPoint(x, y))
                {
                    m_outlinerFocused = true;
                    if (outliner->GetTree()->ToggleDisclosureAt(x, y))
                    {
                        return true;
                    }
                    SelectOutlinerRow(*outliner, x, y);
                    if (const auto child = m_selection.GetActor(); !m_playScene && child)
                    {
                        const auto point = outliner->RootToLayout(SlatePoint
                        {
                            x, y,
                        });
                        m_outlinerDrag.emplace(OutlinerDrag
                        {
                            .Child = child,
                            .Origin = Vector2f(point.X, point.Y),
                            .Source = m_inputApplication,
                        });
                    }
                    return true;
                }

                if (const auto properties = m_properties; IsInLayout(*properties, **m_inputLayout) && IsActiveTab(*properties) && properties->ContainsPoint(x, y))
                {
                    if (m_playScene)
                    {
                        return true;
                    }
                    const auto& bounds = properties->GetBounds();
                    if (const auto action = m_properties->GetEditor().GetActionAt(*properties, x, y))
                    {
                        m_properties->GetEditor().FinishEdit(false);
                        auto choices = m_properties->GetEditor().GetChoices(*action);
                        if (!choices.empty())
                        {
                            m_propertyChoices = std::move(choices);
                            m_propertyChoiceLabels.clear();
                            for (const auto& choice : m_propertyChoices)
                            {
                                m_propertyChoiceLabels.push_back(MakeShared<TextBlock>(choice.Label,
                                    GetEditorFont(), 16.0f, kTextColor));
                            }
                            OpenMenu(mouseX, mouseY, MenuKind::Property, m_propertyChoices.size());
                            return true;
                        }
                        if (m_properties->GetEditor().InvokeAction(*action))
                        {
                            RefreshAssetPropertiesSchema();
                            return true;
                        }
                        const auto layout = m_properties->GetEditor().GetRowLayout(bounds, *action);
                        if (layout.Kind == PropertiesEditor::RowKind::Button && m_selection.GetActor())
                        {
                            OpenMenu(mouseX, mouseY, MenuKind::AddComponent, m_addComponentTypes.size());
                        }
                        else if (const auto component = m_componentInspector.GetComponentAt(*action))
                        {
                            OpenMenu(mouseX, mouseY, MenuKind::RemoveComponent, 1, component);
                        }
                    }
                    else if (const auto field = m_properties->GetEditor().GetFieldAt(*properties, x, y))
                    {
                        if (!field->IsLabel && m_selection.GetActor())
                        {
                            if (const auto component = m_componentInspector.GetMaterialTargetAt(field->Index.Row))
                            {
                                RevealProjectMaterial(*component);
                                return true;
                            }
                        }
                        m_properties->GetEditor().BeginEdit(field->Index, field->IsLabel ? std::optional(mouseX) : std::nullopt);
                        if (m_properties->GetEditor().GetTextField())
                        {
                            PlaceTextCaret(*properties, field->Index, x, false);
                        }
                    }
                    return true;
                }

                return false;
            }

            void RefreshAssetPropertiesSchema()
            {
                if (const auto editor = GetSelectedAssetEditor(); editor && editor->ConsumeSchemaChange())
                {
                    auto& view = m_properties->GetEditor();
                    view.FinishEdit(false);
                    view.Clear();
                    m_properties->ClearRows();
                    editor->Build(view, m_drawers);
                }
            }

            void RefreshProperties()
            {
                if (m_project->GetBrowser().ConsumePaintChange())
                {
                    m_project->InvalidatePaint();
                    m_paintDirty = true;
                }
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
                        if (const auto item = FindOutlinerItem(actor))
                        {
                            m_outlinerRegion->GetTree()->SetItemText(*item, GetOutlinerName(*actor, *item - 1));
                            m_paintDirty = true;
                        }
                        m_selectedName = name;
                    }
                }
                else if (m_selectedName)
                {
                    SelectActor(nullptr);
                }

                if (auto properties = m_properties)
                {
                    if (m_properties->GetEditor().Refresh(*properties))
                    {
                        properties->InvalidatePaint();
                        m_paintDirty = true;
                    }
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

            static bool ConsumeLayoutPaintChange(Widget& widget) noexcept
            {
                if (auto* group = dynamic_cast<EditorTabGroup*>(&widget))
                {
                    return group->ConsumePaintChange();
                }
                bool changed = false;
                if (auto* panel = dynamic_cast<Panel*>(&widget))
                {
                    for (std::size_t index = 0; index < panel->GetChildCount(); ++index)
                    {
                        changed |= ConsumeLayoutPaintChange(*panel->GetChild(index));
                    }
                }
                return changed;
            }

            struct TabDrag
            {
                WeakPtr<EditorWindow> Window;
                Vector2f Origin;
                const PlatformApplication* SourceApplication;
                SlateRect Marker = {};
                bool IsDragging = false;
                bool ShowsSplit = false;
                bool ShowsPreview = false;
                const PlatformApplication* MarkerApplication = nullptr;
            };

            struct ProjectAssetDrag
            {
                AssetMetadata Metadata;
                std::filesystem::path Path;
                Vector2f Start;
                std::chrono::steady_clock::time_point PressedAt;
                bool IsDoubleClick;
                const PlatformApplication* Source;
                const PlatformApplication* Target = nullptr;
                std::optional<PropertiesEditor::FieldIndex> MaterialField;
                bool IsActive = false;

                bool CanDrop() const noexcept
                {
                    return Metadata.Type == kStaticMeshAssetType || Metadata.Type == kSkeletalMeshAssetType ||
                        Metadata.Type == kMaterialAssetType || Metadata.Type == kAnimationClipAssetType;
                }
            };

            struct OutlinerDrag
            {
                WeakPtr<Actor> Child;
                Vector2f Origin;
                const PlatformApplication* Source;
                bool IsActive = false;
            };

            std::optional<TabDrag> m_tabDrag;
            std::vector<OverlayView> m_views;
            struct FloatingWindow
            {
                Engine* Owner = nullptr;
                PlatformApplication Application;
                WindowRenderer Renderer;
                SharedPtr<Widget> Root;
                WeakPtr<EditorTabGroup> Home;
                InputState Input;
                std::vector<SlateColorRect> Draws;
                bool RedrawRequested = true;
                bool IsClosing = false;
                bool IsUtility = false;

                ~FloatingWindow()
                {
                    if (Owner)
                    {
                        Owner->DetachWindowRenderer(Renderer);
                    }
                    Renderer.Shutdown();
                    Root.Destroy();
                }
            };

            std::vector<std::unique_ptr<FloatingWindow>> m_floatingWindows;
            std::vector<SharedPtr<EditorTabGroup>> m_detachedGroups;
            SharedPtr<Widget> m_root;
            SlateRect m_toolbarBounds;
            SharedPtr<Widget>* m_inputLayout = nullptr;
            Engine* m_engine = nullptr;
            const PlatformApplication* m_mainApplication = nullptr;
            const PlatformApplication* m_inputApplication = nullptr;
            const PlatformApplication* m_pointerApplication = nullptr;
            const PlatformApplication* m_gameViewApplication = nullptr;
            bool m_gameViewKeyboardFocused = false;
            WeakPtr<Scene> m_scene;
            SharedRef<OutlinerWindow> m_outlinerRegion;
            SharedRef<PropertiesWindow> m_properties;
            SharedRef<SceneViewWindow> m_sceneView;
            SharedRef<GameViewWindow> m_gameView;
            SharedRef<ProjectBrowserWindow> m_project;
            SharedPtr<EditorBuildService> m_buildService;
            SharedPtr<BuildSettingsWindow> m_buildSettings;
            bool m_buildSettingsHasWindow = false;
            SharedPtr<GpuProfilerWindow> m_gpuProfilerWindow;
            SharedPtr<ConsoleWindow> m_console;
            SharedPtr<RenderSettingsWindow> m_renderSettingsWindow;
            std::shared_ptr<AssetRegistry> m_assets;
            bool m_refreshing = false;
            AssetRevision m_assetRevision;
            std::string m_sceneGuid;
            SharedPtr<ScriptActorFactory> m_scriptActorFactory;
            std::optional<ProjectAssetDrag> m_projectAssetDrag;
            std::optional<ProjectAssetClick> m_lastAssetClick;
            std::optional<OutlinerDrag> m_outlinerDrag;
            std::array<SharedPtr<StaticMesh>, kDeleteMenuRow> m_primitiveMeshes;
            WeakPtr<Splitter> m_captured;
            std::vector<WeakPtr<Actor>> m_actors;
            EditorSelection m_selection;
            AssetEditorRegistry m_assetEditorRegistry;
            std::map<std::string, std::unique_ptr<AssetEditor>, std::less<>> m_assetEditors;
            std::vector<PropertiesEditor::Choice> m_propertyChoices;
            std::vector<SharedPtr<TextBlock>> m_propertyChoiceLabels;
            std::optional<String> m_selectedName;
            ActorInspector m_inspector;
            EditHistory m_editHistory;
            SceneEdits m_sceneEdits;
            SharedPtr<ScriptComponentInspectorBridge> m_componentInspectorBridge;
            ComponentInspector m_componentInspector;
            uint64_t m_componentRevision = 0;
            std::filesystem::path m_layoutPath;
            std::optional<DockLayout> m_startupLayout;
            bool m_openNewScene;
            WeakPtr<Scene> m_gameScene;
            std::filesystem::path m_scenePath;
            std::string m_savedScene;
            std::optional<std::filesystem::path> m_pendingSceneChange;
            bool m_sceneStatusIsError = false;
            NativeGamePlay m_nativeGamePlay;
            SharedPtr<Scene> m_playScene;
            std::unique_ptr<PlaySession> m_playSession;
            SharedPtr<TextBlock> m_playErrorLabel;
            std::array<SharedPtr<TextBlock>, 3> m_tabMenuLabels;
            std::array<SharedPtr<TextBlock>, kParentMenuRow + 1> m_menuLabels;
            std::size_t m_builtInActorMenuRows = 0;
            std::vector<const Type*> m_addActorTypes;
            std::vector<SharedPtr<TextBlock>> m_addActorLabels;
            WeakPtr<Actor> m_parentTarget;
            std::vector<WeakPtr<Actor>> m_parentChoices;
            std::vector<SceneChoice> m_sceneChoices;
            std::vector<SharedRef<TextBlock>> m_parentLabels;
            std::vector<const Type*> m_addComponentTypes;
            std::vector<SharedPtr<TextBlock>> m_addComponentLabels;
            SharedPtr<TextBlock> m_removeComponentLabel;
            std::optional<WorkspaceMenu> m_menu;
            std::array<bool, std::size(kMainMenus) * kMenuCommandStride> m_nativeMenuEnabled{};
            PropertyDrawerRegistry m_drawers;
            std::vector<SlateColorRect> m_draws;
            std::optional<MouseMoveEvent> m_pointer;
            MouseCursor m_cursor = MouseCursor::Arrow;
            bool m_cursorDirty = true;
            KeyboardState m_editKeys;
            bool m_outlinerFocused = false;
            bool m_editorClick = false;
            uint32_t m_outputWidth = 0;
            uint32_t m_outputHeight = 0;
            float m_dpiScale = 1;
            OverlayFrameMode m_frameMode = OverlayFrameMode::Redraw;
            bool m_redrawRequested = true;
            bool m_paintDirty = true;
        };

        // The owner-thread Script entry completes before Launch initializes Engine.
        std::unique_ptr<WorkspaceOverlay> s_pendingWorkspace;
    }

    void RegisterPlaySession(PlaySessionFactory factory) noexcept
    {
        check(factory != nullptr);
        if (s_playSessionFactory != nullptr)
        {
            s_hasConflictingPlaySessions = true;
        }
        s_playSessionFactory = factory;
    }

    void PlaySession::OnGameViewPointer(const PlatformEvent&, const GameViewPointerContext&)
    {
    }

    void GameViewWindow::Prepare(const std::shared_ptr<FontFace>& font)
    {
        m_noCameraLabel = MakeShared<TextBlock>(String(u"No camera"), font, 16.0f, kTextColor);
    }

    void GameViewWindow::SetCamera(const SharedRef<CameraComponent>& camera) noexcept
    {
        ClearInputView();
        m_camera = camera;
    }

    void GameViewWindow::ClearInputView() noexcept
    {
        m_inputView.reset();
    }

    void GameViewWindow::OnDeactivate()
    {
        CancelUiInput();
        ClearInputView();
    }

    void GameViewWindow::CancelUiInput(bool clearKeyboard) noexcept
    {
        if (auto ui = m_gameUi.Lock(); ui && !m_uiInputFailure)
        {
            try
            {
                if (clearKeyboard)
                {
                    ui->ClearGameplayKeyboard();
                }
                ui->CancelInput();
            }
            catch (...)
            {
                m_uiInputFailure = std::current_exception();
            }
        }
    }

    std::exception_ptr GameViewWindow::TakeUiInputFailure() noexcept
    {
        return std::exchange(m_uiInputFailure, nullptr);
    }

    bool GameViewWindow::TryArrangeUi(GameViewport& ui) const noexcept
    {
        if (m_uiInputFailure)
        {
            return false;
        }

        try
        {
            ui.ArrangeViewport(GetGeometry(), SlatePoint
            {
                GetBounds().X, GetBounds().Y,
            });
            return true;
        }
        catch (...)
        {
            // Finish the layout or paint pass before tearing down the session.
            m_uiInputFailure = std::current_exception();
            return false;
        }
    }

    bool GameViewWindow::RouteUiInput(Scene& scene, const PlatformEvent& event)
    {
        if (auto ui = scene.GetGameViewport())
        {
            ui->ArrangeViewport(GetGeometry(), SlatePoint
            {
                GetBounds().X, GetBounds().Y,
            });
            return ui->RouteInput(event);
        }
        return false;
    }

    bool GameViewWindow::RoutePointer(Scene& scene, PlaySession* session, const PlatformEvent& event, const MouseMoveEvent& pointer)
    {
        if (!m_inputView || pointer.X < 0 || pointer.Y < 0)
        {
            return false;
        }
        const auto current = ToPixels(GetGeometry().GetVisibleBounds());
        const auto& viewport = m_inputView->GetViewport();
        const auto x = static_cast<uint32_t>(pointer.X);
        const auto y = static_cast<uint32_t>(pointer.Y);
        if (current.X != viewport.X || current.Y != viewport.Y ||
            current.Width != viewport.Width || current.Height != viewport.Height ||
            x < viewport.X || y < viewport.Y || x - viewport.X >= viewport.Width || y - viewport.Y >= viewport.Height)
        {
            return false;
        }

        const auto camera = m_camera.Lock();
        if (!camera)
        {
            return false;
        }
        const auto localX = x - viewport.X;
        const auto localY = y - viewport.Y;
        if (session)
        {
            session->OnGameViewPointer(event, GameViewPointerContext
            {
                .X = localX,
                .Y = localY,
                .Camera = camera,
                .View = *m_inputView,
            });
        }

        const auto* button = std::get_if<MouseButtonEvent>(&event);
        if (button && button->IsDown && button->Button == MouseButton::Left)
        {
            const auto ray = m_inputView->UnprojectPixel(static_cast<float>(localX), static_cast<float>(localY));
            scene.DispatchPointerPressed(ray.NearPoint, ray.FarPoint);
        }
        return true;
    }

    std::optional<OverlayView> GameViewWindow::UpdateView(const SharedPtr<Scene>& scene, bool& paintDirty)
    {
        ClearInputView();
        const auto ui = scene ? scene->GetGameViewport() : nullptr;
        paintDirty |= m_gameUi.Lock() != ui;
        m_gameUi = ui;
        if (ui && TryArrangeUi(*ui))
        {
            paintDirty |= ui->HasPendingViewportPaint();
        }
        const auto viewport = ToPixels(GetGeometry().GetVisibleBounds());

        if (viewport.IsEmpty())
        {
            return std::nullopt;
        }

        const auto camera = FindCamera(scene);
        const bool hasCamera = static_cast<bool>(camera);
        paintDirty |= m_hasCamera != hasCamera;
        m_hasCamera = hasCamera;
        if (!hasCamera)
        {
            return std::nullopt;
        }
        auto view = camera->CreateRenderView(viewport);
        m_inputView = view;
        return OverlayView
        {
            .View = std::move(view),
            .ExposureSlot = uint8_t(0),
        };
    }

    void GameViewWindow::PaintContent(SlatePaintContext& draws) const
    {
        if (auto ui = m_gameUi.Lock(); ui && TryArrangeUi(*ui))
        {
            ui->AppendViewportDraws(draws);
        }
        if (!m_hasCamera && m_noCameraLabel && m_gameUi.IsExpired())
        {
            const auto bounds = ToPixels(GetBounds());
            PaintLabel(draws, *m_noCameraLabel, bounds, bounds.Y + kInset);
        }
    }

    void SceneViewWindow::Prepare(const std::shared_ptr<FontFace>& font)
    {
        m_animationPreviewLabel = MakeShared<TextBlock>(String(u"Animation Preview"), font, 14.0f, kTextColor);
    }

    SlateRect SceneViewWindow::GetAnimationPreviewBounds() const noexcept
    {
        constexpr float kMargin = 8.0f;
        constexpr float kWidth = 153.0f;
        constexpr float kHeight = 26.0f;
        const auto bounds = GetBounds();
        if (bounds.Width < kWidth + 2 * kMargin || bounds.Height < kHeight + 2 * kMargin)
        {
            return {};
        }
        return SlateRect
        {
            bounds.X + bounds.Width - kWidth - kMargin, bounds.Y + kMargin, kWidth, kHeight,
        };
    }

    bool SceneViewWindow::IsAnimationPreviewPlaying() const noexcept
    {
        return m_isAnimationPreviewPlaying;
    }

    bool SceneViewWindow::ClickAnimationPreview(float x, float y)
    {
        if (!HitsWindowControl(*this, GetAnimationPreviewBounds(), x, y))
        {
            return false;
        }
        m_isAnimationPreviewPlaying = !m_isAnimationPreviewPlaying;
        InvalidatePaint();
        return true;
    }

    bool SceneViewWindow::BeginLook(const MouseButtonEvent& button) noexcept
    {
        if (!ContainsPoint(static_cast<float>(button.X), static_cast<float>(button.Y)))
        {
            return false;
        }

        m_lookPoint = MouseMoveEvent{button.X, button.Y};
        m_isLooking = true;
        return true;
    }

    bool SceneViewWindow::IsLooking() const noexcept
    {
        return m_isLooking;
    }

    void SceneViewWindow::EndLook() noexcept
    {
        m_isLooking = false;
    }

    const Transformf& SceneViewWindow::GetCameraPose() const noexcept
    {
        return m_pose;
    }

    void SceneViewWindow::ResetGizmo() noexcept
    {
        m_gizmo.FinishDrag(true);
        if (m_gizmo.Hide())
        {
            InvalidatePaint();
        }
    }

    void SceneViewWindow::OnDeactivate()
    {
        EndLook();
        ResetGizmo();
    }

    std::optional<OverlayView> SceneViewWindow::UpdateView(const InputState& input, float deltaTime,
        const SharedPtr<Actor>& selected, std::optional<Vector2f> pointer, bool isEditing, bool& paintDirty)
    {
        const auto viewport = ToPixels(GetGeometry().GetVisibleBounds());
        if (viewport.IsEmpty())
        {
            paintDirty |= m_gizmo.Hide();
            return std::nullopt;
        }

        if (!input.IsMouseDown(MouseButton::Right))
        {
            EndLook();
        }
        if (m_isLooking)
        {
            MoveCamera(input.GetKeyboard(), deltaTime);
            pointer.reset();
        }

        paintDirty |= m_showsAnimationPreview != isEditing;
        m_showsAnimationPreview = isEditing;
        if (isEditing && m_isAnimationPreviewPlaying && std::isfinite(deltaTime) && deltaTime > 0.0f)
        {
            m_animationPreviewSeconds += deltaTime;
        }

        const auto view = m_camera.CreateRenderView(m_pose, viewport);
        paintDirty |= selected ? m_gizmo.Update(view, Transformf
        {
            .Position = selected->GetWorldPosition(),
            .Rotation = selected->GetWorldRotation(),
            .Scale = selected->GetTransform().Scale,
        }, GetGeometry().Scale, pointer) : m_gizmo.Hide();
        return OverlayView
        {
            .View = view,
            .ShowsGroundGrid = true,
            .ShowsSelectionOutline = true,
            .ExposureSlot = uint8_t(1),
            .AnimationPreviewSeconds = isEditing ? std::optional(static_cast<float>(m_animationPreviewSeconds)) : std::nullopt,
        };
    }

    std::optional<SharedPtr<Actor>> SceneViewWindow::Pick(Scene& scene, const SharedPtr<Actor>& selected,
        int32_t x, int32_t y)
    {
        const auto viewport = ToPixels(GetGeometry().GetVisibleBounds());
        if (viewport.IsEmpty() || x < 0 || y < 0 ||
            static_cast<uint32_t>(x) < viewport.X || static_cast<uint32_t>(x) >= viewport.X + viewport.Width ||
            static_cast<uint32_t>(y) < viewport.Y || static_cast<uint32_t>(y) >= viewport.Y + viewport.Height)
        {
            return std::nullopt;
        }

        const auto view = m_camera.CreateRenderView(m_pose, viewport);
        if (selected)
        {
            const Vector2f pointer(x, y);
            if (m_gizmo.Update(view, Transformf
            {
                .Position = selected->GetWorldPosition(),
                .Rotation = selected->GetWorldRotation(),
                .Scale = selected->GetTransform().Scale,
            }, GetGeometry().Scale, pointer))
            {
                InvalidatePaint();
            }
            if (m_gizmo.BeginDrag(selected, pointer))
            {
                InvalidatePaint();
                return std::nullopt;
            }
        }

        return PickSceneActor(scene, view, x, y);
    }

    void SceneViewWindow::PaintContent(SlatePaintContext& draws) const
    {
        m_gizmo.Paint(draws);
        const auto preview = GetAnimationPreviewBounds();
        const auto bounds = ToPixels(preview);
        if (m_showsAnimationPreview && m_animationPreviewLabel && !bounds.IsEmpty())
        {
            Fill(draws, bounds, kMenuBackground);
            PaintCheckbox(draws, SlateRect{preview.X + 6, preview.Y + 5, 16, 16}, bounds.Y + bounds.Height,
                m_isAnimationPreviewPlaying);
            PaintLabel(draws, *m_animationPreviewLabel, bounds, bounds.Y + 4, 27);
        }
    }

    std::optional<Vector3f> SceneViewWindow::FindPlacement(Scene& scene, int32_t x, int32_t y) const
    {
        const auto viewport = ToPixels(GetGeometry().GetVisibleBounds());
        if (viewport.IsEmpty() || x < 0 || y < 0 ||
            static_cast<uint32_t>(x) < viewport.X || static_cast<uint32_t>(x) >= viewport.X + viewport.Width ||
            static_cast<uint32_t>(y) < viewport.Y || static_cast<uint32_t>(y) >= viewport.Y + viewport.Height)
        {
            return std::nullopt;
        }
        return FindScenePlacement(scene, m_camera.CreateRenderView(m_pose, viewport), x, y);
    }

    SharedPtr<const CameraComponent> GameViewWindow::FindCamera(const SharedPtr<Scene>& scene)
    {
        if (scene)
        {
            SharedPtr<const CameraComponent> camera = m_camera.Lock();
            const auto* owner = camera && camera->IsAttached() ? camera->GetOwner() : nullptr;
            if (owner && owner->IsActiveInHierarchy() && owner->GetScene() == scene.Get())
            {
                return camera;
            }

            camera.Reset();
            std::as_const(*scene).ForEachActor([&](const Actor& actor)
            {
                if (!camera && actor.IsActiveInHierarchy())
                {
                    camera = actor.GetComponent<CameraComponent>();
                }
            });
            m_camera = camera;
            return camera;
        }
        return nullptr;
    }

    void SceneViewWindow::RotateCamera(const MouseMoveEvent& pointer)
    {
        RotateCamera(static_cast<float>(pointer.X - m_lookPoint.X), static_cast<float>(pointer.Y - m_lookPoint.Y));
        m_lookPoint = pointer;
    }

    void SceneViewWindow::RotateCamera(float dx, float dy)
    {
        constexpr float kRadiansPerPixel = 0.003f;
        constexpr float kPitchLimit = std::numbers::pi_v<float> / 2.0f - 0.01f;
        m_yaw = std::remainder(m_yaw - kRadiansPerPixel * dx,
            2.0f * std::numbers::pi_v<float>);
        m_pitch = std::clamp(m_pitch - kRadiansPerPixel * dy,
            -kPitchLimit, kPitchLimit);
        m_pose.Rotation = Quaternionf::FromAxisAngle(Vector3f(0.0f, 1.0f, 0.0f), m_yaw) *
            Quaternionf::FromAxisAngle(Vector3f(1.0f, 0.0f, 0.0f), m_pitch);
    }

    void SceneViewWindow::MoveCamera(const KeyboardState& keyboard, float deltaTime)
    {
        const auto axis = [&](Key positive, Key negative)
        {
            return static_cast<float>(keyboard.IsDown(positive)) - static_cast<float>(keyboard.IsDown(negative));
        };
        const auto horizontal = m_pose.Rotation.RotateVector(Vector3f(axis(Key::D, Key::A),
            0.0f, axis(Key::S, Key::W)));
        const auto motion = horizontal + Vector3f(0.0f, axis(Key::Space, Key::Q), 0.0f);
        const auto distance = motion.Length();
        if (distance > 0.0f)
        {
            constexpr float kUnitsPerSecond = 5.0f;
            const bool usePrecisionSpeed = keyboard.IsDown(Key::LeftControl) || keyboard.IsDown(Key::RightControl);
            const float speed = usePrecisionSpeed ? kUnitsPerSecond / 3.0f : kUnitsPerSecond;
            m_pose.Position += motion * (std::min(deltaTime, 0.1f) * speed / std::max(distance, 1.0f));
        }
    }

    bool SceneViewWindow::HandleGizmoShortcut(Key key) noexcept
    {
        TransformGizmo::Mode mode;
        switch (key)
        {
        case Key::W:
            mode = TransformGizmo::Mode::Move;
            break;
        case Key::E:
            mode = TransformGizmo::Mode::Rotate;
            break;
        case Key::R:
            mode = TransformGizmo::Mode::Scale;
            break;
        default:
            return false;
        }
        if (m_gizmo.SetMode(mode))
        {
            InvalidatePaint();
        }
        return true;
    }

    bool SceneViewWindow::HandleGizmoInput(const PlatformEvent& event, InputCapture& capture, SceneEdits& history)
    {
        if (!m_gizmo.IsDragging())
        {
            return false;
        }

        capture.Mouse = true;
        capture.Keyboard = true;
        if (const auto* move = std::get_if<MouseMoveEvent>(&event))
        {
            m_gizmo.DragTo(Vector2f(move->X, move->Y));
            return true;
        }
        if (const auto* button = std::get_if<MouseButtonEvent>(&event))
        {
            if (button->Button == MouseButton::Left && !button->IsDown)
            {
                if (!button->IsCanceled)
                {
                    m_gizmo.DragTo(Vector2f(button->X, button->Y));
                    m_gizmo.CommitDrag(history);
                }
                else
                {
                    m_gizmo.FinishDrag(true);
                }
                InvalidatePaint();
            }
            return true;
        }
        if (const auto* key = std::get_if<KeyEvent>(&event))
        {
            if (key->IsDown && key->KeyCode == Key::Escape)
            {
                m_gizmo.FinishDrag(true);
                InvalidatePaint();
            }
            return true;
        }
        return std::holds_alternative<TextInputEvent>(event) || std::holds_alternative<MouseWheelEvent>(event);
    }

    ProjectBrowserWindow::ProjectBrowserWindow(const std::filesystem::path& projectRoot)
        : m_browser(projectRoot, PlatformProcess::GetExecutablePath().parent_path() / "Assets" / "BuiltIn")
    {
        m_browser.Prepare(GetEditorFont(), GetEditorFallbackFonts());
    }

    ProjectBrowser& ProjectBrowserWindow::GetBrowser() noexcept
    {
        return m_browser;
    }

    const ProjectBrowser& ProjectBrowserWindow::GetBrowser() const noexcept
    {
        return m_browser;
    }

    void ProjectBrowserWindow::OnDeactivate()
    {
        m_browser.Blur();
    }

    void ProjectBrowserWindow::ArrangeChildren(const SlateRect& bounds) noexcept
    {
        m_browser.Arrange(bounds, GetGeometry());
    }

    BuildSettingsWindow::BuildSettingsWindow(const std::filesystem::path& projectRoot,
        const SharedPtr<EditorBuildService>& buildService)
        : m_projectRoot(projectRoot)
        , m_assetRoot(projectRoot / "Assets")
        , m_settingsPath(projectRoot / "ProjectSettings" / "BuildSettings.yaml")
        , m_legacySettingsPath(projectRoot / "Build" / "Scenes.yaml")
        , m_assets(std::vector
        {
            m_assetRoot,
        })
        , m_packageTarget(buildService
            ? std::filesystem::path(std::u16string_view(buildService->GetPackageTarget())).string() : std::string())
        , m_list(MakeShared<ListView>(GetEditorFont(), GetEditorFallbackFonts()))
        , m_status(CreateLabel(EditorText()))
        , m_buildTitle(CreateLabel(EditorText()))
        , m_buildStageLabel(CreateLabel(EditorText()))
        , m_cancelLabel(CreateLabel(EditorText
        {
            .Value = String(u"Cancel"),
        }))
        , m_buildService(buildService)
    {
        constexpr std::array names
        {
            u"Add Open Scene", u"Add Selected Scene", u"Up", u"Down", u"Remove", u"Build", u"Build and Run",
            u"Additional Assets",
        };
        static_assert(names.size() == kActionCount);
        for (std::size_t index = 0; index < names.size(); ++index)
        {
            m_labels[index] = CreateLabel(EditorText
            {
                .Value = String(names[index]),
            });
        }

        if (m_buildService)
        {
            const auto addPlatform = [&](PackagePlatform platform, const char16_t* name, const char16_t* details,
                bool canBuild = true)
            {
                m_platforms.push_back(PlatformChoice
                {
                    .Platform = platform,
                    .Label = CreateLabel(EditorText
                    {
                        .Value = String(name),
                    }),
                    .Details = CreateLabel(EditorText
                    {
                        .Value = String(details),
                    }),
                    .CanBuild = canBuild,
                    .Bounds = {},
                });
            };
            addPlatform(PackagePlatform::Desktop, PLATFORM_WINDOWS ? u"Windows" : PLATFORM_MACOS ? u"macOS" : u"Linux",
                u"Release player for this computer");
            addPlatform(PackagePlatform::Android, u"Android", u"Development APK (arm64), signed with a test key");
            constexpr auto kRequiresMac = u"Build on an Apple silicon Mac with Xcode.";
            addPlatform(PackagePlatform::Ios, u"iOS",
                PLATFORM_MACOS ? u"Development .app for devices (unsigned)" : kRequiresMac, PLATFORM_MACOS);
            addPlatform(PackagePlatform::IosSimulator, u"iOS Simulator",
                PLATFORM_MACOS ? u"Development .app for the arm64 simulator" : kRequiresMac, PLATFORM_MACOS);
        }
    }

    void BuildSettingsWindow::RebuildRows()
    {
        std::vector<ListView::Row> rows;
        const auto& entries = GetEntries();
        rows.reserve(entries.size());
        for (std::size_t index = 0; index < entries.size(); ++index)
        {
            const auto& guid = entries[index].Guid;
            const auto path = m_assets.FindPath(guid);
            std::error_code error;
            const auto relative = path ? std::filesystem::relative(*path, m_assetRoot, error) : std::filesystem::path();
            const auto label = relative.empty() ? u"[Missing] " + std::filesystem::path(guid).u16string() :
                relative.generic_u16string();
            rows.push_back(ListView::Row
            {
                .Text = TextBlock::ReplaceUnsupportedGlyphs(String::Format(u"{}. {}", index + 1, label), *GetEditorFont(),
                    GetEditorFallbackFonts()),
            });
        }
        m_list->SetRows(std::move(rows));
    }

    void BuildSettingsWindow::ArrangeChildren(const SlateRect& bounds) noexcept
    {
        constexpr float kPadding = 8.0f;
        constexpr float kLineHeight = 24.0f;
        constexpr float kGap = 4.0f;
        const auto x = bounds.X + kPadding;
        const auto top = bounds.Y + kPadding;
        const auto bottom = std::max(top, bounds.Y + bounds.Height - kPadding);
        const auto width = std::max(0.0f, bounds.Width - 2 * kPadding);
        const auto switchWidth = m_packageTarget.empty() ? 0.0f : std::min(148.0f, width * 0.5f);
        const auto statusHeight = std::min(kLineHeight, bottom - top);
        m_statusBounds = SlateRect
        {
            x, top, std::max(0.0f, width - switchWidth - kGap), statusHeight,
        };
        m_buttons[static_cast<std::size_t>(Action::ToggleAdditionalAssets)] = SlateRect
        {
            x + width - switchWidth, top, switchWidth, statusHeight,
        };

        const auto buttonBounds = [&](std::size_t offset, std::size_t count, float y, float maxWidth)
        {
            const auto height = std::clamp(bottom - y, 0.0f, kLineHeight);
            const auto lineCount = static_cast<float>(count);
            const auto buttonWidth = std::clamp((width - (lineCount - 1) * kGap) / lineCount, 0.0f, maxWidth);
            return SlateRect
            {
                x + (buttonWidth + kGap) * static_cast<float>(offset), y, buttonWidth, height,
            };
        };
        const auto arrangeButtons = [&](Action first, std::size_t count, float y, float maxWidth)
        {
            for (std::size_t offset = 0; offset < count; ++offset)
            {
                m_buttons[static_cast<std::size_t>(first) + offset] = buttonBounds(offset, count, y, maxWidth);
            }
        };
        constexpr auto kRowStep = kLineHeight + kGap;
        const auto addY = top + kRowStep;
        arrangeButtons(Action::AddOpenScene, 2, addY, 156.0f);
        const auto listY = addY + kRowStep;
        const auto editY = std::max(listY, bottom - kLineHeight - (m_buildService ? 3 * kRowStep : 0.0f));
        arrangeButtons(Action::MoveUp, 3, editY, 80.0f);
        if (m_buildService)
        {
            for (std::size_t index = 0; index < m_platforms.size(); ++index)
            {
                m_platforms[index].Bounds = buttonBounds(index, m_platforms.size(), editY + kRowStep, 148.0f);
            }
            m_detailsBounds = buttonBounds(0, 1, editY + 2 * kRowStep, width);
            arrangeButtons(Action::Build, 2, editY + 3 * kRowStep, 120.0f);
        }
        const SlateRect listBounds
        {
            x, listY, width, std::max(0.0f, editY - listY - kGap),
        };
        m_list->ArrangeGeometry(GetGeometry().MakeChild(SlateRect
        {
            listBounds.X - bounds.X, listBounds.Y - bounds.Y, listBounds.Width, listBounds.Height,
        }), SlatePoint
        {
            listBounds.X, listBounds.Y,
        });
    }

    void BuildSettingsWindow::PaintContent(SlatePaintContext& draws) const
    {
        Fill(draws, ToPixels(GetBounds()), kTabBarColor);
        const auto status = ToPixels(m_statusBounds);
        PaintLabel(draws, *m_status, status, status.Y + 3, 0);
        if (m_buildService)
        {
            for (std::size_t index = 0; index < m_platforms.size(); ++index)
            {
                const auto& choice = m_platforms[index];
                const auto bounds = ToPixels(choice.Bounds);
                const bool selected = index == m_selectedPlatform;
                Fill(draws, bounds, selected ? kRowHighlight : kTabColor);
                if (selected && bounds.Height >= 2)
                {
                    Fill(draws, RhiViewport
                    {
                        bounds.X, bounds.Y + bounds.Height - 2, bounds.Width, 2,
                    }, kActiveHandleColor);
                }
                PaintLabel(draws, *choice.Label, bounds, bounds.Y + 3, 5);
            }
            const auto details = ToPixels(m_detailsBounds);
            PaintLabel(draws, *m_platforms[m_selectedPlatform].Details, details, details.Y + 3, 0);
        }
        for (std::size_t index = 0; index < m_buttons.size(); ++index)
        {
            const auto bounds = ToPixels(m_buttons[index]);
            if (bounds.Width <= 0 || bounds.Height <= 0)
            {
                continue;
            }
            const bool enabled = CanEdit(static_cast<Action>(index));
            Fill(draws, bounds, enabled ? kTabColor : kFieldColor);
            auto labelContext = draws.WithOpacity(enabled ? 1.0f : 0.45f);
            PaintLabel(labelContext, *m_labels[index], bounds, bounds.Y + 3, 5);
        }
        Fill(draws, ToPixels(m_list->GetBounds()), kFieldColor);
        m_list->PaintTree(draws);
    }

    namespace
    {
        SlateRect GetBuildModalBounds(const SlateRect& bounds) noexcept
        {
            const auto width = std::min(390.0f, bounds.Width);
            const auto height = std::min(118.0f, bounds.Height);
            return SlateRect
            {
                bounds.X + (bounds.Width - width) * 0.5f,
                bounds.Y + (bounds.Height - height) * 0.5f,
                width,
                height,
            };
        }
    }

    SlateRect BuildSettingsWindow::GetCancelBounds(const SlateRect& bounds) noexcept
    {
        const auto panel = GetBuildModalBounds(bounds);
        const auto width = std::min(84.0f, panel.Width);
        const auto inset = std::min(14.0f, panel.Width - width);
        const auto height = std::min(26.0f, panel.Height);
        return SlateRect
        {
            panel.X + panel.Width - width - inset,
            panel.Y + std::max(0.0f, panel.Height - height - 12.0f),
            width,
            height,
        };
    }

    void BuildSettingsWindow::PaintBuildModal(SlatePaintContext& draws, const SlateRect& bounds) const
    {
        const auto panel = ToPixels(GetBuildModalBounds(bounds));
        constexpr std::array<float, 4> kModalBackground
        {
            0.058f, 0.067f, 0.085f, 1.0f,
        };
        Fill(draws, panel, kModalBackground);
        PaintLabel(draws, *m_buildTitle, panel, panel.Y + 10, 14);
        PaintLabel(draws, *m_buildStageLabel, panel, panel.Y + 39, 14);
        const auto cancel = ToPixels(GetCancelBounds(bounds));
        const bool enabled = m_buildState == PackageBuildState::Running;
        Fill(draws, cancel, enabled ? kTabColor : kFieldColor);
        auto label = draws.WithOpacity(enabled ? 1.0f : 0.45f);
        PaintLabel(label, *m_cancelLabel, cancel, cancel.Y + 3, 10);
    }

    void ProjectBrowserWindow::PaintContent(SlatePaintContext& draws) const

    {
        const auto bounds = GetBounds();
        constexpr std::array<float, 4> kBrowserBackground
        {
            0.026f, 0.034f, 0.048f, 1.0f,
        };
        constexpr std::array<float, 4> kTreeBackground
        {
            0.028f, 0.034f, 0.046f, 1.0f,
        };
        Fill(draws, ToPixels(bounds), kBrowserBackground);
        if (bounds.Height < 58)
        {
            return;
        }
        const auto& layout = m_browser.GetLayout();
        if (m_browser.GetRoot().empty())
        {
            const auto clip = ToPixels(bounds);
            PaintLabel(draws, m_browser.GetStatusLabel(), clip, clip.Y + 8);
            return;
        }

        const auto paintField = [&](const SlateRect& rect, const TextBlock& label, const std::array<float, 4>& color)
        {
            const auto clip = ToPixels(rect);
            Fill(draws, clip, color);
            PaintLabel(draws, label, clip, clip.Y + 3, 5);
        };
        paintField(layout.Up, m_browser.GetUpLabel(),
            m_browser.CanGoUp() ? kTabColor : kTabBarColor);
        paintField(layout.Refresh, m_browser.GetRefreshLabel(), kTabColor);
        paintField(layout.Search, m_browser.GetInputLabel(),
            m_browser.HasTextFocus() ? kRowHighlight : kFieldColor);

        const auto path = ToPixels(layout.Path);
        PaintLabel(draws, m_browser.GetPathLabel(), path, path.Y + 1, 3);
        if (layout.SceneStatus.Y + layout.SceneStatus.Height <= bounds.Y + bounds.Height)
        {
            const auto status = ToPixels(layout.SceneStatus);
            PaintLabel(draws, m_browser.GetSceneStatusLabel(), status, status.Y + 1, 3);
        }
        Fill(draws, ToPixels(layout.Tree), kTreeBackground);
        Fill(draws, ToPixels(layout.Contents), kTabBarColor);
        m_browser.GetTree().PaintTree(draws);
        auto& contents = m_browser.GetContents();
        contents.PaintTree(draws);
        if (!contents.GetRowCount())
        {
            const auto clip = ToPixels(layout.Contents);
            PaintLabel(draws, m_browser.GetStatusLabel(), clip, clip.Y + 3, 6);
        }
    }

    SharedRef<TextBlock> EditorWindow::CreateLabel(const EditorText& text)
    {
        const auto& font = GetEditorFont();
        return MakeShared<TextBlock>(TextBlock::ReplaceUnsupportedGlyphs(text.Value, *font, GetEditorFallbackFonts()), font, 16.0f, kTextColor, GetEditorFallbackFonts());
    }

    void EditorWindow::OnOpen()
    {
    }

    void EditorWindow::OnClose()
    {
    }

    void EditorWindow::OnDeactivate()
    {
    }

    void EditorWindow::Paint(SlatePaintContext& context) const
    {
        PaintContent(context);
    }

    void EditorWindow::PaintContent(SlatePaintContext&) const
    {
    }

    void EditorTabGroup::RegisterWindow(const EditorText& id, const EditorText& title,
        const SharedRef<EditorWindow>& window)
    {
        Register(id.Value, title.Value, window);
    }

    void EditorTabGroup::RegisterWindowWithContent(const EditorText& id, const EditorText& title,
        const SharedRef<EditorWindow>& window, const SharedRef<Widget>& content)
    {
        Register(id.Value, title.Value, window, content);
    }

    bool EditorTabGroup::OpenWindow(const EditorText& id)
    {
        return Open(id.Value);
    }

    bool EditorTabGroup::CloseWindow(const EditorText& id)
    {
        return Close(id.Value);
    }

    void EditorTabGroup::Register(String id, String title, const SharedRef<EditorWindow>& window,
        const SharedPtr<Widget>& content)
    {
        const TabTransition transition(m_isChanging);
        if (id.IsEmpty() || title.IsEmpty() || FindTab(id) || window->GetParent())
        {
            throw std::invalid_argument("Expected a unique window ID, title and detached editor window.");
        }

        auto label = window->CreateLabel(EditorText
        {
            .Value = std::move(title),
        });
        m_tabs.reserve(m_tabs.size() + 1);
        m_tabs.push_back(Tab
        {
            .Id = std::move(id),
            .Host = MakeShared<EditorWindowHost>(window, content),
            .Label = std::move(label),
            .Button = SlateRect(),
        });
    }

    EditorWindow* EditorTabGroup::Tab::GetWindow() const noexcept
    {
        return Host ? Host->GetWindow() : nullptr;
    }

    EditorTabGroup::Tab* EditorTabGroup::FindTab(const String& id) noexcept
    {
        const auto tab = std::ranges::find(m_tabs, id, &Tab::Id);
        return tab == m_tabs.end() ? nullptr : &*tab;
    }

    bool EditorTabGroup::IsOpen(const Tab& tab) const noexcept
    {
        return tab.GetWindow() && tab.Host->GetParent() == this;
    }

    bool EditorTabGroup::Open(const String& id)
    {
        const TabTransition transition(m_isChanging);
        auto* tab = FindTab(id);
        if (!tab || !tab->GetWindow())
        {
            return false;
        }

        if (!IsOpen(*tab))
        {
            const auto host = tab->Host.AsRef();
            const auto window = tab->GetWindow()->AsRef();
            AddChild(host);
            try
            {
                window->OnOpen();
            }
            catch (...)
            {
                if (host)
                {
                    RemoveChild(*host);
                }
                throw;
            }
            if (!IsOpen(*tab))
            {
                return false;
            }
        }

        Activate(*tab);
        return true;
    }

    bool EditorTabGroup::Close(const String& id)
    {
        const TabTransition transition(m_isChanging);
        auto* tab = FindTab(id);
        if (!tab || !IsOpen(*tab))
        {
            return false;
        }

        const auto window = tab->GetWindow()->AsRef();
        if (m_active.Get() == window.Get())
        {
            window->OnDeactivate();
            m_active.Reset();
        }
        tab->Host->Arrange(SlateRect());
        RemoveChild(*tab->Host);
        if (!m_active)
        {
            SelectFirstOpen();
        }

        RefreshLayout();
        window->OnClose();
        return true;
    }

    void EditorTabGroup::Activate(Tab& tab)
    {
        if (m_active.Get() != tab.GetWindow())
        {
            if (m_active)
            {
                m_active->OnDeactivate();
            }
            m_active = tab.GetWindow()->AsRef();
            RefreshLayout();
        }
    }

    void EditorTabGroup::RefreshLayout() noexcept
    {
        InvalidateLayout();
        Measure();
        Arrange(GetBounds());
        m_paintChanged = true;
    }

    bool EditorTabGroup::ConsumePaintChange() noexcept
    {
        return std::exchange(m_paintChanged, false);
    }

    SlateSize EditorTabGroup::MeasureContent() noexcept
    {
        float titleWidth = 0.0f;
        for (const auto& tab : m_tabs)
        {
            if (IsOpen(tab))
            {
                titleWidth += tab.Label->Measure().Width + 2 * kInset;
            }
        }

        auto* activeHost = m_active ? m_active->GetParent() : nullptr;
        const auto content = activeHost ? activeHost->Measure() : SlateSize();
        return SlateSize
        {
            .Width = std::max(content.Width, titleWidth),
            .Height = content.Height + kTabBarHeight,
        };
    }

    bool EditorTabGroup::HasRegisteredWindows() const noexcept
    {
        return !m_tabs.empty();
    }

    std::vector<String> EditorTabGroup::GetOpenTabIds() const
    {
        std::vector<String> ids;
        ids.reserve(GetChildCount());
        for (const auto& tab : m_tabs)
        {
            if (IsOpen(tab))
            {
                ids.push_back(tab.Id);
            }
        }
        return ids;
    }

    const String* EditorTabGroup::GetActiveTabId() const noexcept
    {
        for (const auto& tab : m_tabs)
        {
            if (IsOpen(tab) && tab.GetWindow() == m_active.Get())
            {
                return &tab.Id;
            }
        }
        return nullptr;
    }

    EditorWindow* EditorTabGroup::FindOpenTab(const String& id) noexcept
    {
        const auto* tab = FindTab(id);
        return tab && IsOpen(*tab) ? tab->GetWindow() : nullptr;
    }

    EditorWindow* EditorTabGroup::FindRegisteredWindow(const String& id) noexcept
    {
        const auto* tab = FindTab(id);
        return tab ? tab->GetWindow() : nullptr;
    }


    const EditorWindow* EditorTabGroup::GetActiveWindow() const noexcept
    {
        return m_active.Get();
    }

    void EditorTabGroup::ArrangeChildren(const SlateRect& bounds) noexcept
    {
        const auto headerHeight = std::min(bounds.Height, static_cast<float>(kTabBarHeight));
        m_tabBar = SlateRect
        {
            bounds.X, bounds.Y, bounds.Width, headerHeight,
        };
        const SlateRect content
        {
            bounds.X, bounds.Y + headerHeight, bounds.Width, bounds.Height - headerHeight,
        };
        float titleWidth = 0.0f;
        for (const auto& tab : m_tabs)
        {
            if (IsOpen(tab))
            {
                titleWidth += tab.Label->GetDesiredSize().Width + 2 * kInset;
            }
        }
        const auto widthScale = titleWidth > bounds.Width ? bounds.Width / titleWidth : 1.0f;

        float x = bounds.X;
        for (auto& tab : m_tabs)
        {
            if (!IsOpen(tab))
            {
                tab.Button = SlateRect();
                continue;
            }

            const auto width = std::max(0.0f, std::min(bounds.X + bounds.Width - x,
                (tab.Label->GetDesiredSize().Width + 2 * kInset) * widthScale));
            tab.Button = SlateRect
            {
                x, bounds.Y, width, headerHeight,
            };
            x += width;
            tab.Host->Arrange(tab.GetWindow() == m_active.Get() ? content : SlateRect());
        }
    }

    void EditorTabGroup::OnChildrenChanged() noexcept
    {
        if (!m_isChanging && (!m_active || GetDockGroup(*m_active) != this))
        {
            SelectFirstOpen();
            m_paintChanged = true;
        }
    }

    bool EditorTabGroup::HitsTabBar(float x, float y) const noexcept
    {
        return ContainsRect(m_tabBar, x, y);
    }

    EditorWindow* EditorTabGroup::GetTabAt(float x, float y) const noexcept
    {
        for (const auto& tab : m_tabs)
        {
            if (ContainsRect(tab.Button, x, y) && IsOpen(tab))
            {
                return tab.GetWindow();
            }
        }
        return nullptr;
    }

    bool EditorTabGroup::CanMoveTab(const EditorWindow& window, const EditorTabGroup& destination) const noexcept
    {
        const auto tab = std::ranges::find_if(m_tabs, [&](const Tab& entry)
        {
            return entry.GetWindow() == &window;
        });
        return tab != m_tabs.end() && IsOpen(*tab) &&
            (&destination == this || std::ranges::find(destination.m_tabs, tab->Id, &Tab::Id) == destination.m_tabs.end());
    }

    std::size_t EditorTabGroup::GetInsertionIndex(float x, float y) const noexcept
    {
        if (HitsTabBar(x, y))
        {
            const auto point = RootToLayout(SlatePoint
            {
                x, y,
            });
            for (std::size_t index = 0; index < m_tabs.size(); ++index)
            {
                const auto& tab = m_tabs[index];
                if (IsOpen(tab) && point.X < tab.Button.X + tab.Button.Width * 0.5f)
                {
                    return index;
                }
            }
        }
        return m_tabs.size();
    }

    SlateRect EditorTabGroup::GetInsertionMarker(std::size_t index) const noexcept
    {
        constexpr float kMarkerWidth = 3.0f;
        float x = m_tabBar.X;
        for (std::size_t previous = 0; previous < index; ++previous)
        {
            const auto& tab = m_tabs[previous];
            if (IsOpen(tab))
            {
                x = tab.Button.X + tab.Button.Width;
            }
        }
        const auto width = std::min(m_tabBar.Width, kMarkerWidth);
        return SlateRect
        {
            std::clamp(x - width * 0.5f, m_tabBar.X, m_tabBar.X + m_tabBar.Width - width),
            m_tabBar.Y, width, m_tabBar.Height,
        };
    }

    void EditorTabGroup::SelectFirstOpen() noexcept
    {
        const auto next = std::ranges::find_if(m_tabs, [&](const Tab& candidate)
        {
            return IsOpen(candidate);
        });
        m_active = next == m_tabs.end() ? nullptr : next->GetWindow()->AsRef().AsPtr();
    }

    void EditorTabGroup::MoveTab(EditorWindow& window, EditorTabGroup& destination, std::size_t index)
    {
        const TabTransition sourceTransition(m_isChanging);
        const auto tab = std::ranges::find_if(m_tabs, [&](const Tab& entry)
        {
            return entry.GetWindow() == &window;
        });
        check(tab != m_tabs.end() && IsOpen(*tab));
        check(index <= destination.m_tabs.size());

        if (&destination == this)
        {
            const auto oldIndex = static_cast<std::size_t>(tab - m_tabs.begin());
            auto newIndex = oldIndex;
            if (index < oldIndex)
            {
                std::rotate(m_tabs.begin() + index, tab, tab + 1);
                newIndex = index;
            }
            else if (index > oldIndex + 1)
            {
                std::rotate(tab, tab + 1, m_tabs.begin() + index);
                newIndex = index - 1;
            }

            if (m_active.Get() == &window)
            {
                RefreshLayout();
            }
            else
            {
                Activate(m_tabs[newIndex]);
            }
            return;
        }

        const TabTransition destinationTransition(destination.m_isChanging);
        destination.m_tabs.reserve(destination.m_tabs.size() + 1);
        const bool wasActive = m_active.Get() == &window;
        if (wasActive)
        {
            window.OnDeactivate();
        }
        if (destination.m_active)
        {
            destination.m_active->OnDeactivate();
        }

        const auto retained = tab->Host.AsRef();
        RemoveChild(*retained);
        try
        {
            destination.AddChild(retained);
        }
        catch (...)
        {
            AddChild(retained);
            throw;
        }

        destination.m_tabs.insert(destination.m_tabs.begin() + index, std::move(*tab));
        m_tabs.erase(tab);
        if (wasActive)
        {
            SelectFirstOpen();
        }
        destination.m_active = window.AsRef();
        RefreshLayout();
        destination.RefreshLayout();
    }

    void EditorTabGroup::SelectTab(float x, float y)
    {
        for (const auto& tab : m_tabs)
        {
            if (ContainsRect(tab.Button, x, y) && IsOpen(tab))
            {
                Open(tab.Id);
                return;
            }
        }
    }

    void EditorTabGroup::CloseTab(float x, float y)
    {
        for (const auto& tab : m_tabs)
        {
            if (ContainsRect(tab.Button, x, y) && IsOpen(tab))
            {
                Close(tab.Id);
                return;
            }
        }
    }

    void EditorTabGroup::Paint(SlatePaintContext& draws) const
    {
        if (GetChildCount() == 0)
        {
            return;
        }

        Fill(draws, ToPixels(m_tabBar), kTabBarColor);
        for (const auto& tab : m_tabs)
        {
            const auto button = ToPixels(tab.Button);
            if (!IsOpen(tab) || button.IsEmpty())
            {
                continue;
            }

            if (tab.GetWindow() == m_active.Get())
            {
                Fill(draws, button, kTabColor);
                Fill(draws, RhiViewport
                {
                    button.X, button.Y + button.Height - 1, button.Width, 1,
                }, kActiveHandleColor);
            }
            if (button.Width > kInset && button.Height > 5)
            {
                PaintLabel(draws, *tab.Label, button, button.Y + 5);
            }
        }
    }

    void EditorRowsWindow::SetRow(std::size_t index, String text)
    {
        text = TextBlock::ReplaceUnsupportedGlyphs(text, *GetEditorFont(), GetEditorFallbackFonts());
        check(index <= m_rows.size());
        if (index < m_rows.size() && m_rows[index]->GetText() == text)
        {
            return;
        }
        InvalidatePaint();
        if (index == m_rows.size())
        {
            m_rows.emplace_back(MakeShared<TextBlock>(std::move(text), GetEditorFont(), 16.0f, kTextColor, GetEditorFallbackFonts()));
        }
        else
        {
            m_rows[index]->SetText(std::move(text));
        }
    }

    void EditorRowsWindow::ClearRows() noexcept
    {
        InvalidatePaint();
        m_rows.clear();
    }

    const std::vector<SharedPtr<TextBlock>>& EditorRowsWindow::GetRows() const noexcept
    {
        return m_rows;
    }

    void PropertiesWindow::Prepare()
    {
        m_caretPrefix = MakeShared<TextBlock>(String(), GetEditorFont(), 16.0f, kTextColor, GetEditorFallbackFonts());
    }

    std::size_t PropertiesWindow::FindTextCaret(std::u16string_view text, float fieldX, float clickX, bool alreadyFocused) const
    {
        const auto target = clickX - fieldX - 4 + static_cast<float>(alreadyFocused ? m_textScroll : 0);
        const auto measure = [&](std::size_t offset)
        {
            m_caretPrefix->SetText(TextBlock::ReplaceUnsupportedGlyphs(String(text.substr(0, offset)), *GetEditorFont(), GetEditorFallbackFonts()));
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

    PropertiesEditor& PropertiesWindow::GetEditor() noexcept
    {
        return m_editor;
    }

    void PropertiesWindow::OnDeactivate()
    {
        m_editor.FinishEdit(false);
    }

    void PropertiesWindow::PaintContent(SlatePaintContext& draws) const
    {
        const auto& rows = GetRows();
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
        const auto edited = m_editor.GetEditedField();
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
                const auto decoration = m_editor.GetTextEditDecoration();
                const auto measure = [&](std::u16string_view prefix)
                {
                    m_caretPrefix->SetText(TextBlock::ReplaceUnsupportedGlyphs(String(prefix), *GetEditorFont(), GetEditorFallbackFonts()));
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
            if (!m_editor.IsDragging())
            {
                Fill(draws, RhiViewport{clip.X + static_cast<uint32_t>(caret), clip.Y + 2, 1, clip.Height - 5}, kTextColor);
            }
        };

        std::size_t textIndex = 0;
        for (std::size_t row = 0; row < m_editor.GetRowCount(); ++row)
        {
            const auto layout = m_editor.GetRowLayout(GetBounds(), row);
            if (layout.Label.Y >= static_cast<float>(bottom))
            {
                break;
            }
            if (layout.Label.Y < static_cast<float>(bounds.Y))
            {
                textIndex += 1 + 2 * m_editor.GetFieldCount(row);
                continue;
            }
            check(textIndex < rows.size());
            using RowKind = PropertiesEditor::RowKind;
            const auto* headerColor = layout.Kind == RowKind::Section || layout.Kind == RowKind::ComponentSection ?
                &kInspectorSectionColor : (layout.Kind == RowKind::Inline ? &kInspectorHeaderColor : nullptr);
            const auto& label = *rows[textIndex++];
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
            const auto count = m_editor.GetFieldCount(row);
            for (std::size_t column = 0; column < count; ++column)
            {
                const PropertiesEditor::FieldIndex index{row, column};
                const auto field = m_editor.GetFieldLayout(layout, index);
                check(textIndex + 1 < rows.size());
                if (const auto isChecked = m_editor.GetCheckboxValue(index))
                {
                    PaintCheckbox(draws, field.Value, bottom, *isChecked);
                    textIndex += 2;
                    continue;
                }
                paintCell(field.Label, *rows[textIndex++], nullptr, 1);
                paintCell(field.Value, *rows[textIndex++], &kFieldColor, 4, edited == index,
                    m_editor.GetTextField() == index);
            }
        }
    }

    OutlinerWindow::OutlinerWindow()
        : m_tree(MakeShared<TreeView>(GetEditorFont(), GetEditorFallbackFonts(), kFirstRowTop))
    {
    }

    const SharedRef<TreeView>& OutlinerWindow::GetTree() const noexcept
    {
        return m_tree;
    }

    void OutlinerWindow::PaintContent(SlatePaintContext& draws) const
    {
        constexpr float kLevel = 0.027f;
        Fill(draws, ToPixels(GetBounds()), std::array<float, 4>
        {
            kLevel, kLevel, kLevel * 1.18f, 1,
        });
    }

    void EditorWorkspace::SetLayoutPath(const EditorText& path)
    {
        m_layoutPath = static_cast<std::filesystem::path>(path.Value);
    }

    void EditorWorkspace::SetProjectRoot(const EditorText& path)
    {
        m_projectRoot = static_cast<std::filesystem::path>(path.Value);
    }

    void EditorWorkspace::SetBuildService(const SharedRef<EditorBuildService>& service)
    {
        m_buildService = service;
    }

    void EditorWorkspace::SetScriptActorFactory(const SharedRef<ScriptActorFactory>& factory)
    {
        m_scriptActorFactory = factory;
    }

    void EditorWorkspace::SetComponentInspectorBridge(const SharedRef<ScriptComponentInspectorBridge>& bridge)
    {
        m_componentInspectorBridge = bridge;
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

    void EditorWorkspace::Install(const SharedRef<Widget>& root, const SharedRef<EditorTabGroup>& outlinerGroup,
        const SharedRef<EditorTabGroup>& viewport, const SharedRef<EditorTabGroup>& propertiesGroup,
        const SharedRef<EditorTabGroup>& projectGroup, bool openNewScene)
    {
        const auto containsGroup = [&](const EditorTabGroup& group)
        {
            auto* ancestor = static_cast<const Widget*>(&group);
            while (ancestor != nullptr && ancestor != root.Get())
            {
                ancestor = ancestor->GetParent();
            }
            return ancestor != nullptr;
        };

        if (root->GetParent() != nullptr || s_pendingWorkspace ||
            outlinerGroup.Get() == viewport.Get() || outlinerGroup.Get() == propertiesGroup.Get() ||
            viewport.Get() == propertiesGroup.Get() || projectGroup.Get() == outlinerGroup.Get() ||
            projectGroup.Get() == viewport.Get() || projectGroup.Get() == propertiesGroup.Get() ||
            !containsGroup(*outlinerGroup) || !containsGroup(*viewport) || !containsGroup(*propertiesGroup) ||
            !containsGroup(*projectGroup))
        {
            throw std::logic_error("The editor requires one detached layout containing its four tab groups.");
        }

        const auto outliner = MakeShared<OutlinerWindow>();
        const auto properties = MakeShared<PropertiesWindow>();
        const auto sceneView = MakeShared<SceneViewWindow>();
        const auto gameView = MakeShared<GameViewWindow>();
        const auto project = MakeShared<ProjectBrowserWindow>(m_projectRoot);
        outlinerGroup->Register(kOutlinerId, String(u"Outliner"), outliner, outliner->GetTree());
        propertiesGroup->Register(kPropertiesId, String(u"Properties"), properties);
        viewport->Register(kGameViewId, String(u"Game View"), gameView);
        viewport->Register(kSceneViewId, String(u"Scene View"), sceneView);
        projectGroup->Register(kProjectId, String(u"Project"), project);
        viewport->Open(kSceneViewId);
        viewport->Open(kGameViewId);
        outlinerGroup->Open(kOutlinerId);
        propertiesGroup->Open(kPropertiesId);
        projectGroup->Open(kProjectId);

        s_pendingWorkspace = std::make_unique<WorkspaceOverlay>(root,
            outliner, properties, sceneView, gameView, project, m_inspector, m_layoutPath, openNewScene,
            m_buildService, m_scriptActorFactory, m_componentInspectorBridge);
    }

    std::optional<WindowPlacement> GetEditorWindowPlacement() noexcept
    {
        return s_pendingWorkspace ? s_pendingWorkspace->GetMainWindowPlacement() : std::nullopt;
    }

    void ConfigureEditorWorkspace(Engine& engine)
    {
        auto workspace = std::move(s_pendingWorkspace);
        if (!workspace)
        {
            throw std::logic_error("The editor Script entry did not install its workspace.");
        }

        workspace->Prepare(engine);
        workspace->InstallNativeMenu();
        engine.SetOverlay(std::move(workspace));
    }
}
