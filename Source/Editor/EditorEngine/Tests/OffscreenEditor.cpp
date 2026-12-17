#include "ViewportWindows.h"
#include "BuildConfig.h"
#include "DockLayout.h"
#include "ScriptActorFactory.h"
#include "ColorBlock.h"
#include "CheckBox.h"
#include "ScrollBox.h"
#include "SizeBox.h"
#include "Slider.h"
#include "Spacer.h"
#include "BuildSettingsWindow.h"
#include "GpuProfilerWindow.h"
#include "Log.h"
#include "Internal/LogHistory.h"
#include "GlyphOutline.h"
#include "AssetRegistry.h"
#include "AssetEditor.h"
#include "ActorInspector.h"
#include "ComponentInspector.h"
#include "EditHistory.h"
#include "EditorWorkspace.h"
#include "MaterialFile.h"
#include "AssetMetadata.h"
#include "CameraComponent.h"
#include "DirectionalLightComponent.h"
#include "Engine.h"
#include "Launch.h"
#include "ManagedHost.h"
#include "MovementComponent.h"
#include "PlatformDefines.h"
#include "PlatformProcess.h"
#include "ProjectedDecalComponent.h"
#include "RhiDevice.h"
#include "RhiFrame.h"
#include "RhiOffscreenTarget.h"
#include "RhiTexture.h"
#include "SceneFile.h"
#include "SceneEdits.h"
#include "AssetYaml.h"
#include "PlayScene.h"
#include "NativeGamePlay.h"
#include "SlateRhiRenderer.h"
#include "Splitter.h"
#include "SkeletalMeshComponent.h"
#include "StaticMeshComponent.h"
#include "Type.h"
#include "YamlSerializer.h"
#if LIBE_TEST_PIE_PHYSICS
#include "BoxColliderComponent.h"
#include "RigidBodyComponent.h"
#endif
#include <array>
#include <algorithm>
#include <cmath>
#include <chrono>
#include <thread>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <numbers>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

extern "C" const libe::NativeObjectApi* LibeGetObjectBindingApi() noexcept;

#if LIBE_TEST_PIE_PHYSICS
void VerifyPhysicsQueries();
void VerifyCapsuleMovement();
#endif

namespace
{
    using namespace libe;

    // Exercise readback with a width that requires padded GPU rows on D3D12 and Metal.
    constexpr uint32_t kWidth = 1281;
    constexpr uint32_t kHeight = 720;
    constexpr int32_t kToolbarHeight = 36;
    constexpr float kDeltaTime = 1.0f / 60.0f;
    constexpr int32_t kHandleWidth = static_cast<int32_t>(Splitter::kHandleSize);
    constexpr int32_t kLeftHandle = static_cast<int32_t>((kWidth - kHandleWidth) * 0.26f);
    constexpr int32_t kViewLeft = kLeftHandle + kHandleWidth;
    constexpr int32_t kRightHandle = kViewLeft + static_cast<int32_t>((kWidth - kViewLeft - kHandleWidth) * 0.65f);
    constexpr int32_t kViewX = (kViewLeft + kRightHandle) / 2;
    constexpr int32_t kMiddleY = kHeight / 2;

    void Require(bool condition, const char* message)
    {
        if (!condition)
        {
            throw std::runtime_error(message);
        }
    }

#if defined(LIBE_NATIVE_GAME_MODULE_ID)
    void VerifyGameUnload(const AssetRegistry& assets, const std::string& before, const std::string& after);
    bool IsGameModuleMapped(const std::filesystem::path& path);
#endif

    void VerifyGameplayMouseButtons(Engine& engine, GameViewport& viewport, uint32_t width, uint32_t height,
        int32_t x, int32_t y, float dpiScale = 1.0f)
    {
        constexpr auto left = MouseButton::Left;
        constexpr auto right = MouseButton::Right;
        const MouseButtonEvent leftDown{left, true, x, y};
        const MouseButtonEvent leftUp{left, false, x, y};
        const MouseButtonEvent rightDown{right, true, x, y};
        const MouseButtonEvent rightUp{right, false, x, y};
        const auto tick = [&](std::initializer_list<PlatformEvent> events)
        {
            engine.TickOffscreen(width, height, 0.0f, events, dpiScale);
        };
        const auto leftIsClear = [&]
        {
            return !viewport.IsMouseButtonDown(left) && !viewport.WasMouseButtonPressed(left) &&
                !viewport.WasMouseButtonReleased(left);
        };

        tick({leftUp});
        viewport.SetMouseLookMode(MouseLookMode::Disabled);
        viewport.SetMouseLookMode(MouseLookMode::ClickToCapture);
        tick({leftDown, leftUp});
        Require(viewport.GetMouseLookCapturePoint() && leftIsClear(),
            "The capture click leaked a gameplay mouse button edge.");
        tick({leftDown});
        Require(viewport.IsMouseButtonDown(left) && viewport.WasMouseButtonPressed(left) &&
            !viewport.WasMouseButtonReleased(left), "The next press after capture did not reach gameplay.");
        tick({leftDown});
        Require(viewport.IsMouseButtonDown(left) && !viewport.WasMouseButtonPressed(left),
            "A duplicate down repeated the gameplay press.");
        tick({MouseButtonEvent{left, false, -1, -1}});
        Require(!viewport.IsMouseButtonDown(left) && !viewport.WasMouseButtonPressed(left) &&
            viewport.WasMouseButtonReleased(left), "Release outside the viewport did not end the held button.");
        tick({leftDown, leftUp});
        Require(!viewport.IsMouseButtonDown(left) && viewport.WasMouseButtonPressed(left) &&
            viewport.WasMouseButtonReleased(left), "A short gameplay click did not deliver both edges.");
        tick({});
        Require(leftIsClear(), "Mouse button edges lasted longer than one simulation tick.");

        tick({leftDown, KeyEvent{Key::Escape, true}, leftDown, rightDown, rightUp});
        Require(leftIsClear() && viewport.WasMouseButtonPressed(right) &&
            viewport.WasMouseButtonReleased(right) && !viewport.IsMouseButtonDown(right),
            "Escape leaked a stale left press while a different button was used.");
        tick({leftUp, leftDown});
        Require(viewport.IsMouseButtonDown(left) && viewport.WasMouseButtonPressed(left),
            "Release and re-press could not start new gameplay input after Escape.");
        tick({FocusEvent{false}, FocusEvent{true}});
        Require(!viewport.GetMouseLookAnchor() && leftIsClear(),
            "Regaining focus restored an old held button or leaked a release edge.");
        tick({leftUp, leftDown, leftUp});
        Require(viewport.GetMouseLookCapturePoint() && leftIsClear(),
            "The recapture click after focus loss reached gameplay.");
        tick({leftDown, WindowResizeEvent{width, height}});
        Require(!viewport.GetMouseLookAnchor() && leftIsClear(),
            "Resize kept capture or pending mouse button edges.");
        tick({leftUp});
        viewport.SetMouseLookMode(MouseLookMode::RightButtonDrag);
        tick({rightDown, leftDown});
        Require(viewport.IsMouseButtonDown(left) && !viewport.IsMouseButtonDown(right),
            "Right-button mouse look leaked its press or blocked a gameplay left press.");
        tick({KeyEvent{Key::Escape, true}});
        tick({rightUp, rightDown});
        Require(viewport.GetMouseLookAnchor() && leftIsClear(),
            "Recapturing with another button restored the old held left button.");
        tick({leftUp, leftDown});
        tick({rightUp});
        Require(!viewport.GetMouseLookAnchor() && leftIsClear(),
            "Ending right-button mouse look did not clear held gameplay buttons.");
        tick({leftUp});
        const MouseButtonEvent canceled
        {
            .Button = right,
            .IsCanceled = true,
        };
        tick({rightDown, leftDown, canceled, leftDown});
        Require(!viewport.GetMouseLookAnchor() && leftIsClear(),
            "Platform capture cancellation leaked a repeated press.");
        tick({rightUp, leftUp});
        viewport.SetMouseLookMode(MouseLookMode::Disabled);
    }

    void VerifyGameViewport(ScriptActorFactory& factory)
    {
        Engine player;
        player.InitializeOffscreen();
        Require(player.GetRenderSettings().Shadows == ShadowMethod::RayTraced16Upscaled,
            "The standalone engine shadow default differs from 16-ray upscaling.");
        const auto scene = player.GetScene();
        const auto actor = factory.Construct(String(u"libe.GameViewportProbe, libe.EditorEngine"));
        scene->AddActor(actor);
        const auto* managedType = actor->GetManagedType();
        Require(managedType && managedType->GetFullName() == TEXT("libe.GameViewportProbe") &&
            managedType->GetAssemblyName() == TEXT("libe.EditorEngine"),
            "An independently constructed managed Actor lost its Object type identity.");
        const auto snapshot = SerializeScene(*scene, &factory);
        Require(snapshot.find("libe.GameViewportProbe, libe.EditorEngine") != std::string::npos,
            "Scene serialization did not discover the Object's managed type automatically.");
        {
            String unsupported;
            const auto clone = CreatePlayScene(*scene, unsupported, &factory);
            Require(clone && SerializeScene(*clone, &factory) == snapshot,
                "PIE cloning did not preserve automatic managed type identity.");
        }
        scene->BeginPlay();
        const auto viewport = actor->GetGameViewport();
        Require(viewport && scene->GetGameViewport() == viewport, "Actor viewport context mismatch.");
        auto pixels = player.TickOffscreen(160, 90, kDeltaTime);
        Require(pixels[1] == 255 && pixels[0] == 0, "Managed HUD did not render without a camera.");
        const std::array<PlatformEvent, 1> press
        {
            MouseButtonEvent
            {
                MouseButton::Left, true, 10, 10,
            },
        };
        pixels = player.TickOffscreen(160, 90, kDeltaTime, press);
        Require(pixels[0] == 255 && pixels[1] == 0, "Managed HUD did not receive native pointer input.");
        Require(!viewport->IsMouseButtonDown(MouseButton::Left) && !viewport->WasMouseButtonPressed(MouseButton::Left),
            "A Slate-consumed press reached standalone gameplay.");
        const auto block = MakeShared<ColorBlock>(20, 20, std::array<float, 4>
        {
            1, 1, 0, 1,
        });
        viewport->AddWidgetAtOrder(block, 1);
        pixels = player.TickOffscreen(160, 90, kDeltaTime);
        Require(pixels[0] == 255 && pixels[1] == 255, "Native HUD Z-order failed.");
        viewport->RemoveWidget(block);
        Require(static_cast<bool>(block) && !block->GetParent(), "Removing HUD must detach it alive.");

        auto gameView = MakeShared<GameViewWindow>();
        gameView->Arrange(SlateRect
        {
            30, 20, 50, 30,
        });
        bool dirty = false;
        gameView->UpdateView(scene, dirty);
        std::vector<SlateColorRect> draws;
        SlatePaintContext gameContext(draws, gameView->GetGeometry().GetVisibleBounds());
        gameView->PaintContent(gameContext);
        Require(!draws.empty() && draws.front().X == 30 && draws.front().Width == 50 &&
            draws.front().Y == 20 && draws.front().Height == 30, "Editor HUD was not clipped to Game View.");
        Require(gameView->RouteUiInput(*scene, MouseButtonEvent
        {
            MouseButton::Left, true, 35, 25,
        }),
            "Editor Game View did not route HUD input.");
        Require(gameView->RouteUiInput(*scene, KeyEvent
        {
            Key::Space, true,
        }), "HUD keyboard focus failed.");
        draws.clear();
        gameView->PaintContent(gameContext);
        Require(draws.front().Color[2] == 1, "Editor input did not reach the managed widget.");
        gameView->RouteUiInput(*scene, MouseButtonEvent
        {
            MouseButton::Left, false, 35, 25,
        });
        Require(gameView->RouteUiInput(*scene, MouseButtonEvent
        {
            MouseButton::Left, true, 35, 25,
        }), "A managed press that cleared its own controls was not consumed.");
        Require(!viewport->RouteInput(KeyEvent
        {
            Key::Space, true,
        }), "A destroyed control retained keyboard focus.");
        const auto checkBox = MakeShared<CheckBox>();
        viewport->AddWidgetAtOrder(checkBox, 2);
        player.TickOffscreen(320, 180, kDeltaTime, {}, 2);
        Require(viewport->GetGeometry().Scale == 2 && !viewport->HasPendingViewportPaint(),
            "Standalone HUD must inherit DPI and retain clean draw caches.");
        Require(viewport->RouteInput(MouseButtonEvent
        {
            MouseButton::Left, true, 100, 50,
        }), "Native control did not capture routed pointer input.");
        viewport->RouteInput(MouseButtonEvent
        {
            MouseButton::Right, false, 100, 50,
        });
        Require(viewport->RouteInput(MouseButtonEvent
        {
            MouseButton::Left, false, 100, 50,
        }) && checkBox->IsChecked(), "DPI-scaled native checkbox activation failed.");
        const std::array<PlatformEvent, 1> pressSpace
        {
            KeyEvent{Key::Space, true},
        };
        player.TickOffscreen(320, 180, kDeltaTime, pressSpace, 2);
        Require(!viewport->IsKeyDown(Key::Space), "The focused checkbox leaked Space to gameplay.");
        const std::array<PlatformEvent, 1> releaseSpace
        {
            KeyEvent{Key::Space, false},
        };
        player.TickOffscreen(320, 180, kDeltaTime, releaseSpace, 2);
        Require(!checkBox->IsChecked(), "Focused native checkbox keyboard activation failed.");
        viewport->RemoveWidget(checkBox);
        const std::array<PlatformEvent, 2> shifts
        {
            KeyEvent{Key::LeftShift, true},
            KeyEvent{Key::RightShift, true},
        };
        player.TickOffscreen(320, 180, kDeltaTime, shifts, 2);
        Require(viewport->IsKeyDown(Key::LeftShift) && viewport->IsKeyDown(Key::RightShift),
            "Standalone gameplay did not receive both Shift keys.");
        const std::array<PlatformEvent, 2> blur
        {
            FocusEvent{false},
            KeyEvent{Key::LeftShift, true, true},
        };
        player.TickOffscreen(320, 180, kDeltaTime, blur, 2);
        Require(!viewport->IsKeyDown(Key::LeftShift) && !viewport->IsKeyDown(Key::RightShift),
            "Standalone gameplay retained Shift after focus loss.");
        const auto slider = MakeShared<Slider>();
        viewport->AddWidgetAtOrder(slider, 2);
        player.TickOffscreen(320, 180, kDeltaTime, {}, 2);
        slider->SetValue(0.25f);
        viewport->RouteInput(MouseButtonEvent
        {
            MouseButton::Left, true, 160, 50,
        });
        Require(slider->GetValue() == 0.5f, "Slider input did not use logical geometry.");
        viewport->RouteInput(FocusEvent
        {
            false,
        });
        Require(slider->GetValue() == 0.25f, "Routed capture loss did not restore the slider value.");
        viewport->RemoveWidget(slider);

        const auto outerScroll = MakeShared<ScrollBox>();
        const auto innerScroll = MakeShared<ScrollBox>();
        const auto innerFrame = MakeShared<SizeBox>();
        const auto innerContent = MakeShared<Spacer>();
        const auto outerContent = MakeShared<Spacer>();
        innerFrame->SetSizeOverride(-1, 60);
        innerContent->SetSize(20, 130);
        outerContent->SetSize(20, 210);
        innerScroll->AddChild(innerContent);
        innerFrame->AddChild(innerScroll);
        outerScroll->AddChild(innerFrame);
        outerScroll->AddChild(outerContent);
        viewport->AddWidgetAtOrder(outerScroll, 2);

        const std::array<PlatformEvent, 1> wheel
        {
            MouseWheelEvent
            {
                .Vertical = -0.5f,
                .Position = MouseMoveEvent
                {
                    200, 30,
                },
            },
        };
        player.TickOffscreen(320, 180, kDeltaTime, wheel, 2);
        Require(innerScroll->GetScrollOffset() == 24 && outerScroll->GetScrollOffset() == 0 &&
            !player.GetRoutedInput().MouseAvailable,
            "The inner ScrollBox did not consume a positioned wheel event on the DPI-scaled HUD.");
        innerScroll->SetScrollOffset(70);
        player.TickOffscreen(320, 180, kDeltaTime, wheel, 2);
        Require(innerScroll->GetScrollOffset() == 70 && outerScroll->GetScrollOffset() == 24,
            "An exhausted ScrollBox did not yield the wheel event to its parent.");

        innerScroll->SetScrollOffset(0);
        outerScroll->SetScrollOffset(0);
        Require(!gameView->RouteUiInput(*scene, MouseWheelEvent
        {
            .Vertical = -1,
            .Position = MouseMoveEvent
            {
                25, 25,
            },
        }) && innerScroll->GetScrollOffset() == 0, "Game View consumed a wheel event outside its clipped content.");
        Require(gameView->RouteUiInput(*scene, MouseWheelEvent
        {
            .Vertical = -3.5f,
            .Position = MouseMoveEvent
            {
                35, 25,
            },
            .IsPrecise = true,
        }) && innerScroll->GetScrollOffset() == 3.5f,
            "The editor Game View did not route precise scroll input in logical units.");
        viewport->RemoveWidget(outerScroll);
        player.TickOffscreen(320, 180, kDeltaTime, {}, 2);

        const MouseButtonEvent beginLook{MouseButton::Right, true, 160, 50};
        Require(!viewport->RouteInput(beginLook), "Game View captured the mouse without opting in.");
        viewport->SetMouseLookEnabled(true);
        Require(viewport->RouteInput(beginLook) && viewport->GetMouseLookAnchor().has_value(),
            "An unhandled right press did not start mouse look.");
        viewport->RouteInput(MouseDeltaEvent{20.0f, -10.0f});
        viewport->RouteInput(MouseDeltaEvent{4.0f, 6.0f});
        viewport->RouteInput(MouseButtonEvent{MouseButton::Right, false, 160, 50});
        Require(!viewport->GetMouseLookAnchor() && viewport->ConsumeMouseLookDelta() == Vector2f(12.0f, -2.0f) &&
            viewport->ConsumeMouseLookDelta() == Vector2f(), "Mouse look delta did not accumulate in logical pixels once.");

        viewport->SetMouseLookMode(MouseLookMode::ClickToCapture);
        Require(!viewport->RouteInput(beginLook) && !viewport->RouteInput(MouseWheelEvent{0, 2}),
            "Unfocused click-to-capture accepted right press or scrolling.");
        Require(viewport->RouteInput(MouseButtonEvent{MouseButton::Left, true, 160, 50}),
            "The focus click reached gameplay.");
        viewport->RouteInput(MouseButtonEvent{MouseButton::Left, false, 160, 50});
        viewport->RouteInput(MouseDeltaEvent{8, -4});
        viewport->RouteInput(MouseWheelEvent{1, 2});
        viewport->RouteInput(MouseWheelEvent{0, -0.5f});
        Require(viewport->GetMouseLookCapturePoint().has_value() &&
            viewport->ConsumeMouseLookDelta() == Vector2f(4, -2) &&
            viewport->ConsumeMouseLookWheelDelta() == 1.5f && viewport->ConsumeMouseLookWheelDelta() == 0,
            "Click-to-capture did not keep motion and wheel input after release.");
        Require(!viewport->RouteInput(MouseButtonEvent{MouseButton::Left, true, 160, 50}),
            "The focused viewport consumed an attack click.");
        VerifyGameplayMouseButtons(player, *viewport, 320, 180, 160, 50, 2);
        player.TickOffscreen(320, 180, kDeltaTime, press, 2);
        Require(viewport->IsMouseButtonDown(MouseButton::Left), "The EndPlay fixture did not hold a gameplay button.");
        scene->EndPlay();
        Require(!viewport->IsMouseButtonDown(MouseButton::Left) && !viewport->WasMouseButtonPressed(MouseButton::Left) &&
            !viewport->WasMouseButtonReleased(MouseButton::Left), "Ending Play retained gameplay mouse state.");
        player.SetSimulationScene(nullptr);
        Require(!viewport && !actor->GetGameViewport(), "Stopping execution retained the game UI.");
    }

    void VerifyScriptSceneProperties(ScriptActorFactory& factory, bool writeSource)
    {
        const auto directory = std::filesystem::path("Persistence");
        const auto path = directory / "State.libeasset";
        if (writeSource)
        {
            std::filesystem::create_directories(directory);
            const auto scene = MakeShared<Scene>();
            const auto actor = factory.Construct(TEXT("ScenePropertyProbe.PersistenceActor, test.Persistence"));
            actor->SetName(TEXT("Authoring"));
            scene->AddActor(actor);
            const auto parent = scene->CreateActor();
            parent->SetName(TEXT("Hierarchy Parent"));
            parent->GetTransform().Position = Vector3f(2, 3, 4);
            actor->SetParent(parent);
            scene->BeginPlay();
            scene->EndPlay();
            SaveScene(path, *scene, &factory);
        }

        const AssetRegistry assets({directory});
        const auto restored = LoadScene(path, assets, &factory);
        restored->BeginPlay();
        restored->EndPlay();
    }

    void VerifySlateImage()
    {
        RhiDevice device;
        device.Initialize();
        SlateRhiRenderer renderer;
        renderer.Initialize(device);
        RhiOffscreenTarget target;
        target.Initialize(device);

        const std::array<uint8_t, 16> texels
        {
            255, 0, 0, 128, 0, 255, 0, 255,
            0, 0, 255, 255, 128, 128, 128, 255,
        };
        auto texture = std::make_shared<RhiTexture>();
        texture->Initialize(device, RhiTextureDesc
        {
            .Width = 2,
            .Height = 2,
            .Pixels = std::as_bytes(std::span(texels)),
            .Format = RhiTextureFormat::Rgba8Srgb,
        });
        const SlateColorRect image
        {
            .X = 2,
            .Y = 3,
            .Width = 8,
            .Height = 8,
            .Color =
            {
                1.0f, 0.5f, 1.0f, 1.0f,
            },
            .Texture = texture,
        };
        constexpr uint32_t kImageTargetWidth = 13;
        constexpr uint32_t kImageTargetHeight = 15;
        target.BeginFrame(kImageTargetWidth, kImageTargetHeight, {0, 0, 0, 1});
        renderer.Record(&target, kImageTargetWidth, kImageTargetHeight, std::span(&image, 1));
        const auto pixels = target.ReadPixels();
        Require(pixels.size() == kImageTargetWidth * kImageTargetHeight * 4, "Unexpected Slate image readback size.");

        const auto requirePixel = [&](uint32_t x, uint32_t y, std::array<int, 4> expected)
        {
            const auto offset = (y * kImageTargetWidth + x) * 4;
            for (size_t channel = 0; channel < expected.size(); ++channel)
            {
                Require(std::abs(pixels[offset + channel] - expected[channel]) <= 1,
                    "Unexpected Slate image pixel.");
            }
        };
        requirePixel(1, 3, {0, 0, 0, 255});
        requirePixel(3, 4, {188, 0, 0, 255});
        requirePixel(8, 4, {0, 188, 0, 255});
        requirePixel(3, 9, {0, 0, 255, 255});
        requirePixel(8, 9, {128, 92, 128, 255});

        // Numeric pages must preserve fill rules, in-band order changes, clipping,
        // page rollover, and queued draws after the cache relinquishes ownership.
        const auto makeOutline = [](bool evenOdd, bool crossing)
        {
            auto outline = std::make_shared<GlyphOutline>();
            outline->Bounds =
            {
                0, 0, 1, 1,
            };
            outline->EvenOddFill = evenOdd;
            if (crossing)
            {
                outline->Curves =
                {
                    {
                        {
                            0.25f, 0,
                        },
                        {
                            0.50f, 0.5f,
                        },
                        {
                            0.75f, 1,
                        },
                    },
                    {
                        {
                            0.26f, 1,
                        },
                        {
                            0.51f, 0.5f,
                        },
                        {
                            0.76f, 0,
                        },
                    },
                };
            }
            else
            {
                // Two 0.1-pixel strips with opposite contour orientations.
                outline->Curves =
                {
                    {
                        {
                            0.1f, 0,
                        },
                        {
                            0.1f, 0.5f,
                        },
                        {
                            0.1f, 1,
                        },
                    },
                    {
                        {
                            0.2f, 1,
                        },
                        {
                            0.2f, 0.5f,
                        },
                        {
                            0.2f, 0,
                        },
                    },
                    {
                        {
                            0.6f, 1,
                        },
                        {
                            0.6f, 0.5f,
                        },
                        {
                            0.6f, 0,
                        },
                    },
                    {
                        {
                            0.7f, 0,
                        },
                        {
                            0.7f, 0.5f,
                        },
                        {
                            0.7f, 1,
                        },
                    },
                };
            }
            for (auto& band : outline->Bands)
            {
                for (uint32_t curve = 0; curve < outline->Curves.size(); ++curve)
                {
                    band.push_back(curve);
                }
            }
            return outline;
        };
        constexpr uint32_t kGlyphWidth = 140;
        target.BeginFrame(kGlyphWidth, 20, {0, 0, 0, 1});
        std::vector<SlateColorRect> glyphDraws;
        for (uint32_t index = 0; index < 130; ++index)
        {
            glyphDraws.push_back(SlateColorRect
            {
                .X = index + 4,
                .Y = 18,
                .Width = 1,
                .Height = 1,
                .Color =
                {
                    1, 1, 1, 1,
                },
                .Outline = makeOutline(index % 2 != 0, false),
            });
        }
        for (uint32_t index = 0; index < 2; ++index)
        {
            glyphDraws.push_back(SlateColorRect
            {
                .X = index,
                .Y = 0,
                .Width = 1,
                .Height = 16,
                .Color =
                {
                    1, 1, 1, 1,
                },
                .Outline = makeOutline(index != 0, true),
            });
        }
        renderer.Record(&target, kGlyphWidth, 20, glyphDraws);
        renderer.ClearGlyphCache();
        const auto glyphPixels = target.ReadPixels();
        const auto srgb = [](float linear)
        {
            return static_cast<int>(std::round((linear <= 0.0031308f ? linear * 12.92f :
                1.055f * std::pow(linear, 1.0f / 2.4f) - 0.055f) * 255.0f));
        };
        for (uint32_t x = 4; x < 134; ++x)
        {
            Require(std::abs(glyphPixels[(18 * kGlyphWidth + x) * 4] - srgb(0.2f)) <= 1,
                "Glyph page allocation or cache clearing changed thin-strip coverage.");
        }
        for (uint32_t row = 0; row < 16; ++row)
        {
            float coverage = 0;
            for (uint32_t sample = 0; sample < 16; ++sample)
            {
                const float y = (static_cast<float>(row) + (static_cast<float>(sample) + 0.5f) / 16.0f) / 16.0f;
                coverage += std::abs(0.51f - y) / 16.0f;
            }
            for (uint32_t x = 0; x < 2; ++x)
            {
                // A one-pixel-wide D3D12 quad already differs by two sRGB levels
                // from ideal sample coordinates in the original general shader.
                Require(std::abs(glyphPixels[(row * kGlyphWidth + x) * 4] - srgb(coverage)) <= 2,
                    "Sorted glyph sweep or order-change fallback changed intersecting contour coverage.");
            }
        }
        // Compare direct outlines with repeated coverage, including color/opacity,
        // fractional phase, two Record calls sharing a frame, cancellation and clearing.
        std::vector<SlateColorRect> repeated;
        const auto crossing = makeOutline(false, true);
        for (uint32_t i = 0; i < 12; ++i)
        {
            repeated.push_back(SlateColorRect
            {
                .X = 2 + i * 9,
                .Y = 30,
                .Width = i < 8 ? 3u : 2u,
                .Height = 16,
                .Color =
                {
                    i % 2 == 0 ? 1.0f : 0.25f, 0.5f, 0.75f, i % 3 == 0 ? 0.5f : 1.0f,
                },
                .Outline = crossing,
                .SourceBounds =
                {
                    i % 4 < 2 ? 0.0f : -0.125f, 0, 1, 1,
                },
            });
        }
        auto direct = repeated;
        // Force the reference onto the direct path through the normal capacity policy.
        // Unique keys now use coverage too; identity changes must not select a path.
        direct.push_back(SlateColorRect
        {
            .X = 0,
            .Y = 0,
            .Width = kGlyphWidth,
            .Height = 80,
            .Color =
            {
                0, 0, 0, 0,
            },
            .Outline = crossing,
        });
        target.BeginFrame(kGlyphWidth, 80, {0.02f, 0.03f, 0.04f, 1});
        renderer.Record(&target, kGlyphWidth, 80, direct);
        const auto reference = target.ReadPixels();
        for (uint32_t frame = 0; frame < 3; ++frame)
        {
            target.BeginFrame(kGlyphWidth, 80, {0.02f, 0.03f, 0.04f, 1});
            renderer.Record(&target, kGlyphWidth, 80, std::span(repeated).first(8));
            if (frame == 2)
            {
                // Exhaust the second Record's coverage budget after smaller keys
                // were packed. The whole call must fall back without stale cache UVs.
                // Transparent ink preserves the direct reference image.
                repeated.push_back(SlateColorRect
                {
                    .X = 0,
                    .Y = 0,
                    .Width = kGlyphWidth,
                    .Height = 80,
                    .Color =
                    {
                        0, 0, 0, 0,
                    },
                    .Outline = crossing,
                });
            }
            renderer.Record(&target, kGlyphWidth, 80, std::span(repeated).subspan(8));
            if (frame == 0)
            {
                target.CancelFrame();
                continue;
            }
            if (frame == 2)
            {
                renderer.ClearGlyphCache();
            }
            const auto cached = target.ReadPixels();
            Require(cached.size() == reference.size(), "Coverage cache changed target extent.");
            for (std::size_t pixel = 0; pixel < cached.size(); ++pixel)
            {
                Require(std::abs(cached[pixel] - reference[pixel]) <= 2,
                    "Repeated coverage changed color, opacity, phase or queued resource lifetime.");
            }
        }
    }

    std::vector<uint8_t> TickWorkspace(Engine& engine, uint32_t width, uint32_t height, float deltaTime,
        std::span<const PlatformEvent> events = std::span<const PlatformEvent>())
    {
        auto windowEvents = std::vector<PlatformEvent>(events.begin(), events.end());
        for (auto& event : windowEvents)
        {
            if (auto* button = std::get_if<MouseButtonEvent>(&event))
            {
                button->Y += kToolbarHeight;
            }
            else if (auto* move = std::get_if<MouseMoveEvent>(&event))
            {
                move->Y += kToolbarHeight;
            }
            else if (auto* wheel = std::get_if<MouseWheelEvent>(&event); wheel && wheel->Position)
            {
                wheel->Position->Y += kToolbarHeight;
            }
        }

        auto pixels = engine.TickOffscreen(width, height + kToolbarHeight, deltaTime, windowEvents);
        pixels.erase(pixels.begin(), pixels.begin() + width * kToolbarHeight * 4);
        return pixels;
    }

    std::vector<uint8_t> ReplayEdit(Engine& engine, Key key)
    {
        const std::array<PlatformEvent, 2> events
        {
            KeyEvent
            {
                .KeyCode = key,
                .IsDown = true,
                .HasShortcutModifier = true,
            },
            KeyEvent
            {
                .KeyCode = key,
            },
        };
        return TickWorkspace(engine, kWidth, kHeight, kDeltaTime, events);
    }

    void VerifyEditTransaction()
    {
        EditHistory history;
        int value = 3;
        bool failUndo = false;
        bool failRedo = false;
        const auto valid = []
        {
            return true;
        };
        const std::vector<EditHistory::Change> changes
        {
            EditHistory::Change
            {
                .IsValid = valid,
                .Apply = [&](bool redo)
                {
                    if (!redo && failUndo)
                    {
                        throw std::runtime_error("Undo step failed.");
                    }
                    value += redo ? 2 : -2;
                },
            },
            EditHistory::Change
            {
                .IsValid = valid,
                .Apply = [&](bool redo)
                {
                    if (redo && failRedo)
                    {
                        throw std::runtime_error("Redo step failed.");
                    }
                    value = redo ? value * 2 : value / 2;
                },
            },
        };
        const auto fails = [](auto&& action)
        {
            try
            {
                action();
            }
            catch (const std::runtime_error&)
            {
                return true;
            }
            return false;
        };
        const auto execute = [&]
        {
            return history.Execute(EditHistory::Scope::Scene, changes);
        };

        Require(execute() && value == 10, "A transaction did not apply its changes in order.");
        failUndo = true;
        Require(fails([&]
        {
            history.Undo();
        }) && value == 10 && history.CanUndo() && !history.CanRedo(),
            "A failed compound Undo did not restore the value and cursor.");
        failUndo = false;
        history.Undo();
        Require(value == 3 && !history.CanUndo() && history.CanRedo(),
            "The transaction was not reversed by one Undo.");

        failRedo = true;
        Require(fails(execute) && value == 3 && history.CanRedo(), "A failed new edit lost the redo branch.");
        Require(fails([&]
        {
            history.Redo();
        }) && value == 3 && !history.CanUndo() && history.CanRedo(),
            "A failed compound Redo did not restore the value and cursor.");
        failRedo = false;
        history.Redo();
        Require(value == 10 && history.CanUndo() && !history.CanRedo(),
            "A transaction could not be replayed after a failed attempt.");
    }

    void Capture(Engine& engine, const char* fileName, std::span<const PlatformEvent> events = std::span<const PlatformEvent>(),
        uint32_t width = kWidth, uint32_t height = kHeight, float deltaTime = kDeltaTime)
    {
        const auto pixels = TickWorkspace(engine, width, height, deltaTime, events);
        Require(pixels.size() == width * height * 4, "Offscreen readback returned an unexpected pixel count.");

        std::ofstream file(std::string(fileName) + ".rgba", std::ios::binary);
        file.write(reinterpret_cast<const char*>(pixels.data()), static_cast<std::streamsize>(pixels.size()));
        file.close();
        Require(file.good(), "Cannot write offscreen capture.");
    }

    template<class Predicate>
    MouseMoveEvent FindViewportPixel(std::span<const uint8_t> pixels, Predicate matches)
    {
        for (int32_t y = 30; y < kMiddleY * 2; ++y)
        {
            for (int32_t x = kRightHandle - 1; x >= kViewLeft; --x)
            {
                const auto offset = (static_cast<size_t>(y) * kWidth + x) * 4;
                if (matches(pixels[offset], pixels[offset + 1], pixels[offset + 2]))
                {
                    return MouseMoveEvent
                    {
                        .X = x,
                        .Y = y,
                    };
                }
            }
        }
        throw std::runtime_error("Expected mesh or gizmo pixels were not rendered.");
    }

    MouseButtonEvent Button(MouseButton button, bool down, int32_t x, int32_t y)
    {
        return MouseButtonEvent
        {
            .Button = button,
            .IsDown = down,
            .X = x,
            .Y = y,
        };
    }

    std::array<PlatformEvent, 2> Click(MouseButton button, int32_t x, int32_t y)
    {
        return
        {
            Button(button, true, x, y),
            Button(button, false, x, y),
        };
    }

    std::array<PlatformEvent, 3> Drag(MouseButton button, int32_t x, int32_t y, int32_t deltaX, int32_t deltaY)
    {
        return
        {
            Button(button, true, x, y),
            MouseMoveEvent
            {
                .X = x + deltaX,
                .Y = y + deltaY,
            },
            Button(button, false, x + deltaX, y + deltaY),
        };
    }

    void AppendClick(std::vector<PlatformEvent>& events, MouseButton button, int32_t x, int32_t y)
    {
        const auto click = Click(button, x, y);
        events.insert(events.end(), click.begin(), click.end());
    }

    std::vector<PlatformEvent> MainMenuAction(int32_t menu, int32_t row)
    {
        return std::vector<PlatformEvent>
        {
            MenuCommandEvent
            {
                .Command = static_cast<uint16_t>(1 + menu * 32 + row),
            },
        };
    }

    std::vector<PlatformEvent> EditName(std::u32string_view text, Key finish)
    {
        std::vector<PlatformEvent> events;
        AppendClick(events, MouseButton::Left, kWidth - 80, 48);
        for (const auto character : text)
        {
            events.emplace_back(TextInputEvent
            {
                .CodePoint = character,
            });
        }
        events.emplace_back(KeyEvent
        {
            .KeyCode = finish,
            .IsDown = true,
        });
        events.emplace_back(KeyEvent
        {
            .KeyCode = finish,
            .IsDown = false,
        });
        return events;
    }

    void VerifyPickingAndGizmo(Engine& engine, Actor& box)
    {
        const auto viewport = TickWorkspace(engine, kWidth, kHeight, kDeltaTime);
        const auto countOutline = [](std::span<const uint8_t> pixels)
        {
            uint32_t count = 0;
            for (uint32_t y = 30; y < kHeight * 3 / 5; ++y)
            {
                for (int32_t x = kViewLeft; x < kRightHandle; ++x)
                {
                    const auto offset = (static_cast<std::size_t>(y) * kWidth + x) * 4;
                    if (pixels[offset] >= 250 && pixels[offset + 1] >= 173 && pixels[offset + 1] <= 185 &&
                        pixels[offset + 2] >= 38 && pixels[offset + 2] <= 50)
                    {
                        ++count;
                    }
                }
            }
            return count;
        };
        Require(countOutline(viewport) == 0, "An unselected Box showed a selection outline.");

        const auto mesh = FindViewportPixel(viewport, [](int red, int green, int blue)
        {
            return red >= 160 && red <= 225 && red - green > 65 && green - blue > 40 && blue >= 40 && blue <= 85;
        });
        const auto selected = TickWorkspace(engine, kWidth, kHeight, kDeltaTime, Click(MouseButton::Left, mesh.X, mesh.Y));
        Require(countOutline(selected) > 20, "Picking a mesh in Scene View did not draw its outline.");
        const auto handle = FindViewportPixel(selected, [](int red, int green, int blue)
        {
            return red >= 252 && std::abs(green - 66) <= 3 && std::abs(blue - 77) <= 3;
        });

        const auto start = box.GetTransform().Position;
        const auto drag = Drag(MouseButton::Left, handle.X, handle.Y, 32, 0);
        Capture(engine, "gizmo-preview", std::span(drag).first(2));
        const auto preview = box.GetTransform().Position;
        Require(preview[0] != start[0] && preview[1] == start[1] && preview[2] == start[2],
            "Scene picking or X-axis drag did not move the selected Box.");

        const std::array<PlatformEvent, 3> cancel
        {
            KeyEvent
            {
                .KeyCode = Key::Escape,
                .IsDown = true,
            },
            KeyEvent
            {
                .KeyCode = Key::Escape,
                .IsDown = false,
            },
            drag.back(),
        };
        Capture(engine, "gizmo-cancelled", cancel);
        Require(box.GetTransform().Position == start, "Cancelling a gizmo drag did not restore the Box transform.");

        Capture(engine, "gizmo-committed", drag);
        Require(box.GetTransform().Position == preview, "Releasing the gizmo did not commit the drag.");

        const auto shortcut = [&](Key key)
        {
            const std::array<PlatformEvent, 2> events
            {
                KeyEvent
                {
                    .KeyCode = key,
                    .IsDown = true,
                    .HasShortcutModifier = true,
                },
                KeyEvent
                {
                    .KeyCode = key,
                },
            };
            (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, events);
        };
        box.GetTransform().Position[1] += 0.5f;
        const auto independentY = box.GetTransform().Position[1];
        shortcut(Key::Z);
        Require(box.GetTransform().Position == Vector3f(start[0], independentY, start[2]),
            "One Undo did not restore the gizmo change while preserving the independent Y position.");
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, MainMenuAction(1, 3));
        Require(box.GetTransform().Position == Vector3f(preview[0], independentY, preview[2]),
            "Edit > Redo did not restore the gizmo change while preserving the independent Y position.");
        box.GetTransform().Position[1] = start[1];

        std::vector<PlatformEvent> editPosition;
        AppendClick(editPosition, MouseButton::Left, kWidth - 30, 114);
        editPosition.emplace_back(KeyEvent
        {
            .KeyCode = Key::A,
            .IsDown = true,
            .HasShortcutModifier = true,
        });
        editPosition.emplace_back(KeyEvent
        {
            .KeyCode = Key::A,
        });
        editPosition.emplace_back(TextInputEvent
        {
            U'2',
        });
        editPosition.emplace_back(KeyEvent
        {
            .KeyCode = Key::Enter,
            .IsDown = true,
        });
        editPosition.emplace_back(KeyEvent
        {
            .KeyCode = Key::Enter,
        });
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, editPosition);
        Require(box.GetTransform().Position == Vector3f(preview[0], preview[1], 2.0f),
            "Properties did not commit the Position Z edit.");
        shortcut(Key::Z);
        Require(box.GetTransform().Position == preview, "Undo did not restore the previous Properties value.");
        shortcut(Key::Z);
        Require(box.GetTransform().Position == start, "Properties and the gizmo did not share Undo order.");

        const auto pivot = FindViewportPixel(selected, [](int red, int green, int blue)
        {
            return std::abs(red - 226) <= 2 && red == green && green == blue;
        });
        const auto edit = [&](std::span<const PlatformEvent> events)
        {
            return TickWorkspace(engine, kWidth, kHeight, kDeltaTime, events);
        };
        const auto tool = [&](Key key)
        {
            const std::array<PlatformEvent, 3> events
            {
                MouseMoveEvent(pivot.X + 105, pivot.Y),
                KeyEvent
                {
                    .KeyCode = key,
                    .IsDown = true,
                },
                KeyEvent
                {
                    .KeyCode = key,
                },
            };
            return edit(events);
        };

        const auto beforeRotate = box.GetTransform().Rotation;
        const auto beforeScale = box.GetTransform().Scale;
        const auto rotation = tool(Key::E);
        const auto ring = FindViewportPixel(rotation, [](int red, int green, int blue)
        {
            return red >= 252 && std::abs(green - 66) <= 3 && std::abs(blue - 77) <= 3;
        });
        (void)edit(Drag(MouseButton::Left, ring.X, ring.Y, 26, 11));
        const auto afterRotate = box.GetTransform().Rotation;
        const auto delta = afterRotate * beforeRotate.Conjugate();
        Require(std::abs(delta.Vector_[0]) > 0.01f &&
            std::abs(delta.Vector_[1]) < 1e-5f && std::abs(delta.Vector_[2]) < 1e-5f &&
            box.GetTransform().Position == start && box.GetTransform().Scale == beforeScale,
            "The Scene View X ring did not rotate about world X.");

        (void)tool(Key::R);
        (void)edit(Drag(MouseButton::Left, pivot.X - 2, pivot.Y + 4, 30, -20));
        const auto scale = box.GetTransform().Scale;
        const auto factor = scale[0] / beforeScale[0];
        Require(factor > 1.1f &&
            (scale - beforeScale * factor).LengthSquared() < 1e-10f && box.GetTransform().Position == start &&
            box.GetTransform().Rotation == afterRotate, "The Scene View center handle did not scale uniformly.");

        box.GetTransform().Rotation = beforeRotate;
        box.GetTransform().Scale = beforeScale;
        (void)tool(Key::W);
        const auto planarDrag = Drag(MouseButton::Left, pivot.X + 16, pivot.Y - 17, 22, -19);
        (void)edit(planarDrag);
        const auto planar = box.GetTransform().Position;
        Require(planar[0] > start[0] && planar[1] > start[1] && planar[2] == start[2],
            "The Scene View XY handle did not move along both selected axes.");
        box.GetTransform().Position = start;

        const auto scene = engine.GetScene();
        const auto parent = scene->CreateActor();
        Transformf parentTransform
        {
            .Rotation = Quaternionf::FromAxisAngle(Vector3f(0, 0, 1), std::numbers::pi_v<float> / 3),
            .Scale = Vector3f(2.0f, 0.5f, 1.5f),
        };
        parentTransform.Position = start - parentTransform.TransformVector(start);
        parent->SetTransform(parentTransform);
        box.SetParent(parent);
        const auto parentedStart = box.GetWorldPosition();

        (void)edit({});
        (void)edit(planarDrag);
        Require((box.GetWorldPosition() - parentedStart).NearlyEquals(planar - start, 1e-4f),
            "The same Scene View drag must move the Box by the same world delta under a rotated, scaled parent.");

        box.SetParent(nullptr);
        box.GetTransform().Position = start;
        scene->DestroyActor(parent);
        const auto cleared = edit(Click(MouseButton::Left, kViewX, 65));
        Require(countOutline(cleared) == 0, "Clicking empty space did not remove the selection outline.");

        const auto outlinerSelection = edit(Click(MouseButton::Left, 36, 114));
        Require(countOutline(outlinerSelection) > 20, "Selecting the Box in Outliner did not draw its outline.");
        const auto gameView = edit(Click(MouseButton::Left, kViewLeft + 4, 14));
        Require(countOutline(gameView) == 0, "The selection outline leaked into Game View.");
        (void)edit(Click(MouseButton::Left, kViewLeft + 115, 14));
        (void)edit(Click(MouseButton::Left, kViewX, 65));
    }

    void VerifyViews(Engine& engine, Actor& box)
    {
        const auto sceneView = MakeShared<SceneViewWindow>();
        sceneView->Arrange(SlateRect
        {
            0, 0, 320, 180,
        });
        const auto rightButton = Button(MouseButton::Right, true, 160, 90);
        Require(sceneView->BeginLook(rightButton), "Could not start the Scene View movement probe.");
        InputState input;
        const std::array<PlatformEvent, 1> startLook
        {
            rightButton,
        };
        input.Apply(startLook);
        const auto step = [&](Key key, bool isDown)
        {
            const auto previous = sceneView->GetCameraPose().Position;
            const std::array<PlatformEvent, 1> events
            {
                KeyEvent
                {
                    .KeyCode = key,
                    .IsDown = isDown,
                },
            };
            input.BeginFrame();
            input.Apply(events);
            bool paintDirty = false;
            sceneView->UpdateView(input, 0.1f, nullptr, std::nullopt, true, paintDirty);
            return sceneView->GetCameraPose().Position - previous;
        };
        const auto fullSpeed = step(Key::D, true);
        const auto leftCtrl = step(Key::LeftControl, true);
        const auto normalAgain = step(Key::LeftControl, false);
        const auto rightCtrl = step(Key::RightControl, true);
        const auto stationary = step(Key::D, false);
        const auto descent = step(Key::Q, true);
        Require(fullSpeed.Length() > 0.0f && (leftCtrl * 3.0f - fullSpeed).Length() < 1e-5f &&
            (rightCtrl * 3.0f - fullSpeed).Length() < 1e-5f && (normalAgain - fullSpeed).Length() < 1e-5f,
            "Scene View Ctrl did not reduce camera movement to one third and restore normal speed on release.");
        Require(stationary.Length() == 0.0f && (descent - Vector3f(0.0f, -fullSpeed.Length() / 3.0f, 0.0f)).Length() < 1e-5f,
            "Scene View did not reserve vertical movement for Q and Space.");

        Capture(engine, "before");
        std::vector<PlatformEvent> reopenSceneView;
        AppendClick(reopenSceneView, MouseButton::Middle, kViewLeft + 115, 14);
        const auto openWindowMenu = MainMenuAction(3, 3);
        reopenSceneView.insert(reopenSceneView.end(), openWindowMenu.begin(), openWindowMenu.end());
        Capture(engine, "scene-view", reopenSceneView);
        VerifyPickingAndGizmo(engine, box);
        const std::array<PlatformEvent, 2> strafe
        {
            Button(MouseButton::Right, true, kViewX, kMiddleY),
            KeyEvent
            {
                .KeyCode = Key::D,
                .IsDown = true,
            },
        };
        Capture(engine, "scene-view-strafed", strafe, kWidth, kHeight, 0.2f);

        const std::array<PlatformEvent, 4> look
        {
            KeyEvent
            {
                .KeyCode = Key::D,
                .IsDown = false,
            },
            Button(MouseButton::Right, false, kViewX, kMiddleY),
            Button(MouseButton::Right, true, kViewX, kMiddleY),
            MouseDeltaEvent
            {
                .Y = -100.0f,
            },
        };
        Capture(engine, "scene-view-look", look);
        std::vector<PlatformEvent> gameView;
        gameView.emplace_back(Button(MouseButton::Right, false, kViewX, kMiddleY - 100));
        AppendClick(gameView, MouseButton::Left, kViewLeft + 4, 14);
        Capture(engine, "game-view", gameView);
    }

    void VerifyLighting(Engine& engine, Actor& light)
    {
        const auto initialRotation = light.GetTransform().Rotation;
        const auto rotated =
            Quaternionf::FromAxisAngle(Vector3f(0.0f, 1.0f, 0.0f), -0.8f) *
            Quaternionf::FromAxisAngle(Vector3f(1.0f, 0.0f, 0.0f), 0.5f);

        for (const auto tabOffset : {4, 115})
        {
            const auto initialPixels =
                TickWorkspace(engine, kWidth, kHeight, kDeltaTime, Click(MouseButton::Left, kViewLeft + tabOffset, 14));
            const std::vector<uint8_t> initial(initialPixels.begin(), initialPixels.end());
            light.GetTransform().Rotation = rotated;
            const auto changedPixels = TickWorkspace(engine, kWidth, kHeight, kDeltaTime);
            const std::vector<uint8_t> changed(changedPixels.begin(), changedPixels.end());
            light.SetActive(false);
            const auto ambient = TickWorkspace(engine, kWidth, kHeight, kDeltaTime);

            // The unlit orange Box identifies stable mesh pixels independently of the grid and other overlays.
            int brighter = 0;
            int darker = 0;
            for (int32_t y = 60; y < static_cast<int32_t>(kHeight); ++y)
            {
                for (int32_t x = kViewLeft; x < kRightHandle; ++x)
                {
                    const auto offset = (static_cast<std::size_t>(y) * kWidth + x) * 4;
                    if (std::abs(ambient[offset] - 118) <= 2 && std::abs(ambient[offset + 1] - 66) <= 2 &&
                        std::abs(ambient[offset + 2] - 31) <= 2)
                    {
                        const auto difference = changed[offset] - initial[offset];
                        brighter += difference > 15 ? 1 : 0;
                        darker += difference < -15 ? 1 : 0;
                    }
                }
            }
            Require(brighter > 30 && darker > 30, tabOffset == 4
                ? "Directional Light rotation did not change the lit Box faces in Game View."
                : "Directional Light rotation did not change the lit Box faces in Scene View.");

            const auto skyOffset = (100 * kWidth + kViewX) * 4;
            Require(initial[skyOffset + 2] > ambient[skyOffset + 2] + 20,
                "Disabling the Directional Light did not dim the default sky.");
            Require(changed[skyOffset + 2] + 35 < initial[skyOffset + 2],
                "Lowering the sun below the horizon did not produce a night sky.");

            light.SetActive(true);
            for (const auto yaw : {0.28f, -0.28f})
            {
                // Turn local +Z toward either side of the cameras, above the horizon.
                light.GetTransform().Rotation =
                    Quaternionf::FromAxisAngle(Vector3f(0.0f, 1.0f, 0.0f), std::numbers::pi_v<float> + yaw) *
                    Quaternionf::FromAxisAngle(Vector3f(1.0f, 0.0f, 0.0f), -0.24f);
                const auto sky = TickWorkspace(engine, kWidth, kHeight, kDeltaTime);
                int leftPeak = 0;
                int rightPeak = 0;
                for (int32_t y = 60; y < kMiddleY; ++y)
                {
                    for (int32_t x = kViewLeft; x < kRightHandle; ++x)
                    {
                        const auto offset = (static_cast<std::size_t>(y) * kWidth + x) * 4;
                        auto& peak = x < kViewX ? leftPeak : rightPeak;
                        peak = std::max(peak, static_cast<int>(sky[offset]));
                    }
                }
                Require(yaw > 0.0f ? leftPeak > rightPeak + 12 : rightPeak > leftPeak + 12,
                    "The default sky sun did not follow the Directional Light rotation.");
            }
            light.GetTransform().Rotation =
                Quaternionf::FromAxisAngle(Vector3f(0.0f, 1.0f, 0.0f), std::numbers::pi_v<float>);
            const auto dusk = TickWorkspace(engine, kWidth, kHeight, kDeltaTime);
            const auto horizonY = tabOffset == 4 ? kMiddleY : kMiddleY - 100;
            const auto duskOffset = (static_cast<std::size_t>(horizonY) * kWidth + kViewX - 100) * 4;
            Require(dusk[duskOffset] - dusk[duskOffset + 2] > 35,
                "A light at the horizon did not produce a warm sunset.");
            light.GetTransform().Rotation = initialRotation;
        }
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, Click(MouseButton::Left, kViewLeft + 4, 14));
    }

    void VerifyShadows(Engine& engine, Scene& scene, Actor& camera, Actor& box, Actor& light)
    {
        const auto originalCamera = camera.GetTransform();
        const auto originalBox = box.GetTransform();
        const auto originalLight = light.GetTransform();
        camera.GetTransform().Rotation = Quaternionf::FromAxisAngle(Vector3f(1.0f, 0.0f, 0.0f), -0.25f);
        auto& boxPosition = box.GetTransform().Position;
        boxPosition = Vector3f(0.0f, 0.5f, -1.5f);
        light.GetTransform().Rotation =
            Quaternionf::FromAxisAngle(Vector3f(0.0f, 1.0f, 0.0f), 1.15f) *
            Quaternionf::FromAxisAngle(Vector3f(1.0f, 0.0f, 0.0f), -0.65f);
        const auto receiver = scene.CreateActor();
        receiver->GetTransform().Position = Vector3f(0.0f, 0.0f, -1.5f);
        receiver->GetTransform().Scale = Vector3f(12.0f, 1.0f, 12.0f);
        AssetRegistry assets(
        {
            PlatformProcess::GetExecutablePath().parent_path() / "Assets",
        });
        Require(assets.Refresh().empty(), "Could not index the deployed engine assets.");
        receiver->AddComponent<StaticMeshComponent>()->SetMesh(
            assets.LoadStaticMesh("4eefa7e1-241d-4041-9933-1c2694855894"));

        // Measure ambient light with the Directional Light disabled and the same camera and receiver.
        light.SetActive(false);
        box.SetActive(false);
        const auto open = TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
            Click(MouseButton::Left, kViewLeft + 4, 14));
        box.SetActive(true);
        const auto contact = TickWorkspace(engine, kWidth, kHeight, kDeltaTime);
        receiver->SetActive(false);
        const auto withoutPlane = TickWorkspace(engine, kWidth, kHeight, kDeltaTime);
        receiver->SetActive(true);
        boxPosition[1] = 2.3f;
        const auto separated = TickWorkspace(engine, kWidth, kHeight, kDeltaTime);
        light.SetActive(true);
        boxPosition[1] = 0.5f;

        RhiDevice probe;
        probe.Initialize();
        const auto& deviceInfo = probe.GetInfo();
        const bool supportsRays = deviceInfo.SupportsRayQuery || deviceInfo.SupportsRayDispatch;
        probe.Shutdown();

        int ambientOccluded = 0;
        int distantOccluded = 0;
        for (int32_t y = kMiddleY; y < static_cast<int32_t>(kHeight); ++y)
        {
            for (int32_t x = kViewLeft; x < kRightHandle; ++x)
            {
                const auto offset = (static_cast<std::size_t>(y) * kWidth + x) * 4;
                if (std::abs(open[offset] - 118) > 2 || std::abs(open[offset + 1] - 66) > 2 ||
                    withoutPlane[offset] > withoutPlane[offset + 2])
                {
                    continue;
                }
                ambientOccluded += contact[offset] + 5 < open[offset] ? 1 : 0;
                distantOccluded += separated[offset] + 5 < open[offset] ? 1 : 0;
            }
        }
        std::cout << "Ambient occlusion plane pixels: contact " << ambientOccluded
            << ", separated " << distantOccluded << '\n';
        Require(distantOccluded == 0 && ambientOccluded > 20,
            "Contact occlusion was missing or extended beyond its world-space radius.");

        const auto originalSettings = engine.GetRenderSettings();
        if (supportsRays)
        {
            // Use a wider radius so distance-dependent softening is visible at the test resolution.
            auto penumbraSettings = originalSettings;
            penumbraSettings.RayShadowAngularRadiusDegrees = 2.0f;
            engine.SetRenderSettings(penumbraSettings);
            for (const auto tabOffset : {4, 115})
            {
                box.SetActive(false);
                const auto litPixels =
                    TickWorkspace(engine, kWidth, kHeight, kDeltaTime, Click(MouseButton::Left, kViewLeft + tabOffset, 14));
                const std::vector<uint8_t> lit(litPixels.begin(), litPixels.end());
                box.SetActive(true);

                const auto viewName = tabOffset == 4 ? "Game View" : "Scene View";
                const auto measureShadow = [&](float boxHeight)
                {
                    boxPosition[1] = boxHeight;
                    const auto shadedPixels = TickWorkspace(engine, kWidth, kHeight, kDeltaTime);
                    const std::vector<uint8_t> shaded(shadedPixels.begin(), shadedPixels.end());
                    receiver->SetActive(false);
                    const auto withoutReceiver = TickWorkspace(engine, kWidth, kHeight, kDeltaTime);

                    constexpr int kAmbientRed = 118;
                    int occluded = 0;
                    int penumbra = 0;
                    for (int32_t y = 60; y < static_cast<int32_t>(kHeight); ++y)
                    {
                        for (int32_t x = kViewLeft; x < kRightHandle; ++x)
                        {
                            const auto offset = (static_cast<std::size_t>(y) * kWidth + x) * 4;
                            if (lit[offset] <= 175 || withoutReceiver[offset] > withoutReceiver[offset + 2])
                            {
                                continue;
                            }

                            occluded += shaded[offset] <= kAmbientRed + 2 ? 1 : 0;
                            penumbra += shaded[offset] > kAmbientRed + 12 && shaded[offset] < lit[offset] - 12 ? 1 : 0;
                        }
                    }
                    receiver->SetActive(true);
                    Require(occluded > 60, "The Box did not cast a visible shadow onto the Plane.");

                    // Normalize the transition area by a length proportional to the projected shadow's perimeter.
                    return static_cast<float>(penumbra) / std::sqrt(static_cast<float>(occluded + penumbra));
                };

                const auto contactEdgeWidth = measureShadow(0.5f);
                const auto liftedEdgeWidth = measureShadow(2.3f);
                std::cout << viewName << " shadow penumbra metric: contact " << contactEdgeWidth
                    << ", lifted " << liftedEdgeWidth << '\n';
                Require(liftedEdgeWidth > contactEdgeWidth * 1.5f + 0.25f, tabOffset == 4
                    ? "Lifting the Box did not widen the penumbra in Game View."
                    : "Lifting the Box did not widen the penumbra in Scene View.");
            }
            engine.SetRenderSettings(originalSettings);
        }
        else
        {
            (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
                Click(MouseButton::Left, kViewLeft + 115, 14));
        }

        // Switch independent effect implementations on the same renderer and attachments.
        auto disabledSettings = originalSettings;
        disabledSettings.Shadows = ShadowMethod::None;
        disabledSettings.AmbientOcclusion = AmbientOcclusionMethod::None;
        disabledSettings.Reflections = ReflectionMethod::None;
        auto settings = disabledSettings;
        engine.SetRenderSettings(settings);
        boxPosition[1] = 0.5f;
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, Click(MouseButton::Left, kViewLeft + 4, 14));
        const auto disabled = TickWorkspace(engine, kWidth, kHeight, kDeltaTime);
        const std::vector<uint8_t> baseline(disabled.begin(), disabled.end());
        const auto darkerPixels = [&](std::span<const uint8_t> image, std::span<const uint8_t> reference)
        {
            int count = 0;
            for (int32_t y = kMiddleY; y < static_cast<int32_t>(kHeight); ++y)
            {
                for (int32_t x = kViewLeft; x < kRightHandle; ++x)
                {
                    const auto offset = (static_cast<std::size_t>(y) * kWidth + x) * 4;
                    count += image[offset] + 5 < reference[offset] ? 1 : 0;
                }
            }
            return count;
        };
        settings.Shadows = ShadowMethod::ShadowMap;
        engine.SetRenderSettings(settings);
        const auto mapped = TickWorkspace(engine, kWidth, kHeight, kDeltaTime);
        Require(darkerPixels(mapped, baseline) > 30, "Shadow Map did not shadow the receiver with AO and reflections disabled.");

        const auto playerCamera = camera.GetComponent<CameraComponent>();
        const auto caster = box.GetComponent<StaticMeshComponent>();
        const auto beforeCameraChecks = settings;
        settings.SmaaEnabled = false;
        settings.Bloom.Enabled = false;
        for (const auto method : {ShadowMethod::ShadowMap, ShadowMethod::RayTraced8})
        {
            if (method == ShadowMethod::RayTraced8 && !supportsRays)
            {
                continue;
            }
            const auto renderCaster = [&](MeshViewVisibility visibility, ShadowMethod shadow)
            {
                caster->SetViewVisibility(playerCamera, visibility);
                settings.Shadows = shadow;
                engine.SetRenderSettings(settings);
                const auto pixels = TickWorkspace(engine, kWidth, kHeight, kDeltaTime);
                return std::vector<uint8_t>(pixels.begin(), pixels.end());
            };
            const auto hiddenLit = renderCaster(MeshViewVisibility::HiddenInCamera, ShadowMethod::None);
            const auto hiddenShadow = renderCaster(MeshViewVisibility::HiddenInCamera, method);
            const auto onlyLit = renderCaster(MeshViewVisibility::OnlyInCamera, ShadowMethod::None);
            const auto onlyShadow = renderCaster(MeshViewVisibility::OnlyInCamera, method);
            box.SetActive(false);
            const auto worldShadow = renderCaster(MeshViewVisibility::Default, method);
            box.SetActive(true);
            int shadowedReceiver = 0;
            int cameraOnlyReceiver = 0;
            for (int32_t y = kMiddleY; y < static_cast<int32_t>(kHeight); ++y)
            {
                for (int32_t x = kViewLeft; x < kRightHandle; ++x)
                {
                    const auto offset = (static_cast<std::size_t>(y) * kWidth + x) * 4;
                    if (onlyLit[offset] != hiddenLit[offset] || onlyLit[offset + 1] != hiddenLit[offset + 1] ||
                        onlyLit[offset + 2] != hiddenLit[offset + 2] || hiddenShadow[offset] + 5 >= worldShadow[offset])
                    {
                        continue;
                    }
                    // Restrict the comparison to the receiver touched by the caster's world shadow.
                    // The camera-only mesh itself can receive lighting and shadow.
                    ++shadowedReceiver;
                    cameraOnlyReceiver += onlyShadow[offset] + 5 < worldShadow[offset] ? 1 : 0;
                }
            }
            std::cout << "Camera filter shadow method " << static_cast<int>(method)
                << ": world " << shadowedReceiver << ", camera only " << cameraOnlyReceiver << '\n';
            Require(shadowedReceiver > 30, "A view-hidden mesh lost its world shadow.");
            Require(cameraOnlyReceiver == 0, "A camera-only mesh cast a world shadow.");
        }
        settings = beforeCameraChecks;
        caster->SetViewVisibility(nullptr, MeshViewVisibility::Default);
        light.SetActive(false);
        settings.Shadows = ShadowMethod::None;
        engine.SetRenderSettings(settings);
        const auto ambientOnly = TickWorkspace(engine, kWidth, kHeight, kDeltaTime);
        const std::vector<uint8_t> ambientBaseline(ambientOnly.begin(), ambientOnly.end());
        settings.AmbientOcclusion = AmbientOcclusionMethod::Ssao;
        engine.SetRenderSettings(settings);
        const auto ssao = TickWorkspace(engine, kWidth, kHeight, kDeltaTime);
        std::cout << "SSAO darkened pixels: " << darkerPixels(ssao, ambientBaseline) << '\n';
        Require(darkerPixels(ssao, ambientBaseline) > 10, "SSAO did not darken visible contact geometry independently of shadows.");
        light.SetActive(true);
        // Mixed raster/ray slots exercise per-effect graphics/dispatch selection and quality changes.
        for (const auto quality : {2, 4, 3})
        {
            settings.Shadows = static_cast<ShadowMethod>(quality);
            settings.AmbientOcclusion = static_cast<AmbientOcclusionMethod>(quality);
            settings.Reflections = quality == 2 ? ReflectionMethod::Ssr : ReflectionMethod::RayTraced;
            engine.SetRenderSettings(settings);
            (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime);
        }
        settings.Shadows = ShadowMethod::ShadowMap;
        engine.SetRenderSettings(settings);
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime);
        settings = disabledSettings;
        engine.SetRenderSettings(settings);
        const auto disabledAgain = TickWorkspace(engine, kWidth, kHeight, kDeltaTime);
        Require(darkerPixels(disabledAgain, baseline) == 0, "Disabling effects retained stale visibility from earlier frames.");
        engine.SetRenderSettings(originalSettings);
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, MainMenuAction(3, 6));
        const auto aaOffPixels = TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
            Click(MouseButton::Left, kRightHandle + 24, 75 + 14 * 22));
        const std::vector<uint8_t> aaOff(aaOffPixels.begin(), aaOffPixels.end());
        engine.GetGpuProfiler()->SetEnabled(true);
        const auto aaOn = TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
            Click(MouseButton::Left, kRightHandle + 24, 75 + 15 * 22));
        Require(engine.GetRenderSettings().SmaaEnabled, "Rendering Settings did not enable SMAA.");
        int smoothedPixels = 0;
        for (int32_t y = 150; y < static_cast<int32_t>(kHeight) - 20; ++y)
        {
            for (int32_t x = kViewLeft + 5; x < kRightHandle - 5; ++x)
            {
                const auto offset = (static_cast<std::size_t>(y) * kWidth + x) * 4;
                smoothedPixels += std::abs(aaOn[offset] - aaOff[offset]) > 2 ? 1 : 0;
            }
        }
        std::cout << "SMAA changed scene pixels: " << smoothedPixels << '\n';
        Require(smoothedPixels > 30 && smoothedPixels < (kRightHandle - kViewLeft) * kHeight / 4,
            "SMAA did not limit smoothing to scene edges.");
        for (int32_t y = 150; y < static_cast<int32_t>(kHeight) - 20; ++y)
        {
            const auto first = static_cast<std::size_t>(y) * kWidth * 4;
            Require(std::equal(aaOn.begin() + first, aaOn.begin() + first + kViewLeft * 4, aaOff.begin() + first),
                "Scene anti-aliasing changed Slate outside the viewport.");
        }
        const auto aaTimings = engine.GetGpuProfiler()->Read();
        Require(!aaTimings.IsSupported ||
            (aaTimings.Milliseconds[GpuPassIndex(RhiGpuPass::ToneMapping)].has_value() &&
                aaTimings.Milliseconds[GpuPassIndex(RhiGpuPass::AntiAliasing)].has_value()),
            "Tone mapping and SMAA must report separate GPU timings.");
        (void)TickWorkspace(engine, kWidth - 64, kHeight - 32, kDeltaTime);
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime);
        engine.GetGpuProfiler()->SetEnabled(false);
        const auto restored = TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
            Click(MouseButton::Left, kRightHandle + 24, 75 + 14 * 22));
        Require(!engine.GetRenderSettings().SmaaEnabled, "Rendering Settings did not disable SMAA.");
        for (int32_t y = 150; y < static_cast<int32_t>(kHeight) - 20; ++y)
        {
            const auto first = (static_cast<std::size_t>(y) * kWidth + kViewLeft + 5) * 4;
            const auto last = (static_cast<std::size_t>(y) * kWidth + kRightHandle - 5) * 4;
            Require(std::equal(restored.begin() + first, restored.begin() + last, aaOff.begin() + first),
                "Disabling SMAA did not restore the original scene output.");
        }
        engine.GetGpuProfiler()->SetEnabled(true);
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
            Click(MouseButton::Left, kRightHandle + 24, 75 + 5 * 22));
        Require(engine.GetRenderSettings().Shadows == ShadowMethod::Adaptive16 &&
            engine.GetRenderSettings().AmbientOcclusion == originalSettings.AmbientOcclusion,
            "Rendering Settings did not independently select Adaptive x16 shadows.");
        const auto adaptiveTimings = engine.GetGpuProfiler()->Read();
        Require(!adaptiveTimings.Milliseconds[GpuPassIndex(RhiGpuPass::ShadowRefinement)] ||
            adaptiveTimings.Milliseconds[GpuPassIndex(RhiGpuPass::Shadow)].has_value(),
            "Shadow refinement ran without its half-resolution input.");
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
            Click(MouseButton::Left, kRightHandle + 24, 75));
        Require(engine.GetRenderSettings().Shadows == ShadowMethod::None &&
            engine.GetRenderSettings().AmbientOcclusion == originalSettings.AmbientOcclusion,
            "Rendering Settings did not independently apply the clicked shadow option.");
        Require(!engine.GetGpuProfiler()->Read().Milliseconds[GpuPassIndex(RhiGpuPass::ShadowRefinement)],
            "Turning off shadows reported stale refinement timings.");
        engine.GetGpuProfiler()->SetEnabled(false);
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
            Click(MouseButton::Left, kRightHandle + 24, 75 + 16 * 22));
        Require(engine.GetRenderSettings().RayShadowAngularRadiusDegrees == 0.25f &&
            engine.GetRenderSettings().Shadows == ShadowMethod::None && !engine.GetRenderSettings().SmaaEnabled,
            "Decreasing the ray shadow radius changed the wrong settings.");
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
            Click(MouseButton::Left, kRightHandle + 24, 75 + 17 * 22));
        Require(engine.GetRenderSettings().RayShadowAngularRadiusDegrees == 0.5f,
            "Increasing the ray shadow radius did not restore the default.");
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
            Click(MouseButton::Left, kRightHandle + 24, 75 + 18 * 22));
        Require(engine.GetRenderSettings().Transparency == TransparencyMethod::Rasterized,
            "Rendering Settings did not select rasterized transparency.");
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
            Click(MouseButton::Left, kRightHandle + 24, 75 + 19 * 22));
        Require(engine.GetRenderSettings().Transparency == TransparencyMethod::RayTraced,
            "Rendering Settings did not select ray-traced transparency.");
#if LIBE_WITH_TOON_RENDERING
        constexpr auto kOutlineSettingsHeight = kHeight + 100;
        (void)TickWorkspace(engine, kWidth, kOutlineSettingsHeight, kDeltaTime,
            Click(MouseButton::Left, kRightHandle + 24, 75 + 21 * 22));
        Require(engine.GetRenderSettings().ToonOutline.Method == ToonOutlineMethod::Legacy,
            "Rendering Settings did not select the legacy Toon outline.");
        std::vector<PlatformEvent> outlineSettings;
        AppendClick(outlineSettings, MouseButton::Left, kRightHandle + 24, 75 + 22 * 22);
        AppendClick(outlineSettings, MouseButton::Left, kRightHandle + 24, 75 + 23 * 22);
        AppendClick(outlineSettings, MouseButton::Left, kRightHandle + 24, 75 + 26 * 22);
        AppendClick(outlineSettings, MouseButton::Left, kRightHandle + 24, 75 + 27 * 22);
        (void)TickWorkspace(engine, kWidth, kOutlineSettingsHeight, kDeltaTime, outlineSettings);
        const auto outline = engine.GetRenderSettings().ToonOutline;
        Require(outline.Method == ToonOutlineMethod::GBuffer &&
            outline.WidthMode == ToonOutlineWidthMode::Fixed &&
            outline.WidthHalfPixels == originalSettings.ToonOutline.WidthHalfPixels + 1 &&
            outline.ColorSrgb == 0x000000u,
            "Rendering Settings did not apply the G-buffer outline mode, width and color independently.");
        (void)TickWorkspace(engine, kWidth, kOutlineSettingsHeight, kDeltaTime,
            Click(MouseButton::Left, kRightHandle + 24, 75 + 24 * 22));
        Require(engine.GetRenderSettings().ToonOutline.WidthMode == ToonOutlineWidthMode::ScreenSize,
            "Rendering Settings did not restore screen-size Toon outline scaling.");
#endif
        constexpr int kAbsentOutlineRows = LIBE_WITH_TOON_RENDERING ? 0 : 11;
        constexpr auto kExposureSettingsHeight = kHeight + 410;
        (void)TickWorkspace(engine, kWidth, kExposureSettingsHeight, kDeltaTime,
            Click(MouseButton::Left, kRightHandle + 24, 75 + (34 - kAbsentOutlineRows) * 22));
        Require(engine.GetRenderSettings().ToneMapping.Exposure == ExposureMode::Automatic,
            "Rendering Settings did not enable auto exposure.");
        Require(engine.GetRenderSettings().LensFlare.Enabled && engine.GetRenderSettings().LensFlare.Intensity == 1.0f,
            "Lens flare should start enabled at its default intensity.");
        std::vector<PlatformEvent> adjustLensFlare;
        AppendClick(adjustLensFlare, MouseButton::Left, kRightHandle + 24, 75 + (35 - kAbsentOutlineRows) * 22);
        AppendClick(adjustLensFlare, MouseButton::Left, kRightHandle + 24, 75 + (37 - kAbsentOutlineRows) * 22);
        AppendClick(adjustLensFlare, MouseButton::Left, kRightHandle + 24, 75 + (38 - kAbsentOutlineRows) * 22);
        AppendClick(adjustLensFlare, MouseButton::Left, kRightHandle + 24, 75 + (40 - kAbsentOutlineRows) * 22);
        (void)TickWorkspace(engine, kWidth, kExposureSettingsHeight, kDeltaTime, adjustLensFlare);
        Require(!engine.GetRenderSettings().LensFlare.Enabled &&
            std::abs(engine.GetRenderSettings().LensFlare.Intensity - 1.1f) < 0.001f,
            "Rendering Settings did not toggle and adjust lens flare while using auto exposure.");
        Require(engine.GetRenderSettings().Bloom.Enabled &&
            std::abs(engine.GetRenderSettings().Bloom.Intensity - 0.4f) < 0.001f,
            "Rendering Settings did not enable Bloom and increase its intensity.");
        std::vector<PlatformEvent> restoreExposure;
        AppendClick(restoreExposure, MouseButton::Left, kRightHandle + 24, 75 + (33 - kAbsentOutlineRows) * 22);
        AppendClick(restoreExposure, MouseButton::Left, kRightHandle + 24, 75 + (37 - kAbsentOutlineRows) * 22);
        AppendClick(restoreExposure, MouseButton::Left, kRightHandle + 24, 75 + (38 - kAbsentOutlineRows) * 22);
        AppendClick(restoreExposure, MouseButton::Left, kRightHandle + 24, 75 + (40 - kAbsentOutlineRows) * 22);
        AppendClick(restoreExposure, MouseButton::Left, kRightHandle + 24, 75 + (41 - kAbsentOutlineRows) * 22);
        AppendClick(restoreExposure, MouseButton::Middle, kRightHandle + 140, 14);
        (void)TickWorkspace(engine, kWidth, kExposureSettingsHeight, kDeltaTime, restoreExposure);
        Require(engine.GetRenderSettings().ToneMapping.Exposure == ExposureMode::Manual,
            "Rendering Settings did not restore manual exposure.");
        Require(engine.GetRenderSettings().LensFlare.Enabled &&
            std::abs(engine.GetRenderSettings().LensFlare.Intensity - 1.0f) < 0.001f,
            "Rendering Settings did not restore lens flare while using manual exposure.");
        Require(!engine.GetRenderSettings().Bloom.Enabled &&
            std::abs(engine.GetRenderSettings().Bloom.Intensity - 0.3f) < 0.001f,
            "Rendering Settings did not disable Bloom and decrease its intensity.");
        engine.SetRenderSettings(originalSettings);

        // Dock Scene View next to Game View to exercise two G-buffer viewports sharing one shadow source.
        const auto dock = Drag(MouseButton::Left, kViewLeft + 115, 14, -95, kMiddleY - 14);
        const auto docked = TickWorkspace(engine, kWidth, kHeight, kDeltaTime, dock);
        constexpr auto kDockMiddle = (kViewLeft + kRightHandle) / 2;
        const auto countPlanePixels = [&](int32_t left, int32_t right)
        {
            int pixels = 0;
            for (int32_t y = kMiddleY + 30; y < kMiddleY + 100; ++y)
            {
                for (int32_t x = left; x < right; ++x)
                {
                    const auto offset = (static_cast<std::size_t>(y) * kWidth + x) * 4;
                    pixels += docked[offset] > docked[offset + 1] + 30 &&
                        docked[offset + 1] > docked[offset + 2] + 20 ? 1 : 0;
                }
            }
            return pixels;
        };
        Require(countPlanePixels(kViewLeft + 10, kDockMiddle - 10) > 300 &&
            countPlanePixels(kDockMiddle + 10, kRightHandle - 10) > 300,
            "Side-by-side scene and game cameras did not both render the shadow receiver.");
        const auto redock = Drag(MouseButton::Left, kViewLeft + 15, 14, kRightHandle - kViewLeft - 35, 0);
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, redock);

        // A lone distant receiver must not occlude itself when device-depth
        // quantization exceeds the close-range ray-origin offset.
        box.SetActive(false);
        receiver->GetTransform().Scale = Vector3f(800.0f, 1.0f, 800.0f);
        camera.GetTransform().Position = Vector3f(0.0f, 80.0f, 160.0f);
        camera.GetTransform().Rotation = Quaternionf::FromAxisAngle(Vector3f(1.0f, 0.0f, 0.0f), -0.45f);
        settings = disabledSettings;
        engine.SetRenderSettings(settings);
        const auto distantOpen = TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
            Click(MouseButton::Left, kViewLeft + 4, 14));
        const std::vector<uint8_t> distantBaseline(distantOpen.begin(), distantOpen.end());
        settings.Shadows = ShadowMethod::RayTraced16Upscaled;
        settings.AmbientOcclusion = AmbientOcclusionMethod::RayTraced16Upscaled;
        engine.SetRenderSettings(settings);
        const auto distantShaded = TickWorkspace(engine, kWidth, kHeight, kDeltaTime);
        const auto selfOccluded = darkerPixels(distantShaded, distantBaseline);
        std::cout << "Distant receiver self-occluded pixels: " << selfOccluded << '\n';
        Require(selfOccluded == 0, "Distant receiver incorrectly shadowed or occluded itself.");
        engine.SetRenderSettings(originalSettings);
        box.SetActive(true);

        scene.DestroyActor(receiver);
        camera.GetTransform() = originalCamera;
        box.GetTransform() = originalBox;
        light.GetTransform() = originalLight;
    }

    void VerifyReflections(Engine& engine, Scene& scene, Actor& camera, Actor& box, Actor& light)
    {
        const auto gpuWindow = MakeShared<GpuProfilerWindow>(engine.GetGpuProfiler());
        Require(!engine.GetGpuProfiler()->IsEnabled(), "GPU queries should be disabled while the profiler is closed.");
        gpuWindow->OnOpen();
        const auto originalCamera = camera.GetTransform();
        const auto originalBox = box.GetTransform();
        const auto playerCamera = camera.GetComponent<CameraComponent>();
        auto& optics = playerCamera->GetCamera();
        const auto originalOptics = optics;
        auto mesh = box.GetComponent<StaticMeshComponent>();
        const auto originalMaterial = mesh->GetMaterial();
        const auto executable = PlatformProcess::GetExecutablePath().parent_path();
        AssetRegistry assets(
        {
            executable / "Assets",
        }, executable / "Shaders");
        Require(assets.Refresh().empty(), "Could not index the deployed reflection materials.");

        constexpr auto kPolishedMetal = "339ec923-f8ad-4b7a-a747-82167d867986";
        const auto floorMaterial = assets.LoadMaterial(kPolishedMetal);
        const auto reflectance = floorMaterial->GetReflectance();
        Require(std::abs(reflectance.Roughness - 0.08f) < 1e-6f && reflectance.Metallic == 1.0f,
            "Polished Metal did not load its authored reflectance.");
        SurfacePropertyValues values
        {
            std::array{0.62f, 0.88f, 0.77f, 1.0f},
            std::array{0.8f, 0.0f, 0.0f, 0.0f},
        };
        // A top-left-origin TGA supplies the magenta. The material's tint alone is nearly white.
        constexpr std::array<uint8_t, 30> texture
        {
            0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 2, 0, 24, 0x20,
            255, 8, 255, 225, 25, 255,
            245, 12, 255, 255, 35, 250,
        };
        mesh->SetMaterial(MakeShared<Material>("3b703580-6d11-448d-be89-8af5a09cfe69", String(u"Reflection source"),
            assets.LoadShader("d9805022-4f22-4dd6-b52e-ef11a7a33d74"), values, SurfaceReflectance(), std::nullopt,
            std::make_shared<ColorTexture>(ColorTexture
            {
                .Guid = {},
                .Pixels = Image::Decode(std::as_bytes(std::span(texture))),
            })));

        const auto plane = scene.CreateActor();
        plane->GetTransform().Scale = Vector3f(16.0f, 1.0f, 16.0f);
        const auto floor = plane->AddComponent<StaticMeshComponent>();
        floor->SetMesh(assets.LoadStaticMesh("4eefa7e1-241d-4041-9933-1c2694855894"));
        floor->SetMaterial(floorMaterial);
        camera.GetTransform().Position = Vector3f(0.0f, 1.6f, 5.0f);
        camera.GetTransform().Rotation = Quaternionf::FromAxisAngle(Vector3f(1.0f, 0.0f, 0.0f), -0.37f);
        optics.VerticalFovRadians = 0.85f;
        box.GetTransform().Rotation = Quaternionf();
        box.GetTransform().Position = Vector3f(0.0f, 1.0f, 0.0f);
        box.GetTransform().Scale = Vector3f(0.44f);
        light.SetActive(false);

        const auto countMagenta = [](std::span<const uint8_t> pixels, int firstY, int endY)
        {
            int count = 0;
            for (auto y = firstY; y < endY; ++y)
            {
                for (auto x = kViewLeft + 16; x < kRightHandle - 16; ++x)
                {
                    const auto offset = (static_cast<std::size_t>(y + kToolbarHeight) * kWidth + x) * 4;
                    count += pixels[offset] > pixels[offset + 1] + 55 &&
                        pixels[offset + 2] > pixels[offset + 1] + 45 ? 1 : 0;
                }
            }
            return count;
        };

        constexpr auto kHeightWithToolbar = kHeight + kToolbarHeight;
        const auto rasterSurface = engine.TickOffscreen(kWidth, kHeightWithToolbar, kDeltaTime);
        Require(countMagenta(rasterSurface, 45, kMiddleY) > 64,
            "Rasterized surface did not combine the authored material and base-color texture.");
        const auto originalSettings = engine.GetRenderSettings();
        auto screenSettings = originalSettings;
        screenSettings.Reflections = ReflectionMethod::Ssr;
        engine.SetRenderSettings(screenSettings);
        const auto screenReflection = engine.TickOffscreen(kWidth, kHeightWithToolbar, kDeltaTime);
        std::cout << "SSR visible reflection pixels: " << countMagenta(screenReflection, kMiddleY + 35, kHeight) << '\n';
        Require(countMagenta(screenReflection, kMiddleY + 35, kHeight) > 32,
            "SSR did not reflect a visible authored surface from the G-buffer.");
        mesh->SetViewVisibility(playerCamera, MeshViewVisibility::OnlyInCamera);
        const auto cameraOnlyScreen = engine.TickOffscreen(kWidth, kHeightWithToolbar, kDeltaTime);
        Require(countMagenta(cameraOnlyScreen, 45, kMiddleY) > 64 &&
            countMagenta(cameraOnlyScreen, kMiddleY + 35, kHeight) == 0,
            "SSR reflected a camera-only source or its direct material color changed.");
        mesh->SetViewVisibility(nullptr, MeshViewVisibility::Default);
        screenSettings.Reflections = ReflectionMethod::None;
        engine.SetRenderSettings(screenSettings);
        const auto noReflection = engine.TickOffscreen(kWidth, kHeightWithToolbar, kDeltaTime);
        Require(countMagenta(noReflection, kMiddleY + 35, kHeight) == 0,
            "No Reflection retained reflected scene color.");
        engine.SetRenderSettings(originalSettings);
        mesh->SetViewVisibility(playerCamera, MeshViewVisibility::HiddenInCamera);
        const auto viewHidden = engine.TickOffscreen(kWidth, kHeightWithToolbar, kDeltaTime);
        mesh->SetViewVisibility(playerCamera, MeshViewVisibility::OnlyInCamera);
        const auto cameraOnlyRay = engine.TickOffscreen(kWidth, kHeightWithToolbar, kDeltaTime);
        mesh->SetViewVisibility(nullptr, MeshViewVisibility::Default);
        box.GetTransform().Position[1] = 2.22f;
        const auto rayHidden = engine.TickOffscreen(kWidth, kHeightWithToolbar, kDeltaTime);
        floor->SetMaterial(assets.LoadMaterial("17e8709e-d8ce-4fa0-9eb9-57dec7ea05ca"));
        const auto matte = engine.TickOffscreen(kWidth, kHeightWithToolbar, kDeltaTime);

        RhiDevice probe;
        probe.Initialize();
        const auto& deviceInfo = probe.GetInfo();
        const bool supportsRays = deviceInfo.SupportsRayQuery || deviceInfo.SupportsRayDispatch;
        const auto rayHit = countMagenta(rayHidden, kMiddleY + 35, kHeight);
        Require(countMagenta(viewHidden, 45, kMiddleY) == 0 &&
            (supportsRays ? countMagenta(viewHidden, kMiddleY + 35, kHeight) > 32 :
                countMagenta(viewHidden, kMiddleY + 35, kHeight) == 0) &&
            countMagenta(cameraOnlyRay, 45, kMiddleY) > 64 &&
            countMagenta(cameraOnlyRay, kMiddleY + 35, kHeight) == 0,
            "Camera visibility did not separate direct color from the world's reflection targets.");
        std::cout << "Offscreen reflection pixels: " << rayHit << ", ray query " << deviceInfo.SupportsRayQuery
            << ", ray dispatch " << deviceInfo.SupportsRayDispatch << '\n';
        Require(countMagenta(rayHidden, 45, kMiddleY) == 0 &&
            countMagenta(matte, kMiddleY + 35, kHeight) == 0 && (supportsRays ? rayHit > 64 : rayHit == 0),
            "The offscreen ray hit did not retain the source texture color, or a matte surface reflected it.");

        const auto timings = engine.GetGpuProfiler()->Read();
        Require(timings.SampleNumber > 0, "The renderer did not publish completed GPU timings.");
        std::cout << "GPU timestamps supported: " << timings.IsSupported << '\n';
        const auto totalGpu = timings.Milliseconds[GpuPassIndex(RhiGpuPass::Total)];
        Require(!timings.IsSupported || (totalGpu && std::isfinite(*totalGpu) && *totalGpu >= 0),
            "The renderer did not measure the whole GPU submission.");
        if (timings.IsSupported)
        {
            for (std::size_t index = 0; index < kGpuPassCount; ++index)
            {
                // Geometry and ray-scene work depends on cache residency. The deformation probe checks it.
                if (index >= GpuPassIndex(RhiGpuPass::Deformation) && index <= GpuPassIndex(RhiGpuPass::RaySurfaceCopy))
                {
                    continue;
                }
                if (index == GpuPassIndex(RhiGpuPass::Transparency))
                {
                    Require(!timings.Milliseconds[index], "An opaque-only frame reported transparency work.");
                    continue;
                }
                if (index == GpuPassIndex(RhiGpuPass::ShadowRefinement) &&
                    !(PLATFORM_WINDOWS && deviceInfo.SupportsRayQuery))
                {
                    Require(!timings.Milliseconds[index], "A backend without adaptive refinement reported its timing.");
                    continue;
                }
                if (index == GpuPassIndex(RhiGpuPass::AntiAliasing))
                {
                    if (!engine.GetRenderSettings().SmaaEnabled)
                    {
                        Require(!timings.Milliseconds[index], "Disabled SMAA reported stale GPU timing.");
                        continue;
                    }
                }
                Require(timings.Milliseconds[index] && std::isfinite(*timings.Milliseconds[index]) &&
                    *timings.Milliseconds[index] >= 0, "Missing or invalid GPU pass timing.");
                std::cout << "GPU pass " << index << ": " << *timings.Milliseconds[index] << " ms\n";
            }
        }
        gpuWindow->OnClose();
        Require(!engine.GetGpuProfiler()->IsEnabled(), "Closing the profiler should disable GPU queries.");

        scene.DestroyActor(plane);
        mesh->SetMaterial(originalMaterial);
        box.GetTransform() = originalBox;
        camera.GetTransform() = originalCamera;
        optics = originalOptics;
        light.SetActive(true);
    }

    void VerifyInspector(Engine& engine, Actor& camera, Actor& box)
    {
        auto rename = EditName(U"inspection camera", Key::Enter);
        const auto select = Click(MouseButton::Left, 36, 68);
        rename.insert(rename.begin(), select.begin(), select.end());
        Capture(engine, "actor-renamed", rename);
        const auto name = camera.GetName();
        Require(name != String(u"Main Camera"), "The actor rename was not committed.");

        const auto checkboxX = kRightHandle + kHandleWidth + 20;
        constexpr int32_t kFovRowY = 248;
        const auto optics = camera.GetComponent<CameraComponent>();
        const auto originalFov = optics->GetCamera().VerticalFovRadians;
        const std::array<PlatformEvent, 2> previewFov
        {
            Button(MouseButton::Left, true, checkboxX, kFovRowY),
            MouseMoveEvent
            {
                .X = checkboxX + 20,
                .Y = kFovRowY,
            },
        };
        TickWorkspace(engine, kWidth, kHeight, kDeltaTime, previewFov);
        const auto preview = optics->GetCamera().VerticalFovRadians;
        Require(std::abs((preview - originalFov) - std::numbers::pi_v<float> / 36.0f) < 0.00001f,
            "The camera FOV did not use the custom angle drag sensitivity.");

        const std::array<PlatformEvent, 2> cancelFov
        {
            KeyEvent
            {
                .KeyCode = Key::Escape,
                .IsDown = true,
            },
            Button(MouseButton::Left, false, checkboxX + 20, kFovRowY),
        };
        TickWorkspace(engine, kWidth, kHeight, kDeltaTime, cancelFov);
        Require(std::abs(optics->GetCamera().VerticalFovRadians - originalFov) < 0.00001f,
            "Cancelling the FOV edit did not restore the original value.");

        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, previewFov);
        const std::array<PlatformEvent, 1> releaseFov
        {
            Button(MouseButton::Left, false, checkboxX + 20, kFovRowY),
        };
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, releaseFov);
        Require(std::abs(optics->GetCamera().VerticalFovRadians - preview) < 0.00001f,
            "Releasing a numeric drag reverted its value.");

        const auto originalNear = optics->GetCamera().NearPlane;
        optics->GetCamera().NearPlane = originalNear * 2.0f;
        ReplayEdit(engine, Key::Z);
        Require(optics->GetCamera().VerticalFovRadians == originalFov &&
            optics->GetCamera().NearPlane == originalNear * 2.0f, "Undo overwrote an unrelated nested camera field.");
        ReplayEdit(engine, Key::Y);
        Require(optics->GetCamera().VerticalFovRadians == preview &&
            optics->GetCamera().NearPlane == originalNear * 2.0f, "Redo overwrote an unrelated nested camera field.");
        optics->GetCamera().NearPlane = originalNear;

        std::vector<PlatformEvent> editFov;
        AppendClick(editFov, MouseButton::Left, kWidth - 30, kFovRowY);
        editFov.emplace_back(KeyEvent
        {
            .KeyCode = Key::A,
            .IsDown = true,
            .HasShortcutModifier = true,
        });
        for (const auto character : U"60.5")
        {
            if (character)
            {
                editFov.emplace_back(TextInputEvent
                {
                    character,
                });
            }
        }
        for (const auto key : {Key::Home, Key::Right, Key::Delete})
        {
            editFov.emplace_back(KeyEvent
            {
                .KeyCode = key,
                .IsDown = true,
            });
        }
        editFov.emplace_back(TextInputEvent
        {
            U'5',
        });
        AppendClick(editFov, MouseButton::Left, checkboxX, 400);
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, editFov);
        Require(std::abs(optics->GetCamera().VerticalFovRadians - 65.5f * std::numbers::pi_v<float> / 180.0f) < 0.00001f,
            "Numeric caret editing or click-away commit failed.");
        optics->GetCamera().VerticalFovRadians = originalFov;

        // Add a second Camera through Properties, then remove that exact instance.
        constexpr auto kCameraMenuRow = LIBE_TEST_PIE_PHYSICS ? 1 : 0;
        // The Windows fixture also contributes LiveComponent from its reloadable DLL.
        constexpr auto kZoneMenuRow = (LIBE_TEST_PIE_PHYSICS ? 8 : 6) + PLATFORM_WINDOWS;
        std::vector<PlatformEvent> addCamera;
        AppendClick(addCamera, MouseButton::Left, checkboxX, 330);
        AppendClick(addCamera, MouseButton::Left, checkboxX + 10, 345 + kCameraMenuRow * 22);
        TickWorkspace(engine, kWidth, kHeight, kDeltaTime, addCamera);
        Require(camera.GetComponentCount() == 2, "Add Component did not attach a second camera.");
        SharedPtr<Component> added;
        camera.ForEachComponent([&](Component& component)
        {
            if (&component != optics.Get())
            {
                added = component.AsRef().AsPtr();
            }
        });
        Require(dynamic_pointer_cast<CameraComponent>(added) != nullptr, "The component chooser attached the wrong type.");

        std::vector<PlatformEvent> removeCamera;
        const auto sectionMenuX = static_cast<int32_t>(kWidth) - 20;
        AppendClick(removeCamera, MouseButton::Left, sectionMenuX, 332);
        AppendClick(removeCamera, MouseButton::Left, sectionMenuX - 20, 347);
        TickWorkspace(engine, kWidth, kHeight, kDeltaTime, removeCamera);
        Require(!added && camera.GetComponentCount() == 1 && camera.ContainsComponent(optics),
            "Remove Component did not invalidate only the selected duplicate.");
        ReplayEdit(engine, Key::Z);
        SharedPtr<Component> restoredCamera;
        camera.ForEachComponent([&](Component& component)
        {
            restoredCamera = component.AsRef();
        }, Actor::ComponentOrder::Attachment);
        Require(camera.GetComponentCount() == 2 && restoredCamera && restoredCamera != optics,
            "Undo Remove Component did not restore the duplicate after the original camera.");
        ReplayEdit(engine, Key::Z);
        Require(!restoredCamera && camera.ContainsComponent(optics) && camera.GetComponentCount() == 1,
            "Undo Add Component did not remove the restored duplicate.");

        std::vector<PlatformEvent> addZone;
        AppendClick(addZone, MouseButton::Left, checkboxX, 330);
        AppendClick(addZone, MouseButton::Left, checkboxX + 10, 345 + kZoneMenuRow * 22);
        TickWorkspace(engine, kWidth, kHeight, kDeltaTime, addZone);
        Require(camera.GetComponentCount() == 2, "Add Component did not discover the game module's component.");
        camera.ForEachComponent([&](const Component& component)
        {
            Require(&component == optics.Get() || component.GetType()->GetFullName() == String(u"scene_probe::ZoneComponent"),
                "Add Component attached the wrong game module type.");
        });
        ReplayEdit(engine, Key::Z);
        Require(camera.GetComponentCount() == 1, "Undo did not remove the game module component.");

        auto cancelAndDeactivate = EditName(U"x", Key::Escape);
        AppendClick(cancelAndDeactivate, MouseButton::Left, checkboxX, 53);
        Capture(engine, "actor-inactive", cancelAndDeactivate);
        Require(camera.GetName() == name && !camera.IsActive(), "Cancel or camera deactivation failed.");
        Capture(engine, "actor-active", Click(MouseButton::Left, checkboxX, 53));
        Require(camera.IsActive(), "The camera was not reactivated.");

        std::vector<PlatformEvent> deactivateBox;
        AppendClick(deactivateBox, MouseButton::Left, 36, 112);
        AppendClick(deactivateBox, MouseButton::Left, checkboxX, 53);
        Capture(engine, "box-inactive", deactivateBox);
        Require(!box.IsActive(), "The Box was not deactivated.");
        Capture(engine, "box-active", Click(MouseButton::Left, checkboxX, 53));
        Require(box.IsActive(), "The Box was not reactivated.");
    }

    void VerifyComponentInspector(Engine& engine, Scene& scene, ScriptActorFactory& factory)
    {
        const auto actor = factory.Construct(TEXT("InspectorProbe.InspectorActor, test.PlayProbe"));
        actor->SetName(TEXT("Inspector Probe"));
        scene.AddActor(actor);
        const auto movement = actor->GetComponent<MovementComponent>();
        SharedPtr<Component> managed;
        actor->ForEachComponent([&](Component& component)
        {
            if (component.GetManagedType())
            {
                managed = component.AsRef();
            }
        });
        Require(movement && managed, "Could not construct the component Inspector fixture.");

        // An editor-created Actor refreshes the Outliner after the fixture was attached directly.
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, MainMenuAction(2, 0));
        const auto select = Click(MouseButton::Left, 36, 112);
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, select);
        constexpr auto kCheckboxX = kRightHandle + kHandleWidth + 123;
        const auto toggle = Click(MouseButton::Left, kCheckboxX, 226);
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, toggle);
        Require(movement->IsTickEnabled(), "The inherited native LIBEPROPERTY checkbox did not edit its component.");
        ReplayEdit(engine, Key::Z);
        Require(!movement->IsTickEnabled(), "Undo did not restore the native reflected checkbox.");
        ReplayEdit(engine, Key::Y);

        constexpr auto kAmountX = kRightHandle + kHandleWidth + 20;
        constexpr int32_t kAmountY = 360;
        const std::array<PlatformEvent, 2> preview
        {
            Button(MouseButton::Left, true, kAmountX, kAmountY),
            MouseMoveEvent
            {
                .X = kAmountX + 20,
                .Y = kAmountY,
            },
        };
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, preview);
        Require(managed->IsTickEnabled(), "The managed PropertyAttribute value did not update during a drag.");
        const std::array<PlatformEvent, 2> cancel
        {
            KeyEvent
            {
                .KeyCode = Key::Escape,
                .IsDown = true,
            },
            Button(MouseButton::Left, false, kAmountX + 20, kAmountY),
        };
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, cancel);
        Require(!managed->IsTickEnabled(), "Cancelling the managed numeric edit did not restore its original value.");
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
            Drag(MouseButton::Left, kAmountX, kAmountY, 20, 0));
        Require(managed->IsTickEnabled(), "Could not commit a managed Inspector drag before deletion.");

        std::vector<PlatformEvent> remove(select.begin(), select.end());
        remove.emplace_back(KeyEvent
        {
            .KeyCode = Key::Delete,
            .IsDown = true,
        });
        remove.emplace_back(KeyEvent
        {
            .KeyCode = Key::Delete,
            .IsDown = false,
        });
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, remove);
        Require(!actor && !managed && !movement, "Delete did not invalidate the script Actor and its components.");
        ReplayEdit(engine, Key::Z);
        SharedPtr<Actor> restored;
        scene.ForEachActor([&](Actor& candidate)
        {
            if (candidate.GetName() == TEXT("Inspector Probe"))
            {
                restored = candidate.AsRef();
            }
        });
        Require(restored && restored->GetManagedType() && restored->GetComponentCount() == 2,
            "Undo Delete did not restore the script Actor and its constructor-owned component list.");
        SharedPtr<Component> restoredManaged;
        restored->ForEachComponent([&](Component& component)
        {
            if (component.GetManagedType())
            {
                restoredManaged = component.AsRef();
            }
        }, Actor::ComponentOrder::Attachment);
        Require(restoredManaged && restoredManaged->IsTickEnabled() && restored->GetComponent<MovementComponent>()->IsTickEnabled(),
            "Undo Delete did not restore managed and native component state.");
        restored->OnPointerPressed(Vector3f(-1.0f, 0.0f, 0.0f), Vector3f{});
        ReplayEdit(engine, Key::Z);
        Require(!restoredManaged->IsTickEnabled(), "Undo could not resolve the managed Component after Actor restoration.");
        restored->OnPointerPressed(Vector3f(0.0f, 0.0f, 0.0f), Vector3f{});
        ReplayEdit(engine, Key::Y);
        Require(restoredManaged->IsTickEnabled(), "Redo did not apply the original edit to the restored Component.");
        restored->OnPointerPressed(Vector3f(20.0f, 0.0f, 0.0f), Vector3f{});
        ReplayEdit(engine, Key::Y);
        Require(!restored && !restoredManaged, "Redo Delete did not invalidate the restored Actor and Component.");
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, remove);
        Require(!actor && scene.GetActorCount() == 2, "Could not remove the temporary Inspector fixture.");
    }

    std::vector<PlatformEvent> MenuAction(int32_t openY, int32_t actionY)
    {
        std::vector<PlatformEvent> events;
        AppendClick(events, MouseButton::Right, 24, openY);
        AppendClick(events, MouseButton::Left, 44, actionY);
        return events;
    }

    void VerifyOutliner(Engine& engine, const SharedPtr<Scene>& scene,
        const SharedPtr<Actor>& camera, const SharedPtr<Actor>& box)
    {
        auto parent = MenuAction(92, 240);
        AppendClick(parent, MouseButton::Left, 44, 130);
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, parent);
        Require(box->GetParent() == camera, "Outliner Set Parent did not attach the selected Actor.");
        ReplayEdit(engine, Key::Z);
        Require(!box->GetParent(), "Undo Set Parent did not restore the scene root.");

        constexpr int32_t kOutlinerX = 24;
        constexpr int32_t kSceneY = 46;
        constexpr int32_t kCameraY = 68;
        constexpr int32_t kBoxY = 92;
        const auto world = box->GetWorldMatrix();
        const auto dropOnCamera = Drag(MouseButton::Left, kOutlinerX, kBoxY, 0, kCameraY - kBoxY);
        const auto preview = TickWorkspace(engine, kWidth, kHeight, kDeltaTime, std::span(dropOnCamera).first<2>());
        const auto marker = (kCameraY * kWidth + 1) * 4;
        Require(!box->GetParent() && preview[marker + 1] > 200 && preview[marker + 2] > 200,
            "Outliner did not highlight the prospective parent before committing.");
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, std::span(dropOnCamera).last<1>());
        Require(box->GetParent() == camera, "Dropping an Actor did not attach it.");
        for (std::size_t row = 0; row < 4; ++row)
        {
            for (std::size_t column = 0; column < 4; ++column)
            {
                Require(std::abs(box->GetWorldMatrix()[row][column] - world[row][column]) < 0.0001f,
                    "Reparenting changed the Actor's world Transform.");
            }
        }

        const auto hasChildLabel = [&](const auto& frame)
        {
            for (auto y = kBoxY - 8; y < kBoxY + 8; ++y)
            {
                for (auto x = 40; x < 85; ++x)
                {
                    if (frame[(y * kWidth + x) * 4] > 150)
                    {
                        return true;
                    }
                }
            }
            return false;
        };
        const auto disclosure = Click(MouseButton::Left, 20, kCameraY);
        const auto collapsed = TickWorkspace(engine, kWidth, kHeight, kDeltaTime, disclosure);
        Require(!hasChildLabel(collapsed) && box->GetParent() == camera,
            "Collapsing the parent did not hide the child without changing the hierarchy.");
        const auto expanded = TickWorkspace(engine, kWidth, kHeight, kDeltaTime, disclosure);
        Require(hasChildLabel(expanded), "Expanding the parent did not restore the child row.");

        const auto dropOnRoot = Drag(MouseButton::Left, kOutlinerX, kBoxY, 0, kSceneY - kBoxY);
        const auto dropOnDescendant = Drag(MouseButton::Left, 100, kCameraY, 0, kBoxY - kCameraY);
        std::vector<PlatformEvent> rejected(dropOnDescendant.begin(), dropOnDescendant.end());
        rejected.insert(rejected.end(), dropOnRoot.begin(), dropOnRoot.end() - 1);
        rejected.emplace_back(KeyEvent
        {
            .KeyCode = Key::Escape, .IsDown = true
        });
        rejected.push_back(dropOnRoot.back());
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, rejected);
        Require(box->GetParent() == camera && !camera->GetParent(),
            "Outliner applied a cyclic drop or committed after Escape.");

        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, MenuAction(160, 174));
        SharedPtr<Actor> leaf;
        scene->ForEachActor([&](Actor& actor)
        {
            if (&actor != box.Get() && &actor != camera.Get())
            {
                leaf = actor.AsRef().AsPtr();
            }
        });
        Require(leaf && scene->GetActorCount() == 3, "Could not create the hierarchy drag fixture.");
        constexpr int32_t kLeafY = 114;
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
            Drag(MouseButton::Left, 100, kLeafY, 0, kBoxY - kLeafY));
        Require(leaf->GetParent() == box, "Dropping onto a child Actor did not create a nested hierarchy.");
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
            Drag(MouseButton::Left, 100, kLeafY, -58, 0));
        Require(leaf->GetParent() == camera, "Dropping into the indentation did not promote the nested Actor.");
        ReplayEdit(engine, Key::Z);
        Require(leaf->GetParent() == box, "Undo did not restore the nested parent.");
        ReplayEdit(engine, Key::Y);
        Require(leaf->GetParent() == camera, "Redo did not restore the promoted parent.");

        const auto moveBeforeBox = Drag(MouseButton::Left, 100, kLeafY, 0, 83 - kLeafY);
        const auto linePreview = TickWorkspace(engine, kWidth, kHeight, kDeltaTime, std::span(moveBeforeBox).first<2>());
        const auto line = (82 * kWidth + 60) * 4;
        Require(camera->GetChild(0) == box && linePreview[line + 1] > 200 && linePreview[line + 2] > 200,
            "Outliner did not draw an insertion line before moving the Actor.");
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, std::span(moveBeforeBox).last<1>());
        Require(camera->GetChild(0) == leaf && camera->GetChild(1) == box,
            "Dropping on the top edge did not reorder the siblings.");
        ReplayEdit(engine, Key::Z);
        Require(camera->GetChild(0) == box && camera->GetChild(1) == leaf,
            "Undo did not restore sibling order.");
        ReplayEdit(engine, Key::Y);
        Require(camera->GetChild(0) == leaf && camera->GetChild(1) == box,
            "Redo did not restore sibling order.");

        const auto scenePath = std::filesystem::path("Assets") / "OutlinerOrderProbe.libeasset";
        std::filesystem::create_directories(scenePath.parent_path());
        SaveScene(scenePath, *scene);
        const auto restored = LoadScene(scenePath, *scene->GetAssets());
        std::filesystem::remove(scenePath);
        std::filesystem::remove(GetAssetMetadataPath(scenePath));
        const auto restoredCamera = restored->FindActorByName(ScriptText{camera->GetName()});
        Require(restoredCamera && restoredCamera->GetChildCount() == 2 &&
            restoredCamera->GetChild(0)->GetName() == leaf->GetName() &&
            restoredCamera->GetChild(1)->GetName() == box->GetName(),
            "Saving and reopening the scene lost sibling order.");
        ReplayEdit(engine, Key::Z);

        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
            Drag(MouseButton::Left, 100, kLeafY, -76, 0));
        Require(!leaf->GetParent(), "Dropping at root indentation did not detach the child.");
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, MenuAction(kLeafY, kLeafY + 124));
        Require(!leaf && scene->GetActorCount() == 2, "Could not remove the hierarchy drag fixture.");

        auto blankDrop = Drag(MouseButton::Left, kOutlinerX, kBoxY, 0, 160);
        auto canceled = std::vector<PlatformEvent>(blankDrop.begin(), blankDrop.end() - 1);
        canceled.emplace_back(FocusEvent
        {
            .IsFocused = false,
        });
        canceled.push_back(blankDrop.back());
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, canceled);
        Require(box->GetParent() == camera, "Losing focus committed an Outliner drag.");
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, blankDrop);
        Require(!box->GetParent(), "Dropping into empty Outliner space did not move the Actor to the root.");
        ReplayEdit(engine, Key::Z);
        Require(box->GetParent() == camera, "Undo did not restore the parent after an empty-space drop.");

        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, dropOnRoot);
        Require(!box->GetParent(), "Dropping on the scene heading did not detach the Actor.");
        ReplayEdit(engine, Key::Z);
        Require(box->GetParent() == camera, "Undo did not restore the dropped Actor's parent.");
        ReplayEdit(engine, Key::Y);
        Require(!box->GetParent(), "Redo did not restore the dropped Actor at the scene root.");

        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, dropOnCamera);
        // Drop across the full row width at the parent's edge to leave its hierarchy.
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
            Drag(MouseButton::Left, 160, kBoxY, 0, 61 - kBoxY));
        Require(!box->GetParent(), "Dropping on the parent's row edge did not promote the child.");
        ReplayEdit(engine, Key::Z);
        Require(box->GetParent() == camera, "Undo did not restore the parent after an edge drop.");
        ReplayEdit(engine, Key::Y);
        Require(!box->GetParent(), "Redo did not detach the child after an edge drop.");

        const auto firstActor = [&]
        {
            const Actor* first = nullptr;
            scene->ForEachActor([&](const Actor& actor)
            {
                if (!first)
                {
                    first = &actor;
                }
            });
            return first;
        };
        Require(firstActor() == box.Get(), "The edge drop did not place the detached Actor before the root.");
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
            Drag(MouseButton::Left, 100, kCameraY, 0, 102 - kCameraY));
        Require(firstActor() == camera.Get(), "Dropping on the bottom edge did not reorder roots.");
        ReplayEdit(engine, Key::Z);
        Require(firstActor() == box.Get(), "Undo did not restore root order.");
        ReplayEdit(engine, Key::Y);
        Require(firstActor() == camera.Get(), "Redo did not restore root order.");

        Capture(engine, "menu", Click(MouseButton::Right, 24, 92));
        Require(scene->ContainsActor(box), "Opening the context menu changed the scene.");
        Capture(engine, "after", Click(MouseButton::Left, 44, 216));
        Require(!box && scene->GetActorCount() == 1 && scene->ContainsActor(camera),
            "Delete Actor did not invalidate the Box and preserve the Main Camera.");

        Capture(engine, "box-added", MenuAction(142, 156));
        SharedPtr<Actor> replacementBox;
        scene->ForEachActor([&](Actor& actor)
        {
            if (actor.GetName() == String(u"Box") && actor.GetComponent<StaticMeshComponent>())
            {
                replacementBox = actor.AsRef().AsPtr();
            }
        });
        Require(replacementBox && scene->GetActorCount() == 2, "The menu did not create a Box with a mesh.");
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, MenuAction(92, 216));
        Require(!replacementBox && scene->GetActorCount() == 1, "The scene still contains the replacement Box.");

        Capture(engine, "camera-added", MenuAction(142, 222));
        SharedPtr<Actor> replacement;
        scene->ForEachActor([&](Actor& actor)
        {
            if (&actor != camera.Get() && actor.GetComponent<CameraComponent>())
            {
                replacement = actor.AsRef().AsPtr();
            }
        });
        Require(replacement && scene->GetActorCount() == 2, "The menu did not create a camera.");
        Capture(engine, "camera-fallback", MenuAction(68, 192));
        Require(!camera && scene->ContainsActor(replacement) && scene->GetActorCount() == 1, "Camera replacement failed.");
        Capture(engine, "no-camera", MenuAction(68, 192));
        Require(!replacement && scene->GetActorCount() == 0, "The final camera was not removed.");
    }

    void VerifyActorHierarchy()
    {
        {
            const auto scene = MakeShared<Scene>();
            const auto parent = scene->CreateActor();
            const auto actor = scene->CreateActor();
            parent->SetTransform(Transformf
            {
                .Position = Vector3f(3, -2, 5),
                .Rotation = Quaternionf::FromAxisAngle(Vector3f(0, 1, 0), 0.6f),
                .Scale = Vector3f(2),
            });
            actor->SetTransform(Transformf
            {
                .Position = Vector3f(-1, 2, 3),
                .Rotation = Quaternionf::FromAxisAngle(Vector3f(1, 0, 0), 0.4f),
                .Scale = Vector3f(-1, 2, 3),
            });
            const auto world = actor->GetWorldMatrix();
            const auto rotation = actor->GetWorldRotation();
            EditHistory history;
            SceneEdits edits(history, nullptr, nullptr);
            const auto matchesWorld = [&]
            {
                const auto current = actor->GetWorldMatrix();
                for (std::size_t row = 0; row < 4; ++row)
                {
                    for (std::size_t column = 0; column < 4; ++column)
                    {
                        Require(std::abs(current[row][column] - world[row][column]) < 0.0001f,
                            "Reparenting or replay changed a representable world matrix.");
                    }
                }
            };
            edits.SetActorParent(actor, parent.AsPtr());
            matchesWorld();
            history.Undo();
            matchesWorld();
            history.Redo();
            matchesWorld();
            edits.SetActorParent(actor, nullptr);
            matchesWorld();

            parent->GetTransform().Scale = Vector3f(-2, 3, 4);
            edits.SetActorParent(actor, parent.AsPtr());
            Require((actor->GetWorldPosition() - Vector3f(-1, 2, 3)).Length() < 0.0001f &&
                (actor->GetWorldRotation().RotateVector(Vector3f(0, 0, 1)) -
                    rotation.RotateVector(Vector3f(0, 0, 1))).Length() < 0.0001f,
                "A nonuniform parent changed world position or rotation.");
            for (std::size_t row = 0; row < 3; ++row)
            {
                const auto current = actor->GetWorldMatrix();
                Require(std::abs(Vector3f(current[row][0], current[row][1], current[row][2]).Length() -
                    Vector3f(world[row][0], world[row][1], world[row][2]).Length()) < 0.0001f,
                    "A nonuniform parent changed world-axis scale.");
            }
        }

        const auto scene = MakeShared<Scene>();
        const auto child = scene->CreateActor();
        const auto root = scene->CreateActor();
        child->SetName(String(u"Child"));
        root->SetName(String(u"Root"));
        root->SetTransform(Transformf
        {
            .Position = Vector3f(0.5f, 0, -5),
            .Scale = Vector3f(2, 1, 1),
        });
        child->SetTransform(Transformf
        {
            .Position = Vector3f(0.4f, 0, 0),
            .Rotation = Quaternionf::FromAxisAngle(Vector3f(0, 0, 1), 0.5f),
        });
        child->SetParent(root);

        const auto folder = std::filesystem::current_path() / "Assets";
        std::filesystem::create_directories(folder);
        const auto path = folder / "HierarchyProbe.libeasset";
        AssetRegistry assets({folder});
        SaveScene(path, *scene);
        const auto restored = LoadScene(path, assets);
        std::filesystem::remove(path);
        std::filesystem::remove(GetAssetMetadataPath(path));
        const auto restoredChild = restored->FindActorByName(ScriptText{String(u"Child")});
        Require(restoredChild && restoredChild->GetParent() && restoredChild->GetWorldMatrix() == child->GetWorldMatrix(),
            "Save/load lost a forward parent link or its world transform.");

        const Vector3f normal = Vector3f(0.5f, 0.5f, 1).Normalized();
        StaticMeshData triangle
        {
            .Positions = {Vector3f(-0.6f, -0.6f, 0), Vector3f(0.6f, -0.6f, 0), Vector3f(0, 0.6f, 0)},
            .Indices = {0, 1, 2},
            .Normals = {normal, normal, normal},
        };
        const auto mesh = restoredChild->AddComponent<StaticMeshComponent>();
        mesh->SetMesh(MakeShared<StaticMesh>(triangle));
        const auto world = restoredChild->GetWorldMatrix();
        const auto inverseTranspose = world.Inverse().Transposed();
        for (auto& position : triangle.Positions)
        {
            position = world.TransformPoint(position);
        }
        for (auto& direction : triangle.Normals)
        {
            direction = inverseTranspose.TransformDirection(direction).Normalized();
        }

        const auto center = world.TransformPoint(Vector3f());
        Require(restored->PickMesh(center + Vector3f(0, 0, 1), center - Vector3f(0, 0, 1)) == restoredChild,
            "Mesh picking used the local pose of a child.");
        WindowRenderer renderer;
        renderer.InitializeOffscreen();
        constexpr uint32_t kSize = 160;
        const std::array views
        {
            OverlayView{Camera().CreateRenderView(Transformf(), RhiViewport{0, 0, kSize, kSize})},
        };
        const RenderSettings settings
        {
            .Shadows = ShadowMethod::None,
            .AmbientOcclusion = AmbientOcclusionMethod::None,
            .Reflections = ReflectionMethod::None,
            .SmaaEnabled = false,
        };
        const auto hierarchical = renderer.RenderOffscreen(CaptureRenderFrame(kSize, kSize, *restored, views, {}, nullptr, settings));
        const auto reference = MakeShared<Scene>();
        reference->CreateActor()->AddComponent<StaticMeshComponent>()->SetMesh(MakeShared<StaticMesh>(std::move(triangle)));
        const auto baked = renderer.RenderOffscreen(CaptureRenderFrame(kSize, kSize, *reference, views, {}, nullptr, settings));
        Require(hierarchical.size() == baked.size(), "Invalid hierarchy render readback.");
        std::size_t different = 0;
        for (std::size_t i = 0; i < baked.size(); ++i)
        {
            different += std::abs(hierarchical[i] - baked[i]) > 2;
        }
        Require(different < 12, "Hierarchical rasterization did not match the baked affine mesh.");

        String unsupported;
        const auto play = CreatePlayScene(*scene, unsupported, nullptr);
        const auto playChild = play->FindActorByName(ScriptText{String(u"Child")});
        Require(playChild->GetParent()->GetScene() == play.Get() && playChild->GetWorldMatrix() == child->GetWorldMatrix(),
            "Play In Editor did not recreate the hierarchy within its scene.");

        EditHistory history;
        SceneEdits edits(history, nullptr, nullptr);
        Require(edits.RemoveActor(*scene, root) && !root && !child && scene->GetActorCount() == 0,
            "Editor Delete did not remove the subtree.");
        history.Undo();
        const auto undoChild = scene->FindActorByName(ScriptText{String(u"Child")});
        Require(undoChild && undoChild->GetParent() && undoChild->GetWorldMatrix() == restoredChild->GetWorldMatrix(),
            "Undo Delete did not restore the entire subtree.");
        history.Redo();
        Require(!undoChild && scene->GetActorCount() == 0, "Redo Delete did not remove the restored subtree.");
    }

    class UnsupportedPlayActor final : public Actor
    {
    };

    class ThrowingPlayControl final : public ColorBlock
    {
    public:
        virtual bool OnPointerButton(int, float, float, bool isDown) override
        {
            if (isDown)
            {
                throw std::runtime_error("PIE probe input failure");
            }
            return true;
        }
    };

    class ThrowingPlayActor final : public Actor
    {
    public:
        virtual void Tick(float) override
        {
            throw std::runtime_error("PIE probe tick failure");
        }
    };

    void VerifyEditorRedraw(Engine& engine)
    {
        const auto draws = [&](std::span<const PlatformEvent> events = {}, uint32_t width = kWidth)
        {
            return !engine.TickOffscreen(width, kHeight + kToolbarHeight, kDeltaTime, events, 1,
                OffscreenRenderPolicy::OnDemand).empty();
        };
        const auto scene = Click(MouseButton::Left, kViewLeft + 115, kToolbarHeight + 14);
        const auto game = Click(MouseButton::Left, kViewLeft + 4, kToolbarHeight + 14);
        const auto preview = Click(MouseButton::Left, kRightHandle - 70, kToolbarHeight + 48);
        Require(draws() && !draws() && !draws(), "A static editor did not stop after its first frame.");
        engine.RequestRedraw();
        engine.RequestRedraw();
        Require(draws() && !draws(), "Explicit redraws did not coalesce.");
        const std::array<PlatformEvent, 1> move
        {
            MouseMoveEvent(kViewX, kMiddleY),
        };
        Require(!draws(move), "Passive mouse motion forced a static Game View redraw.");
        Require(draws({}, kWidth - 32) && draws() && !draws(), "A resize did not invalidate exactly one frame.");
        Require(draws(scene) && !draws(), "Scene View did not settle after tab activation.");
        Require(draws(preview) && draws() && draws(), "Animation preview stopped without input.");
        Require(draws(game) && !draws(), "A hidden Scene View kept rendering.");
        Require(draws(scene) && draws(), "Returning to Scene View did not resume preview.");
        Require(draws(preview) && !draws(), "Pausing preview did not leave a final static frame.");
        Require(draws(game) && !draws(), "Game View rendered continuously outside Play.");
        Require(draws(MainMenuAction(3, 7)) && !draws(), "Console did not open and settle.");
        std::thread writer([]
        {
            Log::Warning(u"Offscreen worker", u"Test");
        });
        writer.join();
        Require(draws() && !draws(), "A worker log must refresh the visible Console once.");
        Require(draws(MainMenuAction(3, 2)) && !draws(), "Could not return to Project.");
        Log::Info(u"Hidden Console", u"Test");
        Require(!draws(), "A hidden Console woke the editor.");
        std::cout << "Editor redraw: idle, resize, preview, hidden tab and pause passed.\n";
    }

    void VerifyPlayInEditor(Engine& engine, Scene& editorScene, const SharedPtr<Actor>& editorBox)
    {
        constexpr auto kFrameHeight = kHeight + kToolbarHeight;
        constexpr auto kToolbarY = kToolbarHeight / 2;
        constexpr auto kSceneOffset = kWidth * kToolbarHeight * 4;
        const auto toggle = Click(MouseButton::Left, kWidth / 2, kToolbarY);
        const auto iconPixel = [](const std::vector<uint8_t>& frame, int32_t x, int32_t y)
        {
            return frame[(y * kWidth + x) * 4];
        };
        // Use the same reflected factory as the editor's Add Component menu.
        const auto movement = editorBox->AddComponent(*MovementComponent::StaticType());
        movement->SetTickEnabled(true);
#if LIBE_TEST_PIE_PHYSICS
        const auto authoredPosition = editorBox->GetTransform().Position;
        const auto collider = editorBox->AddComponent(*BoxColliderComponent::StaticType());
        const auto body = editorBox->AddComponent(*RigidBodyComponent::StaticType());
        editorBox->GetComponent<RigidBodyComponent>()->SetMass(2.0f);
        const auto floor = editorScene.CreateActor();
        floor->SetName(String(u"Physics Floor"));
        floor->GetTransform().Position = Vector3f(authoredPosition[0], authoredPosition[1] - 3.0f, authoredPosition[2]);
        floor->AddComponent<BoxColliderComponent>()->SetSize(Vector3f(8.0f, 1.0f, 8.0f));
#endif
        const auto authoredRotation = editorBox->GetTransform().Rotation;
        const auto unsupported = editorScene.CreateActor<UnsupportedPlayActor>();
        const auto editing = engine.TickOffscreen(kWidth, kFrameHeight, kDeltaTime, toggle);
        Require(engine.GetScene().Get() == &editorScene && editorBox->GetTransform().Rotation == authoredRotation,
            "An unsupported actor started Play, or the editor scene ticked.");
        Require(iconPixel(editing, kWidth / 2, kToolbarY) > 200 &&
            iconPixel(editing, kWidth / 2 + 3, kToolbarY - 4) < 180,
            "The editing toolbar does not show a play triangle.");
        Require(editorScene.DestroyActor(unsupported), "Cannot remove the unsupported probe actor.");

        const auto started = engine.TickOffscreen(kWidth, kFrameHeight, kDeltaTime, toggle);
        Require(iconPixel(started, kWidth / 2 + 3, kToolbarY - 4) > 200,
            "The play toolbar did not switch to a stop square.");
        const auto playScene = engine.GetScene();
        Require(playScene && playScene.Get() != &editorScene &&
            playScene->GetActorCount() == editorScene.GetActorCount() + 1,
            "The external game did not start with an independent scene.");
        const auto gameplay = playScene->GetGameViewport();
        gameplay->SetMouseLookMode(MouseLookMode::ClickToCapture);
        const std::array<PlatformEvent, 7> pressW
        {
            KeyEvent{Key::LeftShift, true},
            KeyEvent{Key::RightShift, true},
            KeyEvent
            {
                .KeyCode = Key::W,
                .IsDown = true,
            },
            MouseButtonEvent{MouseButton::Left, true, kViewX, kMiddleY},
            MouseButtonEvent{MouseButton::Left, false, kViewX, kMiddleY},
            MouseDeltaEvent{24.0f, -8.0f},
            MouseWheelEvent{0.0f, 1.0f},
        };
        engine.TickOffscreen(kWidth, kFrameHeight, 0.0f, pressW);
        Require(gameplay->IsLetterKeyDown('W') && gameplay->IsKeyDown(Key::W) &&
            gameplay->IsKeyDown(Key::LeftShift) && gameplay->IsKeyDown(Key::RightShift),
            "Game View did not receive both Shift keys together with a movement key.");
        Require(gameplay->GetMouseLookCapturePoint() && gameplay->ConsumeMouseLookDelta() == Vector2f(24.0f, -8.0f) &&
            gameplay->ConsumeMouseLookWheelDelta() == 1.0f, "Play In Editor did not route captured motion and wheel input.");
        const std::array<PlatformEvent, 4> escape
        {
            KeyEvent{Key::LeftShift, false},
            KeyEvent{Key::Escape, true},
            MouseDeltaEvent{12.0f, 3.0f},
            MouseWheelEvent{0.0f, -2.0f},
        };
        engine.TickOffscreen(kWidth, kFrameHeight, 0.0f, escape);
        Require(!gameplay->IsKeyDown(Key::LeftShift) && gameplay->IsKeyDown(Key::RightShift) &&
            !gameplay->IsKeyDown(Key::Escape), "Game View lost the other Shift key or leaked a consumed Escape.");
        Require(!gameplay->GetMouseLookAnchor() && gameplay->IsLetterKeyDown('W') &&
            gameplay->ConsumeMouseLookDelta() == Vector2f() && gameplay->ConsumeMouseLookWheelDelta() == 0.0f,
            "Escape did not release camera control independently of movement.");
        engine.TickOffscreen(kWidth, kFrameHeight, 0.0f, Click(MouseButton::Left, kViewX, kMiddleY));
        Require(gameplay->GetMouseLookCapturePoint().has_value(), "Game View could not capture again after Escape.");
        const std::array<PlatformEvent, 2> loseFocus
        {
            FocusEvent
            {
                .IsFocused = false,
            },
            KeyEvent
            {
                .KeyCode = Key::W,
                .IsDown = true,
                .IsRepeat = true,
            },
        };
        engine.TickOffscreen(kWidth, kFrameHeight, 0.0f, loseFocus);
        Require(!gameplay->IsLetterKeyDown('W') && !gameplay->IsKeyDown(Key::RightShift),
            "Game View kept a held key after losing focus.");
        Require(!gameplay->GetMouseLookAnchor(), "Game View kept mouse look after losing focus.");
        gameplay->SetMouseLookMode(MouseLookMode::Disabled);

        SharedPtr<Actor> playBox;
        SharedPtr<Actor> playCamera;
        SharedPtr<Actor> sessionActor;
        playScene->ForEachActor([&](Actor& actor)
        {
            if (actor.GetName() == editorBox->GetName())
            {
                playBox = actor.AsRef();
            }
            if (actor.GetName() == String(u"PIE Probe"))
            {
                sessionActor = actor.AsRef();
            }
            if (actor.GetComponent<CameraComponent>())
            {
                playCamera = actor.AsRef();
            }
        });
        Require(static_cast<bool>(sessionActor), "The registered session did not add its runtime actor.");
        const auto inputControl = MakeShared<CheckBox>();
        gameplay->AddWidget(inputControl);
        engine.TickOffscreen(kWidth, kFrameHeight, 0.0f, Click(MouseButton::Left, kViewX, kMiddleY));
        Require(inputControl->IsChecked() && !gameplay->IsMouseButtonDown(MouseButton::Left) &&
            !gameplay->WasMouseButtonPressed(MouseButton::Left) && !gameplay->WasMouseButtonReleased(MouseButton::Left),
            "A Slate-consumed click reached PIE gameplay.");
        gameplay->RemoveWidget(inputControl);
        Require(playBox && playBox != editorBox, "Play did not recreate the Box.");
        Require(playBox->GetComponent<StaticMeshComponent>()->GetMesh() == editorBox->GetComponent<StaticMeshComponent>()->GetMesh(),
            "Play did not retain the authored mesh asset.");
#if LIBE_TEST_PIE_PHYSICS
        Require(std::abs(playBox->GetTransform().Position[1] - authoredPosition[1]) < 0.02f,
            "Play did not start the Box near its authored position.");
        const auto playBody = playBox->GetComponent<RigidBodyComponent>();
        Require(playBody && playBody->GetMass() == 2.0f, "Play did not clone the authored rigid body mass.");
#else
        Require(playBox->GetTransform().Position == editorBox->GetTransform().Position,
            "Play did not restore the authored Box position.");
#endif

        const auto playMovement = playBox->GetComponent<MovementComponent>();
        Require(playMovement && playMovement != movement && playMovement->IsTickEnabled(),
            "Play did not recreate the tick-enabled Movement component.");
        constexpr float kExtraDelta = 0.5f;
        const auto playActorCount = playScene->GetActorCount();
        const auto editorActorCount = editorScene.GetActorCount();
        playScene->GetGameViewport()->AddWidget(MakeShared<ColorBlock>(24, 24, std::array<float, 4>
        {
            1, 0, 1, 1,
        }));
        auto pointerEvents = MainMenuAction(2, 0);
        AppendClick(pointerEvents, MouseButton::Left, kViewX, kMiddleY);
        AppendClick(pointerEvents, MouseButton::Left, kViewLeft + 115, 14);
        AppendClick(pointerEvents, MouseButton::Left, kViewX, kMiddleY);
        AppendClick(pointerEvents, MouseButton::Left, kViewLeft + 4, 14);
#if LIBE_TEST_PIE_PHYSICS
        // Advance the running scene without paying for a GPU readback on each physics step.
        for (int frame = 0; frame < 15; ++frame)
        {
            playScene->Tick(0.1f);
        }
        const auto restingPosition = playBox->GetWorldPosition();
        Require(std::abs(restingPosition[1] - (authoredPosition[1] - 2.0f)) < 0.04f,
            "The dynamic Box did not fall and rest on its static floor.");
        for (int frame = 0; frame < 5; ++frame)
        {
            playScene->Tick(0.1f);
        }
        Require((playBox->GetWorldPosition() - restingPosition).Length() < 0.005f &&
            editorBox->GetTransform().Position == authoredPosition,
            "The Box did not stay at rest or the edit scene changed during Play.");
#endif
        const auto running = TickWorkspace(engine, kWidth, kHeight, kExtraDelta, pointerEvents);
        const std::array<uint8_t, 4> hudColor
        {
            255, 0, 255, 255,
        };
        const auto editContent = std::span(editing).subspan(kSceneOffset);
        std::size_t hudPixel = 0;
        for (; hudPixel < running.size(); hudPixel += hudColor.size())
        {
            if (std::ranges::equal(std::span(running).subspan(hudPixel, hudColor.size()), hudColor) &&
                !std::ranges::equal(editContent.subspan(hudPixel, hudColor.size()), hudColor))
            {
                break;
            }
        }
        Require(hudPixel < running.size(), "The Play session HUD did not appear in Game View before Stop.");
        Require(sessionActor->GetName() == String(u"PIE Probe Clicked"), "The Game View click did not reach the game.");
        Require(playScene->GetActorCount() == playActorCount && editorScene.GetActorCount() == editorActorCount,
            "An Actor menu command edited the scene during Play.");
        Require(editorBox->GetTransform().Rotation == authoredRotation &&
            !std::ranges::equal(std::span(started).subspan(kSceneOffset), running),
            "Play changed the authored pose or did not render its runtime changes.");

        // Use the same camera-free button fixture as the standalone player.
        Require(static_cast<bool>(playCamera), "The runtime camera fixture was missing.");
        playCamera->SetActive(false);
        Require(!engine.TickOffscreen(kWidth, kFrameHeight, 0.0f, {}, 1, OffscreenRenderPolicy::OnDemand).empty(),
            "PIE skipped a frame without input.");
        VerifyGameplayMouseButtons(engine, *gameplay, kWidth, kFrameHeight, kViewX, kMiddleY);
        playCamera->SetActive(true);

        const auto stopped = engine.TickOffscreen(kWidth, kFrameHeight, kDeltaTime, toggle, 1, OffscreenRenderPolicy::OnDemand);
        Require(!stopped.empty() && engine.TickOffscreen(kWidth, kFrameHeight, kDeltaTime, {}, 1,
            OffscreenRenderPolicy::OnDemand).empty(), "Stop did not repaint once and return to idle.");
        const auto stoppedContent = std::span(stopped).subspan(kSceneOffset);
        Require(std::ranges::equal(stoppedContent.subspan(hudPixel, hudColor.size()),
            editContent.subspan(hudPixel, hudColor.size())),
            "Game View retained cached HUD pixels after Stop.");
        Require(engine.GetScene().Get() == &editorScene && !playScene && !playBox && !playMovement && !sessionActor &&
            editorBox->GetTransform().Rotation == authoredRotation &&
            std::ranges::equal(stoppedContent, editContent),
            "Stop did not discard the play scene and restore the editor preview.");
        Require(iconPixel(stopped, kWidth / 2, kToolbarY) == iconPixel(editing, kWidth / 2, kToolbarY) &&
            iconPixel(stopped, kWidth / 2 + 3, kToolbarY - 4) == iconPixel(editing, kWidth / 2 + 3, kToolbarY - 4),
            "The toolbar did not restore the play triangle after Stop.");
        Require(editorBox->RemoveComponent(movement), "Could not remove the Movement fixture from the editor Box.");
#if LIBE_TEST_PIE_PHYSICS
        Require(!playBody && editorBox->GetTransform().Position == authoredPosition,
            "Stop did not discard the runtime body and restore the authored position.");
        Require(editorBox->RemoveComponent(body) && editorBox->RemoveComponent(collider) && editorScene.DestroyActor(floor),
            "Could not remove the physics fixture from the edit scene.");
#endif

        engine.TickOffscreen(kWidth, kFrameHeight, kDeltaTime, toggle);
        const auto inputScene = engine.GetScene();
        Require(inputScene.Get() != &editorScene, "Play did not start for the input failure probe.");
        const auto inputViewport = inputScene->GetGameViewport();
        Require(!inputViewport->IsMouseButtonDown(MouseButton::Left) && !inputViewport->WasMouseButtonPressed(MouseButton::Left) &&
            !inputViewport->WasMouseButtonReleased(MouseButton::Left), "A restarted PIE session inherited mouse input.");
        const auto control = MakeShared<ThrowingPlayControl>();
        inputViewport->AddWidget(control);
        TickWorkspace(engine, kWidth, kHeight, kDeltaTime, Click(MouseButton::Left, kViewX, kMiddleY));
        Require(engine.GetScene().Get() == &editorScene && !inputScene && !inputViewport && !control,
            "A Game View input failure did not end only the Play session.");

        engine.TickOffscreen(kWidth, kFrameHeight, kDeltaTime, toggle);
        const auto tickScene = engine.GetScene();
        Require(tickScene.Get() != &editorScene, "Play did not restart after the input failure.");
        const auto actor = tickScene->CreateActor<ThrowingPlayActor>();
        actor->SetTickEnabled(true);
        engine.TickOffscreen(kWidth, kFrameHeight, kDeltaTime);
        Require(engine.GetScene().Get() == &editorScene && !tickScene && !actor,
            "A simulation tick failure did not end only the Play session.");
    }

    void VerifyDpiChanges(Engine& engine, Actor& camera)
    {
        const auto name = camera.GetName();
        const auto frameHeight = kHeight + kToolbarHeight;
        // A scale-only transition must reflow even when backing dimensions stay identical.
        (void)engine.TickOffscreen(kWidth, frameHeight, kDeltaTime, {}, 1.5f);
        auto events = EditName(U"DPI camera", Key::Enter);
        const auto select = Click(MouseButton::Left, 36, 68);
        events.insert(events.begin(), select.begin(), select.end());
        for (auto& event : events)
        {
            if (auto* button = std::get_if<MouseButtonEvent>(&event))
            {
                button->X *= 2;
                button->Y = (button->Y + kToolbarHeight) * 2;
            }
            else if (auto* move = std::get_if<MouseMoveEvent>(&event))
            {
                move->X *= 2;
                move->Y = (move->Y + kToolbarHeight) * 2;
            }
        }
        const auto pixels = engine.TickOffscreen(kWidth * 2, frameHeight * 2, kDeltaTime, events, 2);
        Require(pixels.size() == kWidth * frameHeight * 16 &&
            std::u16string_view(camera.GetName().Data(), camera.GetName().Length()).find(u"DPI camera") != std::u16string_view::npos,
            "DPI transition did not align Outliner selection and Properties text input.");
        camera.SetName(name);
        (void)engine.TickOffscreen(kWidth, frameHeight, kDeltaTime);
    }

    void VerifySplitters(Engine& engine)
    {
        Capture(engine, "tab-reordered", Drag(MouseButton::Left, kViewLeft + 20, 14, 210, 0));
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, Drag(MouseButton::Left, kViewLeft + 120, 14, -112, 0));
        Capture(engine, "left-splitter", Drag(MouseButton::Left, kLeftHandle + kHandleWidth / 2, kMiddleY, 64, 0));
        // The nested splitter keeps its ratio as its parent shrinks.
        constexpr auto movedRight = kRightHandle + 22;
        Capture(engine, "right-splitter", Drag(MouseButton::Left, movedRight + kHandleWidth / 2, kMiddleY, -52, 0));
        Capture(engine, "small", std::span<const PlatformEvent>(), 640, 480);
    }

    void VerifyMaterialReferencePickers(Engine& engine, Scene& scene)
    {
        const auto actor = scene.FindActorByName(ScriptText{String(u"Deferred Loader")});
        Require(static_cast<bool>(actor), "The deferred asset fixture did not open.");
        const auto before = SerializeScene(scene);
        constexpr std::string_view kMaterial = "1e48834d-1e64-400e-b42e-cdfbafe9bf48";
        constexpr std::string_view kSharedMaterial = "c0756797-af9d-4021-86cc-37dc1a9118ec";
        Require(before.find(kMaterial) == std::string::npos, "The fixture must start with an empty reference.");

        constexpr int32_t kX = kRightHandle + kHandleWidth + 36;
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, Click(MouseButton::Left, 36, 68));

        const auto projectAssets = std::make_shared<AssetRegistry>(std::vector<std::filesystem::path>
        {
            "Assets",
            PlatformProcess::GetExecutablePath().parent_path() / "Assets",
        }, PlatformProcess::GetExecutablePath().parent_path() / "Shaders");
        Require(projectAssets->Refresh().empty(), "Could not index the asset picker fixture.");
        PropertyDrawerRegistry drawers;
        drawers.RegisterAssembly(*EditorWorkspace::StaticType()->GetAssembly());
        drawers.SetAssetRegistry(projectAssets);
        PropertiesEditor schema;
        EditHistory history;
        SceneEdits edits(history, nullptr, nullptr);
        ActorInspector actors;
        actors.AddProperty(0);
        actors.Build(schema, drawers, WeakPtr<Actor>(actor), false, edits);
        ComponentInspector components;
        components.Build(schema, drawers, *actor, nullptr, edits);
        const SlateRect bounds
        {
            static_cast<float>(kRightHandle + kHandleWidth), 30.0f,
            static_cast<float>(kWidth - kRightHandle - kHandleWidth), static_cast<float>(kHeight - 30),
        };
        const auto selectAsset = [&](std::size_t row, const String& label)
        {
            const auto choices = schema.GetChoices(row);
            const auto choice = std::ranges::find(choices, label, &PropertiesEditor::Choice::Label);
            Require(choice != choices.end(), "The asset picker did not list the requested choice.");
            const auto menuY = static_cast<int32_t>(schema.GetRowLayout(bounds, row).Label.Y + 10);
            (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, Click(MouseButton::Left, kX, menuY));
            (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, Click(MouseButton::Left, kX + 12,
                menuY + 14 + static_cast<int32_t>(choice - choices.begin()) * 22));
        };
        const auto configPicker = schema.GetRowCount() - 1;
        const auto sharedPicker = configPicker - 2;
        selectAsset(sharedPicker - 2, String(u"Deferred"));
        const auto deferred = SerializeScene(scene);
        Require(deferred.find(kMaterial) != std::string::npos, "The editor did not assign the deferred Material GUID.");

        selectAsset(sharedPicker, String(u"Eager"));
        const auto assigned = SerializeScene(scene);
        Require(assigned.find(kSharedMaterial) != std::string::npos, "The editor did not assign the shared Material.");
        ReplayEdit(engine, Key::Z);
        Require(SerializeScene(scene) == deferred, "Undo did not clear the shared Material.");
        ReplayEdit(engine, Key::Y);
        Require(SerializeScene(scene) == assigned, "Redo did not restore the shared Material.");
        selectAsset(sharedPicker, String(u"None"));
        Require(SerializeScene(scene) == deferred, "Clearing the shared Material affected the deferred reference.");
        ReplayEdit(engine, Key::Z);
        Require(SerializeScene(scene) == assigned, "Undo did not restore the cleared Material.");
        selectAsset(configPicker, String(u"DataRoot"));
        const auto configured = SerializeScene(scene);
        Require(configured.find("50783abf-561d-4602-9d93-bbcf2aed38da") != std::string::npos,
            "The editor did not assign the data asset reference.");
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, MainMenuAction(0, 3));

        const auto loaded = LoadScene("Assets/DeferredScene.libeasset", *projectAssets);
        loaded->SetAssets(projectAssets);
        Require(SerializeScene(*loaded) == configured, "Editor Save did not preserve the asset references.");
        String unsupported;
        const auto play = CreatePlayScene(*loaded, unsupported, nullptr);
        Require(play && SerializeScene(*play) == configured, "Play cloning did not preserve the asset references.");
        std::cout << "Editor saved Material and DataAsset reference fields.\n";

        const auto service = MakeShared<EditorBuildService>();
        service->SetPackageTarget(EditorText
        {
            .Value = String(u"Pkg"),
        });
        const auto settings = MakeShared<BuildSettingsWindow>(std::filesystem::current_path(), service);
        settings->OnOpen();
        settings->Arrange(SlateRect
        {
            .Width = 600,
            .Height = 420,
        });
        settings->Click(500, 20, {}, {});
        settings->Click(170, 45, {}, "Assets/Profile.libeasset");
    }

    void VerifySceneFiles(Engine& engine)
    {
        namespace fs = std::filesystem;

        const auto projectAssets = fs::current_path() / "Assets";
        fs::create_directories(projectAssets);
        const auto originalMesh = projectAssets / "SourceMesh.libeasset";
        if (!fs::exists(originalMesh))
        {
            const auto source = PlatformProcess::GetExecutablePath().parent_path() /
                "Assets" / "Meshes" / "Primitives" / "Box.libeasset";
            fs::copy_file(source, originalMesh);
            std::ofstream(GetAssetMetadataPath(originalMesh)) <<
                "version: 1\nguid: 422f64eb-548a-4888-90c1-c1cdc81a749a\ntype: StaticMesh\n";
        }

        const auto guid = LoadAssetMetadata(originalMesh).Guid;
        AssetRegistry assets({projectAssets});
        Require(assets.Refresh().empty(), "Could not index the project test mesh.");

        const auto initial = engine.GetScene();
        const auto actor = initial->CreateActor();
        actor->SetName(String(u"\uc7a5\uba74 \"Test\" \U0001f3b2"));
        actor->SetTickEnabled(true);
        actor->GetTransform().Position = Vector3f(1.5f, 2.25f, -3.75f);
        actor->GetTransform().Rotation = Quaternionf::FromAxisAngle(Vector3f(0.f, 1.f, 0.f), 0.35f);
        actor->GetTransform().Scale = Vector3f(1.f, 2.f, 3.f);
        const auto removed = actor->AddComponent<CameraComponent>();
        actor->AddComponent<StaticMeshComponent>()->SetMesh(assets.LoadStaticMesh(guid));
        actor->AddComponent<MovementComponent>()->SetTickEnabled(true);
        Require(actor->RemoveComponent(removed), "Could not set up a reused component slot.");
        actor->AddComponent<StaticMeshComponent>();
        const Type* zoneType = nullptr;
        for (const auto* assembly : reflection::GetTargetAssemblies())
        {
            for (const auto* type : assembly->GetTypes())
            {
                if (type->GetFullName() == String(u"scene_probe::ZoneComponent"))
                {
                    zoneType = type;
                }
            }
        }
        Require(zoneType != nullptr, "The target catalog did not include the external component.");
        const auto zone = actor->AddComponent(*zoneType);
        YamlReader zoneValues("{'scene_probe::ZoneComponent': {m_radius: 9.5}}");
        zone->Serialize(zoneValues);
        actor->SetActive(false);
        auto& camera = initial->CreateActor()->AddComponent<CameraComponent>()->GetCamera();
        camera.Projection = CameraProjection::Orthographic;
        camera.OrthographicHeight = 11.f;
        camera.NearPlane = 0.2f;
        camera.FarPlane = 320.f;
        const auto light = initial->CreateActor()->AddComponent<DirectionalLightComponent>();
        light->SetColor(Vector3f(0.25f, 0.5f, 0.75f));
        light->SetIntensity(2.5f);
        const auto expected = SerializeScene(*initial);
        Require(expected.find(R"("m_radius": "9.5")") != std::string::npos, "The fixture did not set the external value.");

        String unsupported;
        const auto play = CreatePlayScene(*initial, unsupported, nullptr);
        Require(play && SerializeScene(*play) == expected, "PIE did not restore the external component and its value.");

        EditHistory history;
        SceneEdits edits(history, nullptr, nullptr);
        edits.RemoveComponent(*actor, zone.AsPtr());
        Require(!zone && !actor->GetComponent(*zoneType), "Removing the external component left it attached.");
        history.Undo();
        Require(SerializeScene(*initial) == expected, "Undo did not restore the external component and its value.");

        // Restore full size after the splitter checks. The left column was widened there.
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime);
        constexpr int32_t kProjectY = static_cast<int32_t>((kHeight - kHandleWidth) * 0.6f) + kHandleWidth + 30;
        constexpr int32_t kProjectWidth = kLeftHandle + 64;
        constexpr int32_t kSearchY = kProjectY + 17;
        constexpr int32_t kFirstFileY = kProjectY + 59;
        constexpr int32_t kContentsX = kProjectWidth - 19;
        const auto click = [&](int32_t x, int32_t y)
        {
            (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, Click(MouseButton::Left, x, y));
        };
        const auto enter = [&](std::u32string_view text)
        {
            std::vector<PlatformEvent> events;
            for (const auto scalar : text)
            {
                events.emplace_back(TextInputEvent
                {
                    .CodePoint = scalar,
                });
            }
            events.emplace_back(KeyEvent
            {
                .KeyCode = Key::Enter,
                .IsDown = true,
            });
            events.emplace_back(KeyEvent
            {
                .KeyCode = Key::Enter,
                .IsDown = false,
            });
            (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, events);
        };

        const auto refreshProject = [&]
        {
#if defined(LIBE_NATIVE_GAME_MODULE_ID)
            const auto sequence = detail::LatestLogSequence();
#endif
            click(55, kSearchY);
#if defined(LIBE_NATIVE_GAME_MODULE_ID)
            // This scratch project is not the DLL's build target. Let the editor consume
            // the asynchronous rejection before another Refresh or Play command.
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (!std::ranges::any_of(detail::ReadLogAfter(sequence), [](const detail::LogEntry& entry)
            {
                return entry.Level == detail::LogLevel::Error && entry.Category.View() == u"Editor" &&
                    entry.Message.Contains(u"Refresh.log");
            }))
            {
                Require(std::chrono::steady_clock::now() < deadline, "Missing editor diagnostic for rejected project refresh.");
                (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime);
            }
#endif
        };

        const auto scenes = projectAssets / "Scenes";
        fs::create_directory(scenes);
        const auto scenePath = scenes / "RoundTrip.libeasset";
        SaveScene(scenePath, *initial);
        const auto savedGuid = LoadAssetMetadata(scenePath).Guid;
        Require(LoadAssetMetadata(scenePath).Type == kSceneAssetType, "Project Browser did not save as a Scene asset.");

        const auto relocated = projectAssets / "RelocatedMesh.libeasset";
        fs::rename(originalMesh, relocated);
        fs::rename(GetAssetMetadataPath(originalMesh), GetAssetMetadataPath(relocated));
        refreshProject();
        const auto afterMove = engine.GetScene();
        Require(SerializeScene(*afterMove) == expected, "Refresh lost edits after a mesh moved.");
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, MainMenuAction(0, 0));
        Require(engine.GetScene() == afterMove, "File > New Scene discarded unsaved changes on the first request.");
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, MainMenuAction(0, 0));
        const auto openSelected = [&]
        {
            (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, MainMenuAction(0, 2));
        };
        const auto openFirstListedScene = [&]
        {
            (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, MainMenuAction(0, 1));
            click(24, 20);
        };
        const auto fresh = engine.GetScene();
        Require(!afterMove && !initial && !actor && fresh->GetActorCount() == 2,
            "Confirmed New did not replace the dirty scene.");

        openFirstListedScene();
        const auto loaded = engine.GetScene();
        Require(!fresh && SerializeScene(*loaded) == expected,
            "File > Open Scene did not find a nested scene without a Project selection.");
        SharedPtr<Actor> restored;
        loaded->ForEachActor([&](Actor& candidate)
        {
            if (candidate.GetName() == String(u"\uc7a5\uba74 \"Test\" \U0001f3b2"))
            {
                restored = candidate.AsRef().AsPtr();
            }
        });
        Require(restored != nullptr, "The Unicode Actor name did not round-trip.");
        const auto mesh = restored->GetComponent<StaticMeshComponent>()->GetMesh();
        Require(mesh && mesh->GetGuid() == guid, "The moved mesh or component attachment order did not round-trip.");

        const auto editedPosition = Vector3f(-4.f, 5.f, 6.f);
        restored->GetTransform().Position = editedPosition;
        const auto edited = SerializeScene(*loaded);
        openFirstListedScene();
        Require(engine.GetScene() == loaded && SerializeScene(*loaded) == edited,
            "File > Open Scene discarded unsaved edits on the first request.");
        const auto badScenePath = scenes / "RoundTripBad.libeasset";
        {
            std::ofstream payload(badScenePath);
            payload << expected << "  - damaged\n";
            std::ofstream metadata(GetAssetMetadataPath(badScenePath));
            metadata << "version: 1\nguid: faf91112-148d-463c-8783-69a954034516\ntype: Scene\n";
        }
        refreshProject();
        const auto afterRefresh = engine.GetScene();
        Require(SerializeScene(*afterRefresh) == edited, "Refresh lost the modified scene.");
        click(kContentsX, kFirstFileY);
        click(kContentsX, kFirstFileY + 22);
        openSelected();
        Require(engine.GetScene() == afterRefresh && SerializeScene(*afterRefresh) == edited,
            "Opening a malformed scene changed the active scene or discarded its edits.");

        // Save from another folder with a filter that hides the scene's name.
        click(16, kSearchY);
        click(kContentsX, kSearchY);
        enter(U"hidden");
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, MainMenuAction(0, 3));
        Require(LoadAssetMetadata(scenePath).Guid == savedGuid, "Saving again changed the scene GUID.");
        Require(assets.Refresh().empty() && SerializeScene(*LoadScene(scenePath, assets)) == edited,
            "Saving again did not write the edited scene.");
        openSelected();
        Require(!afterRefresh && !loaded && SerializeScene(*engine.GetScene()) == edited,
            "Saving should reveal and select the scene in its folder so Open Selected Scene can load it again.");

        // Send each pair in a single input batch, independent of GPU readback time.
        const auto doubleClickFile = [&](int32_t y)
        {
            std::vector<PlatformEvent> events;
            AppendClick(events, MouseButton::Left, kContentsX, y);
            AppendClick(events, MouseButton::Left, kContentsX - 1, y);
            (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, events);
        };
        const auto clean = engine.GetScene();
        std::vector<PlatformEvent> interrupted;
        AppendClick(interrupted, MouseButton::Left, kContentsX, kFirstFileY);
        const auto drag = Drag(MouseButton::Left, kContentsX, kFirstFileY, -16, 0);
        interrupted.insert(interrupted.end(), drag.begin(), drag.end());
        AppendClick(interrupted, MouseButton::Left, kContentsX, kFirstFileY);
        interrupted.emplace_back(FocusEvent{false});
        interrupted.emplace_back(FocusEvent{true});
        AppendClick(interrupted, MouseButton::Left, kContentsX, kFirstFileY);
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, interrupted);
        Require(engine.GetScene() == clean, "A single click, drag or focus change reopened the scene.");
        doubleClickFile(kFirstFileY + 22);
        Require(engine.GetScene() == clean, "Double-clicking a damaged scene replaced the editing scene.");
        doubleClickFile(kFirstFileY);
        const auto reopenedScene = engine.GetScene();
        Require(!clean && SerializeScene(*reopenedScene) == edited, "Double-click did not open the selected scene.");

        const auto unsaved = reopenedScene->CreateActor();
        doubleClickFile(kFirstFileY);
        Require(unsaved && engine.GetScene() == reopenedScene, "Double-click discarded edits without confirmation.");
        const std::array<PlatformEvent, 2> escape
        {
            KeyEvent{Key::Escape, true}, KeyEvent{Key::Escape, false},
        };
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, escape);
        doubleClickFile(kFirstFileY);
        Require(unsaved && engine.GetScene() == reopenedScene, "Escape did not cancel double-click confirmation.");
        doubleClickFile(kFirstFileY);
        Require(!unsaved && !reopenedScene && SerializeScene(*engine.GetScene()) == edited,
            "Repeating the double-click did not confirm reopening the scene.");

        const auto secondScene = scenes / "000-Second.libeasset";
        SaveScene(secondScene, *engine.GetScene());
        const auto secondGuid = LoadAssetMetadata(secondScene).Guid;
        const auto settingsPath = fs::current_path() / "ProjectSettings" / "BuildSettings.yaml";
        const auto legacyPath = fs::current_path() / "Build" / "Scenes.yaml";
        fs::create_directories(legacyPath.parent_path());
        {
            std::ofstream file(legacyPath);
            file << "version: 1\nscenes:\n  - " << savedGuid << '\n';
        }
        const auto readSettings = [&]
        {
            std::ifstream file(settingsPath);
            return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        };

        const auto makeSettings = [&]
        {
            const auto settings = MakeShared<BuildSettingsWindow>(fs::current_path());
            settings->OnOpen();
            settings->Arrange(SlateRect
            {
                .Width = 600,
                .Height = 420,
            });
            return settings;
        };

        const auto settings = makeSettings();
        settings->Click(20, 45, scenePath, {});
        Require(!fs::exists(settingsPath), "Opening legacy Build Settings or adding a duplicate should not write settings.");
        settings->Click(170, 45, {}, secondScene);
        settings->Click(20, 400, {}, {});
        Require(readSettings() == "version: 1\nscenes:\n  - " + secondGuid + "\n  - " + savedGuid + "\n",
            "Build Settings did not persist unique scene GUIDs in the selected order.");

        const auto reopened = makeSettings();
        reopened->ArrangeGeometry(SlateGeometry
        {
            .LocalSize =
            {
                600, 420,
            },
            .Origin =
            {
                10, 20,
            },
            .Scale = 2,
            .ClipRect =
            {
                10, 20, 1200, 840,
            },
        });
        std::vector<SlateColorRect> settingsDraws;
        SlatePaintContext settingsContext(settingsDraws, reopened->GetGeometry().GetVisibleBounds());
        reopened->PaintTree(settingsContext);
        Require(!reopened->HasPendingPaint(), "Build Settings cache did not settle.");
        reopened->Click(50, 170, {}, {});
        Require(reopened->HasPendingPaint(), "Build Settings selection did not invalidate drawing.");
        reopened->Click(380, 820, {}, {});
        Require(readSettings() == "version: 1\nscenes:\n  - " + savedGuid + "\n" && fs::exists(secondScene),
            "Build Settings did not remove the scene from the list while preserving the source asset.");
    }

    void VerifyDeformingMesh(const SharedPtr<Material>& material)
    {
        const auto skeleton = MakeShared<Skeleton>("852d23f0-d271-4eba-928d-9b5e3291d28d", u8"Skeleton",
            std::vector<SkeletonNode>
            {
                SkeletonNode
                {
                    .Parent = -1,
                    .Name = u8"Root",
                    .LocalPose = {},
                },
            });
        const auto normal = Vector3f(0.0f, 0.0f, 1.0f);
        const auto mesh = MakeShared<SkeletalMesh>("f7c09e93-a396-403e-82bf-6654ec7706d3", u8"Mesh", skeleton,
            SkeletalMeshData
            {
                .MeshNode = 0,
                .Geometry =
                {
                    .Positions =
                    {
                        Vector3f(-0.75f, -0.5f, -2.0f), Vector3f(0.75f, -0.5f, -2.0f), Vector3f(0.0f, 0.5f, -2.0f),
                    },
                    .Indices =
                    {
                        0, 1, 2,
                    },
                    .Normals =
                    {
                        normal, normal, normal,
                    },
                },
                .Tangents = {},
                .Influences = std::vector<SkeletalMeshInfluences>(3, SkeletalMeshInfluences
                {
                    .Joints = {},
                    .Weights = Vector4f(1.0f, 0.0f, 0.0f, 0.0f),
                }),
                .Joints =
                {
                    SkeletalMeshJoint
                    {
                        .Node = 0,
                        .InverseBind = Matrix4x4f::Identity(),
                    },
                },
                .Sections = {},
            });
        const auto scene = MakeShared<Scene>();
        const auto actor = scene->CreateActor<Actor>();
        const auto component = actor->AddComponent<SkeletalMeshComponent>();
        component->SetMesh(mesh);
        component->SetMaterial(material);
        component->SetClip(MakeShared<AnimationClip>("5c63bc07-34d2-41b4-be10-20182c81783f", u8"Translation",
            std::string(skeleton->GetGuid()), 1.0f, false, std::vector<AnimationTrack>
            {
                AnimationTrack
                {
                    .Node = 0,
                    .Positions =
                    {
                        AnimationKey<3>
                        {
                            .Time = 0.0f,
                            .Value = {},
                            .InSlope = {},
                            .OutSlope = {},
                        },
                        AnimationKey<3>
                        {
                            .Time = 1.0f,
                            .Value = Vector3f(2.0f, 0.0f, 0.0f),
                            .InSlope = {},
                            .OutSlope = {},
                        },
                    },
                    .Rotations = {},
                    .Scales = {},
                },
            }));

        constexpr uint32_t kExtent = 96;
        const Camera camera
        {
            .Projection = CameraProjection::Orthographic,
            .OrthographicHeight = 3.0f,
        };
        const RhiViewport viewport
        {
            0, 0, kExtent, kExtent,
        };
        const RhiViewport secondViewport
        {
            kExtent, 0, kExtent, kExtent,
        };
        const auto firstCameraActor = scene->CreateActor();
        const auto firstCamera = firstCameraActor->AddComponent<CameraComponent>(camera);
        const auto secondCamera = scene->CreateActor()->AddComponent<CameraComponent>(camera);
        const std::array views
        {
            OverlayView
            {
                .View = firstCamera->CreateRenderView(viewport),
                .ShowsSelectionOutline = true,
            },
            OverlayView
            {
                .View = secondCamera->CreateRenderView(secondViewport),
                .ShowsSelectionOutline = true,
            },
        };
        WindowRenderer renderer;
        renderer.InitializeOffscreen();
        const auto capture = [&]
        {
            return CaptureRenderFrame(kExtent * 2, kExtent, *scene, views, {}, actor.Get());
        };
        component->Tick(0.0f);
        const auto original = capture();
        const auto initial = renderer.RenderOffscreen(original);
        actor->SetActive(false);
        const auto empty = renderer.RenderOffscreen(capture());
        actor->SetActive(true);
        const auto sameView = [&](const auto& first, const auto& second, std::size_t index)
        {
            for (std::size_t y = 0; y < kExtent; ++y)
            {
                const auto offset = (y * 2 + index) * kExtent * 4;
                if (!std::ranges::equal(std::span(first).subspan(offset, kExtent * 4),
                    std::span(second).subspan(offset, kExtent * 4)))
                {
                    return false;
                }
            }
            return true;
        };
        component->SetViewVisibility(firstCamera, MeshViewVisibility::HiddenInCamera);
        const auto hiddenFrame = capture();
        const auto hidden = renderer.RenderOffscreen(hiddenFrame);
        Require(sameView(hidden, empty, 0) && sameView(hidden, initial, 1),
            "Hiding a skeletal mesh left pixels or outlines in its view, or changed the second view.");
        component->SetViewVisibility(secondCamera, MeshViewVisibility::HiddenInCamera);
        const auto retargeted = renderer.RenderOffscreen(capture());
        Require(sameView(retargeted, initial, 0) && sameView(retargeted, empty, 1) &&
            renderer.RenderOffscreen(hiddenFrame) == hidden,
            "Retargeting a camera rule did not affect the next capture, or changed a retained frame.");
        component->SetViewVisibility(firstCamera, MeshViewVisibility::OnlyInCamera);
        const auto cameraOnly = renderer.RenderOffscreen(capture());
        Require(sameView(cameraOnly, initial, 0) && sameView(cameraOnly, empty, 1),
            "A camera-only skeletal mesh leaked into the other view or changed colors.");
        scene->DestroyActor(firstCameraActor);
        Require(renderer.RenderOffscreen(capture()) == empty, "A destroyed camera retained its camera-only mesh.");
        component->SetViewVisibility(nullptr, MeshViewVisibility::Default);
        const Vector3f origin(0.0f, 0.0f, 0.0f);
        const Vector3f end(0.0f, 0.0f, -3.0f);
        Require(scene->PickMesh(origin, end) == actor.AsPtr(), "The initial skeletal pose was not pickable.");

        component->Tick(1.0f);
        const auto moved = renderer.RenderOffscreen(capture());
        Require(!scene->PickMesh(origin, end), "Picking still used the previous skeletal pose.");
        for (const auto& view : views)
        {
            const auto center = (kExtent * kExtent + view.View.GetViewport().X + kExtent / 2) * 4;
            Require(!std::ranges::equal(std::span(initial).subspan(center, 3), std::span(moved).subspan(center, 3)),
                "The new GPU-skinned pose was missing from one of the views.");
        }
        Require(renderer.RenderOffscreen(original) == initial, "A retained skeletal snapshot was overwritten.");
    }

    void VerifyReflectedSurfaceOverlays(WindowRenderer& renderer, const AssetRegistry& assets,
        const SharedRef<StaticMesh>& quad)
    {
        const auto scene = MakeShared<Scene>();
        const auto placeQuad = [&](const Vector3f& position, const Vector3f& scale)
        {
            const auto actor = scene->CreateActor();
            actor->GetTransform().Position = position;
            actor->GetTransform().Scale = scale;
            actor->AddComponent<StaticMeshComponent>()->SetMesh(quad);
            return actor;
        };
        placeQuad(Vector3f(0.0f, 1.0f, 0.0f), Vector3f(0.7f, 0.6f, 1.0f));
        placeQuad(Vector3f(-0.5f, 1.0f, 0.18f), Vector3f(0.48f, 0.6f, 1.0f));

        const auto mirror = scene->CreateActor();
        mirror->GetTransform().Scale = Vector3f(8.0f, 1.0f, 8.0f);
        const auto floor = mirror->AddComponent<StaticMeshComponent>();
        const auto polished = assets.LoadMaterial("339ec923-f8ad-4b7a-a747-82167d867986");
        floor->SetMesh(assets.LoadStaticMesh("4eefa7e1-241d-4041-9933-1c2694855894"));
        floor->SetMaterial(MakeShared<Material>(std::string(), String(u"Mirror"), polished->GetShader(),
            polished->GetValues(), SurfaceReflectance{.Roughness = 0.0f, .Metallic = 1.0f}));

        const auto shader = assets.LoadShader("4a7bf5de-fe0b-4c00-8da5-c674cb961633");
        const auto overlay = scene->CreateActor();
        overlay->GetTransform().Position = Vector3f(0.0f, 1.0f, 0.02f);
        overlay->GetTransform().Scale = Vector3f(0.6f, 0.45f, 1.0f);
        const SurfacePropertyValues values
        {
            std::array{1.0f, 1.0f, 1.0f, 1.0f},
            std::array{1.0f, 0.0f, 0.0f, 0.0f},
        };
        for (const bool green : {false, true})
        {
            // One straight-alpha TGA texel per layer. Both use the same triangles and depth.
            const std::array<uint8_t, 22> texture
            {
                0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 32, 0x28,
                0, static_cast<uint8_t>(green ? 255 : 0), static_cast<uint8_t>(green ? 0 : 255), 128,
            };
            const auto layer = overlay->AddComponent<StaticMeshComponent>();
            layer->SetMesh(quad);
            layer->SetMaterial(MakeShared<Material>(std::string(), String(u"Overlay"), shader, values,
                SurfaceReflectance(), std::nullopt, std::make_shared<ColorTexture>(ColorTexture
                {
                    .Guid = {},
                    .Pixels = Image::Decode(std::as_bytes(std::span(texture))),
                })));
        }
        constexpr uint32_t kSize = 96;
        const Camera camera
        {
            .Projection = CameraProjection::Orthographic,
            .OrthographicHeight = 4.5f,
        };
        Transformf pose;
        pose.Position = Vector3f(0.0f, 2.0f, 3.0f);
        pose.Rotation = Quaternionf::FromAxisAngle(Vector3f(1.0f, 0.0f, 0.0f), -0.7853982f);
        const std::array views
        {
            OverlayView{.View = camera.CreateRenderView(pose, RhiViewport{0, 0, kSize, kSize})},
        };
        const RenderSettings settings
        {
            .Shadows = ShadowMethod::None,
            .AmbientOcclusion = AmbientOcclusionMethod::None,
            .SmaaEnabled = false,
        };
        const auto render = [&]
        {
            return renderer.RenderOffscreen(CaptureRenderFrame(kSize, kSize, *scene, views, {}, nullptr, settings));
        };
        const auto sample = [](const std::vector<uint8_t>& frame, uint32_t x, uint32_t y)
        {
            const auto offset = (y * kSize + x) * 4;
            return std::array{frame[offset], frame[offset + 1], frame[offset + 2]};
        };
        const auto layered = render();
        overlay->SetActive(false);
        const auto opaque = render();
        for (const auto y : {18u, 48u})
        {
            const auto visible = sample(layered, 56, y);
            Require(visible[1] > visible[0] + 15 && visible[0] > visible[2] + 35,
                "The coincident red and green overlays must blend in order in both the camera and the mirror.");
            Require(sample(layered, 40, y) == sample(opaque, 40, y) && visible != sample(opaque, 56, y),
                "Opaque geometry must hide reflected and directly visible overlays.");
        }
    }

    void VerifyAutomaticExposure(WindowRenderer& renderer, const AssetRegistry& assets, const SharedRef<StaticMesh>& quad)
    {
        const auto scene = MakeShared<Scene>();
        const auto shader = assets.LoadMaterial("bd7dfc69-0839-4626-9bc9-11704ed4ad74")->GetShader();
        constexpr float kDark = 8.0f / 255.0f;
        constexpr float kBright = 128.0f / 255.0f;
        const auto values = [](float tint) -> SurfacePropertyValues
        {
            return SurfacePropertyValues
            {
                std::array{tint, tint, tint, 1.0f},
                std::array<float, 4>(),
            };
        };
        const auto createSurface = [&](float x, float tint)
        {
            const auto actor = scene->CreateActor();
            actor->GetTransform().Position = Vector3f(x, 0.0f, -3.0f);
            const auto mesh = actor->AddComponent<StaticMeshComponent>();
            mesh->SetMesh(quad);
            const auto material = MakeShared<Material>(std::string(), String(u"Exposure fixture"), shader, values(tint));
            mesh->SetMaterial(material);
            return material;
        };
        const auto left = createSurface(-3.0f, kDark);
        const auto right = createSurface(3.0f, kBright);

        const Camera camera
        {
            .Projection = CameraProjection::Orthographic,
            .OrthographicHeight = 1.5f,
        };
        const auto createView = [&](float x, uint32_t leftEdge, uint8_t slot)
        {
            Transformf pose;
            pose.Position = Vector3f(x, 0.0f, 0.0f);
            return OverlayView
            {
                .View = camera.CreateRenderView(pose, RhiViewport(leftEdge, 4, 32, 32)),
                .ExposureSlot = slot,
            };
        };
        std::array views
        {
            createView(-3.0f, 3, 0), createView(3.0f, 39, 1),
        };
        RenderSettings settings
        {
            .Shadows = ShadowMethod::None,
            .AmbientOcclusion = AmbientOcclusionMethod::None,
            .Reflections = ReflectionMethod::None,
            .SmaaEnabled = false,
            .ToneMapping =
            {
                .Method = ToneMappingMethod::Clamp,
                .Exposure = ExposureMode::Manual,
                .ExposureStops = 0.5f,
            },
            .Bloom =
            {
                .Enabled = false,
            },
        };
        const auto render = [&](float seconds, uint32_t width = 72)
        {
            const auto frame = CaptureRenderFrame(width, 40, *scene, views, {}, nullptr, settings, seconds);
            const auto pixels = renderer.RenderOffscreen(frame);
            return std::array<int, 2>
            {
                pixels[(20 * width + 19) * 4], pixels[(20 * width + 55) * 4],
            };
        };

        const auto manual = render(0.0f);
        settings.ToneMapping.Exposure = ExposureMode::Automatic;
        Require(render(0.0f) == manual, "Auto exposure must start from the manual exposure.");
        const auto first = render(0.25f);
        const auto adapted = render(0.25f);
        Require(first[0] > manual[0] && adapted[0] > first[0] && adapted[0] < 118 &&
                first[1] < manual[1] && adapted[1] < first[1] && adapted[1] > 118,
            "Bright and dark views must adapt independently without jumping to the target.");

        settings.SmaaEnabled = true;
        std::swap(views[0], views[1]);
        const auto resized = render(0.0f, 88);
        Require(std::abs(resized[0] - adapted[0]) <= 1 && std::abs(resized[1] - adapted[1]) <= 1,
            "Resizing or reordering views lost their exposure history.");
        settings.SmaaEnabled = false;
        left->SetSurface(shader, values(kBright), {});
        right->SetSurface(shader, values(kDark), {});
        const auto switched = render(0.0f);
        const auto settling = render(0.25f);
        Require(switched[0] > manual[1] && switched[1] < manual[0] &&
                settling[0] < switched[0] && settling[1] > switched[1],
            "Auto exposure did not retain and then adapt from the previous illumination.");
        std::cout << "Auto exposure pixel levels (dark/bright): "
            << manual[0] << '/' << manual[1] << " -> " << first[0] << '/' << first[1]
            << " -> " << adapted[0] << '/' << adapted[1] << '\n';

        settings.ToneMapping.Exposure = ExposureMode::Manual;
        const std::array reversed
        {
            manual[1], manual[0],
        };
        Require(render(0.0f) == reversed, "Manual mode did not restore the configured exposure.");
        settings.ToneMapping.Exposure = ExposureMode::Automatic;
        Require(render(0.0f) == reversed, "Re-enabling auto exposure reused stale history.");
        views[0].SnapExposure = true;
        views[1].SnapExposure = true;
        const auto immediate = render(0.0f);
        Require(std::abs(immediate[0] - 118) <= 1 && std::abs(immediate[1] - 118) <= 1,
            "A single editor redraw did not resolve both views to the target exposure.");
    }

    void VerifyLensFlare(WindowRenderer& renderer, const SharedRef<StaticMesh>& quad)
    {
        constexpr uint32_t kSize = 96;
        const auto scene = MakeShared<Scene>();
        const auto blocker = scene->CreateActor();
        auto& transform = blocker->GetTransform();
        transform.Scale = Vector3f(0.20f, 0.16f, 1.0f);
        blocker->AddComponent<StaticMeshComponent>()->SetMesh(quad);

        const Camera camera
        {
            .Projection = CameraProjection::Orthographic,
            .OrthographicHeight = 3.0f,
        };
        const std::array views
        {
            OverlayView{.View = camera.CreateRenderView(Transformf(), RhiViewport{0, 0, kSize, kSize})},
            OverlayView
            {
                .View = camera.CreateRenderView(Transformf{.Position = Vector3f(4.0f, 0.0f, 0.0f)},
                    RhiViewport{kSize, 0, kSize, kSize}),
            },
        };
        RenderSettings settings
        {
            .Shadows = ShadowMethod::None,
            .AmbientOcclusion = AmbientOcclusionMethod::None,
            .Reflections = ReflectionMethod::None,
            .SmaaEnabled = false,
            .ToneMapping =
            {
                .Exposure = ExposureMode::Manual,
            },
            .Bloom =
            {
                .Enabled = false,
            },
        };
        const DirectionalLight light
        {
            .TowardLight = Vector3f(0.25f, 0.20f, -1.0f).Normalized(),
            .Radiance = Vector3f(1.0f),
        };
        const auto render = [&](bool enabled)
        {
            settings.LensFlare.Enabled = enabled;
            auto frame = CaptureRenderFrame(kSize * 2, kSize, *scene, views, {}, nullptr, settings);
            frame.Light = light;
            const auto pixels = renderer.RenderOffscreen(frame);
            // Sample the primary halo below the sun, outside the blocker in both views.
            constexpr auto kSample = (39 * kSize * 2 + 69) * 4;
            return std::array<int, 2>{pixels[kSample], pixels[kSample + kSize * 4]};
        };

        blocker->SetActive(false);
        const auto off = render(false);
        const auto visible = render(true);
        settings.LensFlare.Intensity = 2.0f;
        const auto stronger = render(true);
        settings.LensFlare.Intensity = 1.0f;

        blocker->SetActive(true);
        transform.Position = Vector3f(0.85f, 0.52f, -2.0f);
        const auto partial = render(true);
        transform.Position[0] = 0.65f;
        const auto blocked = render(true);
        std::cout << "Lens flare pixel levels (off/blocked/partial/visible/strong): " << off[0] << '/'
            << blocked[0] << '/' << partial[0] << '/' << visible[0] << '/' << stronger[0] << '\n';
        Require(visible[0] > partial[0] && partial[0] > blocked[0] && blocked[0] == off[0] && stronger[0] > visible[0],
            "Lens flare must scale with intensity and fade through partial to full sun occlusion.");
        Require(visible[1] > off[1] && partial[1] == visible[1] && blocked[1] == visible[1],
            "Occlusion in one view must not affect another view's lens flare.");

        settings.SmaaEnabled = true;
        const auto manual = render(true);
        settings.ToneMapping.Exposure = ExposureMode::Automatic;
        const auto automatic = render(true);
        Require(manual == automatic, "Lens flare must use the same exposure as the scene before SMAA.");
    }

    void VerifyBloom(WindowRenderer& renderer, const SharedRef<StaticMesh>& quad)
    {
        constexpr uint32_t kFrameWidth = 197;
        constexpr uint32_t kFrameHeight = 103;
        const auto scene = MakeShared<Scene>();
        const auto highlight = scene->CreateActor();
        highlight->GetTransform().Position = Vector3f(1.17f, 0.0f, -2.0f);
        highlight->GetTransform().Scale = Vector3f(0.23f, 0.23f, 1.0f);
        highlight->AddComponent<StaticMeshComponent>()->SetMesh(quad);
        const Camera camera
        {
            .Projection = CameraProjection::Orthographic,
            .OrthographicHeight = 3.0f,
        };
        const std::array views
        {
            OverlayView{.View = camera.CreateRenderView(Transformf(), RhiViewport(3, 4, 95, 95))},
            OverlayView
            {
                .View = camera.CreateRenderView(Transformf{.Position = Vector3f(4.0f, 0.0f, 0.0f)},
                    RhiViewport(98, 4, 93, 95)),
            },
        };
        const std::array overlay
        {
            SlateColorRect
            {
                .X = 91,
                .Y = 56,
                .Width = 4,
                .Height = 4,
                .Color = {0.25f, 0.50f, 0.75f, 1.0f},
            },
        };
        const RenderSettings settings
        {
            .Shadows = ShadowMethod::None,
            .AmbientOcclusion = AmbientOcclusionMethod::None,
            .Reflections = ReflectionMethod::None,
            .SmaaEnabled = false,
            .ToneMapping =
            {
                .Exposure = ExposureMode::Manual,
            },
            .Bloom =
            {
                .Enabled = false,
            },
        };
        auto frame = CaptureRenderFrame(kFrameWidth, kFrameHeight, *scene, views, overlay, nullptr, settings);
        frame.Light = DirectionalLight
        {
            .TowardLight = Vector3f(0.0f, 0.0f, 1.0f),
            .Radiance = Vector3f(4.0f),
        };
        const auto red = [](const std::vector<uint8_t>& pixels, uint32_t x, uint32_t y) -> int
        {
            return pixels[(y * kFrameWidth + x) * 4];
        };

        const auto off = renderer.RenderOffscreen(frame);
        frame.Settings.Bloom.Enabled = true;
        const auto on = renderer.RenderOffscreen(frame);
        frame.Settings.Bloom.Intensity = 0.9f;
        const auto stronger = renderer.RenderOffscreen(frame);
        const auto near = red(on, 96, 51) - red(off, 96, 51);
        const auto distant = red(on, 57, 51) - red(off, 57, 51);
        std::cout << "Bloom halo increments (near/far/stronger): " << near << '/' << distant << '/'
            << red(stronger, 96, 51) - red(off, 96, 51) << '\n';
        Require(red(off, 87, 51) > 235 && near > 3 && near > distant && red(stronger, 96, 51) > red(on, 96, 51),
            "HDR bloom must spread beyond the bright pixels, fade with distance, and scale with intensity.");
        for (uint32_t y = 4; y < 99; ++y)
        {
            const auto start = (y * kFrameWidth + 98) * 4;
            const auto end = start + 93 * 4;
            Require(std::equal(stronger.begin() + start, stronger.begin() + end, off.begin() + start),
                "Bloom crossed into an adjacent view with an odd-sized viewport.");
        }
        Require(red(on, 93, 57) == red(off, 93, 57), "Bloom affected the Slate overlay.");

        frame.Settings.Bloom.Intensity = 0.0f;
        Require(renderer.RenderOffscreen(frame) == off, "Zero-intensity Bloom changed the output.");
        frame.Settings.Bloom.Intensity = 0.3f;
        frame.Settings.ToneMapping.Exposure = ExposureMode::Automatic;
        Require(renderer.RenderOffscreen(frame) == on, "Bloom did not use the seeded auto exposure.");
    }

    void VerifyDynamicMesh(WindowRenderer& renderer, bool compute)
    {
        constexpr uint32_t kRows = 24;
        constexpr uint32_t kSize = 96;
        std::vector<DynamicMeshSection> sections(2);
        for (uint32_t side = 0; side < 2; ++side)
        {
            auto& section = sections[side];
            section.PreferCompute = compute;
            auto& mesh = section.Geometry;
            for (uint32_t row = 0; row <= kRows; ++row)
            {
                for (uint32_t x = 0; x < 2; ++x)
                {
                    section.SourceVertexIds.push_back(3 * row + side + x);
                    mesh.Positions.emplace_back(float(side + x) - 1, float(row) / 12 - 1, -4.0f);
                    mesh.Uv0.emplace_back(float(x), float(row) / kRows);
                }
                if (row)
                {
                    const auto i = 2 * (row - 1);
                    mesh.Indices.insert(mesh.Indices.end(), {i, i + 1, i + 2, i + 1, i + 3, i + 2});
                }
            }
        }

        const auto scene = MakeShared<Scene>();
        const auto surface = MakeShared<DynamicMeshSurface>(sections);
        const auto actor = scene->CreateActor();
        const auto left = actor->AddComponent<StaticMeshComponent>();
        const auto right = actor->AddComponent<StaticMeshComponent>();
        left->SetDynamicMesh(surface, 0);
        right->SetDynamicMesh(surface, 1);
        const Camera camera
        {
            .Projection = CameraProjection::Orthographic,
            .OrthographicHeight = 2.4f,
        };
        const std::array views
        {
            OverlayView{.View = camera.CreateRenderView(Transformf(), RhiViewport{0, 0, kSize, kSize})},
        };
        const bool rays = renderer.SupportsRayTracing();
        const auto capture = [&]
        {
            auto frame = CaptureRenderFrame(kSize, kSize, *scene, views, {}, nullptr, RenderSettings
            {
                .Shadows = rays ? ShadowMethod::RayTraced8 : ShadowMethod::None,
                .AmbientOcclusion = AmbientOcclusionMethod::None,
                .Reflections = ReflectionMethod::None,
                .SmaaEnabled = false,
                .ToneMapping = {.Method = ToneMappingMethod::Clamp},
                .Bloom = {.Enabled = false},
            });
            frame.Light.TowardLight = Vector3f(1, 0, 0.35f).Normalized();
            frame.Light.Radiance = Vector3f(1.0f);
            return frame;
        };
        const auto& profiler = renderer.GetGpuProfiler();
        profiler->SetEnabled(true);
        const auto original = capture();
        const auto flat = renderer.RenderOffscreen(original);
        const auto initial = profiler->Read();
        auto expired = surface->BeginUpdate();
        auto change = surface->BeginUpdate();
        // Only the left section moves. The right shares two affected normals.
        change.SetPositions(std::array{DynamicMeshPositionEdit{9, Vector3f(-1, -0.75f, -3.4f)}});
        Require(change.Commit() && !expired.Commit(), "Stale dynamic update was accepted.");
        const auto neighbor = surface->GetSection(1);
        Require(neighbor->PositionRevision == 1 && neighbor->Revision == 2 &&
            neighbor->Pages.back() == original.Meshes[1].Dynamic->Pages.back(),
            "A normal-only edit should retain the neighboring section's positions and untouched pages.");
        Require(renderer.RenderOffscreen(capture()) != flat, "Dynamic mesh edit did not change the frame.");
        const auto outer = profiler->Read();

        // Skip one submission, overwrite an absolute height, and edit another page.
        auto move = surface->BeginUpdate();
        move.SetPositions(std::array{DynamicMeshPositionEdit{61, Vector3f(0, 0.6f, -3.25f)}});
        move.SetHeights(std::array{HeightFieldEdit{61, 0.62f}});
        Require(move.Commit(), "Dynamic position update failed.");
        auto finish = surface->BeginUpdate();
        finish.SetHeights(std::array{HeightFieldEdit{61, 0.66f}, HeightFieldEdit{7, -0.84f}});
        Require(finish.Commit(), "Dynamic height update failed.");
        const auto saved = capture();
        const auto beforeInvalid = surface->GetSection(0);
        auto invalid = surface->BeginUpdate();
        invalid.SetHeights(std::array{HeightFieldEdit{7, 0.2f}, HeightFieldEdit{999, -2.0f}});
        bool rejected = false;
        try
        {
            invalid.Commit();
        }
        catch (const std::invalid_argument&)
        {
            rejected = true;
        }
        Require(rejected && surface->GetSection(0) == beforeInvalid, "Invalid transaction partially published.");
        const auto moved = renderer.RenderOffscreen(saved);
        const auto seam = profiler->Read();
        Require(moved == renderer.RenderOffscreen(capture()), "Cached dynamic mesh changed.");
        const auto paused = profiler->Read();
        if (PLATFORM_WINDOWS)
        {
            Require(initial.Preparation && initial.Preparation->MeshMisses == 2 &&
                initial.Preparation->BuffersCreated == 2 && initial.Preparation->BufferBytes > 0 &&
                initial.Preparation->PipelineCreateMs && initial.Preparation->VertexExpansionMs &&
                initial.Preparation->GraphicsPsoMs && initial.Preparation->ComputePsoMs.has_value() == compute,
                "Missing initial mesh preparation.");
            Require(seam.Preparation && seam.Preparation->VertexUpdateMs && !seam.Preparation->MeshMissMs &&
                paused.Preparation && paused.Preparation->MeshHits >= 2 && !paused.Preparation->VertexUpdateMs &&
                !paused.Preparation->BufferCreateMs && !paused.Preparation->MeshMisses &&
                paused.Preparation->DrawCommandsMs && paused.Preparation->MeshRecordMs &&
                paused.Preparation->RecordFrameMs &&
                *paused.Preparation->RecordFrameMs >= *paused.Preparation->MeshRecordMs,
                "Mesh preparation leaked across revisions.");
            Require(!rays || (initial.RayCacheReplaceMs && !paused.RayCacheReplaceMs),
                "Ray scene replacement should be absent on a cached frame.");
            Require(paused.SampleNumber == seam.SampleNumber + 1 && paused.PixelReadback &&
                paused.PixelReadback->Bytes == moved.size() && paused.PixelReadback->CopyMs >= 0.0 &&
                paused.PixelReadback->TotalMs >= paused.PixelReadback->CopyMs && paused.SlotReleaseMs,
                "Readback must accompany exactly one completed sample.");
            std::cout << "Dynamic mesh compute " << compute << ", edits " << seam.DynamicMeshComputeEdits
                << ", bytes initial/outer/seam/idle " << initial.DynamicMeshUploadBytes << '/'
                << outer.DynamicMeshUploadBytes << '/' << seam.DynamicMeshUploadBytes << '/' << paused.DynamicMeshUploadBytes
                << ", BLAS builds/refits " << initial.DynamicMeshBlasBuilds << '/' << outer.DynamicMeshBlasRefits
                << '/' << seam.DynamicMeshBlasRefits << ", rays " << rays << '\n';
            Require((outer.DynamicMeshComputeEdits > 0) == compute && (seam.DynamicMeshComputeEdits > 0) == compute &&
                paused.DynamicMeshComputeEdits == 0 && initial.DynamicMeshComputeEdits == 0,
                "Expected the selected dynamic mesh path only on edits.");
            Require(!compute || (outer.DynamicMeshUploadBytes < 3328 && seam.DynamicMeshUploadBytes < 7488),
                "Sparse fan updates exceeded CPU page copies.");
            Require(initial.DynamicMeshInitializations == 2 && outer.DynamicMeshUploadBytes > 0 &&
                outer.DynamicMeshUploadBytes < initial.DynamicMeshUploadBytes && seam.DynamicMeshInitializations == 0 &&
                seam.DynamicMeshUploadBytes < initial.DynamicMeshUploadBytes && paused.DynamicMeshUploadBytes == 0,
                "Expected partial uploads and zero unchanged mesh work.");
            Require(!rays || (initial.DynamicMeshBlasBuilds == 2 && outer.DynamicMeshBlasRefits == 1 &&
                outer.DynamicMeshBlasBuilds == 0 && seam.DynamicMeshBlasRefits == 2 && seam.DynamicMeshBlasBuilds == 0 &&
                paused.DynamicMeshBlasRefits == 0 && paused.DynamicMeshBlasBuilds == 0 && paused.RaySurfaceUploadBytes == 0),
                "BLAS updates must follow moved positions, not normal changes.");
        }

        // Compare against a fresh expansion, including all copies on both sides of the UV seam.
        sections[0].Geometry.Positions[6][2] = -3.4f;
        for (uint32_t side = 0; side < 2; ++side)
        {
            sections[side].Geometry.Positions[41 - side] = Vector3f(0, 0.66f, -3.25f);
            sections[side].Geometry.Positions[5 - side][1] = -0.84f;
        }
        const auto reference = MakeShared<DynamicMeshSurface>(sections);
        for (uint32_t side = 0; side < 2; ++side)
        {
            const auto actual = surface->GetSection(side);
            const auto expected = reference->GetSection(side);
            for (std::size_t i = 0; i < actual->Pages.size(); ++i)
            {
                Require(actual->Pages[i]->Positions == expected->Pages[i]->Positions &&
                    actual->Pages[i]->Normals == expected->Pages[i]->Normals,
                    "Accumulated positions or area-weighted normals disagree with a fresh expansion.");
            }
        }
        left->SetDynamicMesh(reference, 0);
        right->SetDynamicMesh(reference, 1);
        Require(moved == renderer.RenderOffscreen(capture()), "Partial mesh disagrees with full reconstruction.");
        Require(renderer.RenderOffscreen(original) == flat && renderer.RenderOffscreen(saved) == moved,
            "Captured mesh data changed after publication or replay.");

        left->SetDynamicMesh(surface, 0);
        right->SetDynamicMesh(surface, 1);
        auto replace = surface->BeginUpdate();
        auto& mesh = sections[0].Geometry;
        mesh.Positions.emplace_back(-0.5f, -0.98f, -4.0f);
        mesh.Uv0.emplace_back(0.5f, 0.01f);
        sections[0].SourceVertexIds.push_back(1000);
        const auto extra = static_cast<uint32_t>(mesh.Positions.size() - 1);
        mesh.Indices.erase(mesh.Indices.begin(), mesh.Indices.begin() + 3);
        mesh.Indices.insert(mesh.Indices.end(), {0, 1, extra, 1, 2, extra, 2, 0, extra});
        replace.ReplaceSection(0, std::move(sections[0]));
        replace.SetHeights(std::array{HeightFieldEdit{1000, -0.97f}});
        Require(replace.Commit(), "Combined topology and height update failed.");
        const auto refinedSection = surface->GetSection(0);
        const auto last = refinedSection->Source->Geometry.Indices.size() - 1;
        Require(refinedSection->Pages.back()->Positions[last % DynamicMeshPage::kSize][1] == -0.97f,
            "The new vertex did not receive its edit in the topology transaction.");
        (void)renderer.RenderOffscreen(capture());
        const auto refined = profiler->Read();
        Require(!PLATFORM_WINDOWS || (refined.DynamicMeshInitializations == 1 && (!rays ||
            (refined.DynamicMeshBlasBuilds == 1 && refined.DynamicMeshBlasRefits == 0))),
            "Refinement should rebuild only one section.");
        profiler->SetEnabled(false);
    }

    void VerifyProjectedDecals(WindowRenderer& renderer, const SharedRef<StaticMesh>& quad)
    {
        constexpr uint32_t kSize = 96;
        const auto scene = MakeShared<Scene>();
        const auto ground = scene->CreateActor();
        ground->GetTransform().Position[2] = -4.0f;
        const auto receiver = ground->AddComponent<StaticMeshComponent>();
        receiver->SetMesh(quad);
        const auto rock = scene->CreateActor();
        rock->GetTransform().Position[2] = -3.75f;
        rock->GetTransform().Scale = Vector3f(0.12f, 0.16f, 1.0f);
        rock->AddComponent<StaticMeshComponent>()->SetMesh(quad);
        const auto decal = scene->CreateActor()->AddComponent<ProjectedDecalComponent>();
        decal->SetReceiver(receiver);
        auto projection = Transformf
        {
            .Position = Vector3f(0.0f, 0.0f, -4.0f),
            .Scale = Vector3f(0.6f, 0.55f, 0.65f),
        };
        Require(decal->SetProjection(projection), "Could not set the decal projection.");

        constexpr std::array<uint8_t, 26> tga
        {
            0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 1, 0, 32, 0x28,
            255, 255, 255, 0, 255, 255, 255, 255,
        };
        decal->SetMaterial(ProjectedDecalMaterial
        {
            .Tint = Vector4f(0.0f, 1.0f, 1.0f, 1.0f),
            .Texture = std::make_shared<ColorTexture>(ColorTexture
            {
                .Guid = {},
                .Pixels = Image::Decode(std::as_bytes(std::span(tga))),
            }),
        });
        const Camera orthographic
        {
            .Projection = CameraProjection::Orthographic,
            .OrthographicHeight = 3.0f,
        };
        const std::array views
        {
            OverlayView{.View = orthographic.CreateRenderView(Transformf(), RhiViewport{0, 0, kSize, kSize})},
            OverlayView{.View = Camera().CreateRenderView(Transformf(), RhiViewport{kSize, 0, kSize, kSize})},
        };
        const RenderSettings settings
        {
            .Shadows = ShadowMethod::None,
            .AmbientOcclusion = AmbientOcclusionMethod::None,
            .Reflections = ReflectionMethod::None,
            .SmaaEnabled = false,
            .ToneMapping = {.Method = ToneMappingMethod::Clamp},
            .Bloom = {.Enabled = false},
        };
        const auto capture = [&]
        {
            return CaptureRenderFrame(kSize * 2, kSize, *scene, views, {}, nullptr, settings);
        };
        const auto pixel = [](const std::vector<uint8_t>& pixels, uint32_t x)
        {
            const auto offset = (48 * kSize * 2 + x) * 4;
            return std::array{pixels[offset], pixels[offset + 1], pixels[offset + 2]};
        };

        {
            auto options = settings;
            options.Shadows = ShadowMethod::RayTraced8;
            options.AmbientOcclusion = AmbientOcclusionMethod::RayTraced8;
            options.Reflections = ReflectionMethod::RayTraced;
            const auto draw = [&]
            {
                return renderer.RenderOffscreen(CaptureRenderFrame(kSize * 2, kSize, *scene, views, {}, nullptr, options));
            };
            const auto& profiler = renderer.GetGpuProfiler();
            profiler->SetEnabled(true);
            const auto component = rock->GetComponent<StaticMeshComponent>();
            const auto included = draw();
            const auto initial = profiler->Read();
            component->SetVisibleInRayTracing(false);
            const auto direct = draw();
            const auto excluded = profiler->Read();
            rock->SetActive(false);
            const auto hidden = draw();
            rock->SetActive(true);
            Require(pixel(hidden, 48) != pixel(direct, 48) && draw() == direct,
                "Opaque ray exclusion changed direct visibility or decal occlusion.");
            const auto reused = profiler->Read();
            component->SetVisibleInRayTracing(true);
            Require(draw() == included, "Restoring an opaque ray caster changed the frame.");
            const auto restored = profiler->Read();
            if (PLATFORM_WINDOWS && renderer.SupportsRayTracing())
            {
                Require(initial.RayInstanceCount == 2 && excluded.RayInstanceCount == 1 &&
                    reused.RayInstanceCount == 1 && reused.RaySurfaceUploadBytes == 0 &&
                    !reused.Milliseconds[GpuPassIndex(RhiGpuPass::TopLevel)] &&
                    restored.RayInstanceCount == 2 && restored.RaySurfaceUploadBytes > 0,
                    "Opaque ray visibility did not preserve the remaining TLAS and surface rows.");
            }
            else if (!renderer.SupportsRayTracing())
            {
                Require(included == direct, "Ray exclusion changed the non-RT fallback.");
            }
            std::cout << "Opaque RT visibility " << initial.RayInstanceCount << '/' << excluded.RayInstanceCount
                << '/' << reused.RayInstanceCount << '/' << restored.RayInstanceCount << ", reuse/restore bytes "
                << reused.RaySurfaceUploadBytes << '/' << restored.RaySurfaceUploadBytes << '\n';
            profiler->SetEnabled(false);
        }
        const auto textured = renderer.RenderOffscreen(capture());
        decal->SetEnabled(false);
        const auto baseline = renderer.RenderOffscreen(capture());
        Require(pixel(textured, 36) == pixel(baseline, 36) && pixel(textured, 48) == pixel(baseline, 48) &&
            pixel(textured, 73) == pixel(baseline, 73) && pixel(textured, 62)[1] > 210 && pixel(textured, 155)[1] > 210,
            "Projected UV, opaque receiver occlusion, or volume clipping disagrees with the scene in two views.");

        decal->SetEnabled(true);
        auto sloped = *quad->GetData();
        for (auto& position : sloped.Positions)
        {
            position[2] = -0.25f + position[0] * 0.12f;
        }
        receiver->SetMesh(MakeShared<StaticMesh>(std::move(sloped)));
        decal->SetMaterial(ProjectedDecalMaterial{.Tint = Vector4f(0.0f, 1.0f, 0.0f, 0.5f)});
        projection.Position[0] = 0.3f;
        projection.Scale[0] = 0.28f;
        Require(decal->SetProjection(projection), "Could not move and resize the decal.");
        const auto saved = capture();
        const auto lowered = renderer.RenderOffscreen(saved);
        Require(pixel(lowered, 61)[1] > 155 && pixel(lowered, 61)[1] < 235 &&
            pixel(lowered, 61)[2] < pixel(textured, 61)[2], "The replacement sloped mesh lost the resized decal and opacity.");

        Require(ground->RemoveComponent(receiver) && capture().Decals.empty() && renderer.RenderOffscreen(saved) == lowered,
            "Removing the receiver invalidated or retargeted a previously captured decal.");
        std::cout << "Projected decals follow the current receiver and keep previous frames immutable.\n";
    }

    void VerifyBuiltInWater(WindowRenderer& renderer, const AssetRegistry& assets)
    {
        const auto prototype = assets.LoadMaterial("5c4022d4-70f0-493b-aad3-2fab8697864b");
        const auto shader = prototype->GetShader();
        const auto clock = shader->GetSceneTimeBinding();
        Require(clock && clock->ScaleSlot, "Water must bind both a scene clock and a per-material scale.");
        const auto properties = shader->GetProperties();
        const auto set = [&](SurfacePropertyValues& values, std::string_view name, std::array<float, 4> value)
        {
            const auto property = std::ranges::find(properties, name, &SurfaceProperty::Name);
            Require(property != properties.end(), "The Water schema is missing a test input.");
            values[static_cast<std::size_t>(property - properties.begin())] = value;
        };
        auto lake = prototype->GetValues();
        auto pool = lake;
        set(lake, "WaterUvScale", {4.0f, 4.0f});
        set(lake, "Swell1", {0.13f, 2.0f, 30.0f, 0.6f});
        set(lake, "TimeScale", {2.0f});
        set(lake, "PhaseOffsetSeconds", {0.25f});
        set(pool, "WaterUvScale", {4.0f, 4.0f});
        set(pool, "SwellDisplacementScale", {0.0f});
        set(pool, "RippleStrength", {1.65f});
        set(pool, "RefractionStrength", {1.4f});
        set(pool, "AbsorptionRgb", {0.36f, 0.20f, 0.14f});
        set(pool, "TimeScale", {0.0f});
        set(pool, "PhaseOffsetSeconds", {0.5f});

        StaticMeshData grid;
        constexpr uint32_t kSteps = 24;
        for (uint32_t z = 0; z <= kSteps; ++z)
        {
            for (uint32_t x = 0; x <= kSteps; ++x)
            {
                const float u = static_cast<float>(x) / kSteps;
                const float v = static_cast<float>(z) / kSteps;
                grid.Positions.emplace_back(4.0f * u - 2.0f, 0.0f, 4.0f * v - 2.0f);
                grid.Uv0.emplace_back(u, v);
                if (x < kSteps && z < kSteps)
                {
                    const uint32_t corner = z * (kSteps + 1) + x;
                    grid.Indices.insert(grid.Indices.end(),
                        {corner, corner + kSteps + 1, corner + 1, corner + 1, corner + kSteps + 1, corner + kSteps + 2});
                }
            }
        }
        const auto waterMesh = MakeShared<StaticMesh>(std::move(grid));
        const auto scene = MakeShared<Scene>();
        const auto addMesh = [&](const SharedRef<StaticMesh>& mesh, Vector3f position,
            Vector3f scale = Vector3f(1.0f, 1.0f, 1.0f))
        {
            const auto actor = scene->CreateActor();
            actor->GetTransform().Position = position;
            actor->GetTransform().Scale = scale;
            const auto component = actor->AddComponent<StaticMeshComponent>();
            component->SetMesh(mesh);
            return component;
        };
        const auto lakeMesh = addMesh(waterMesh, Vector3f(-2.05f, 0.0f, 0.0f));
        const auto poolMesh = addMesh(waterMesh, Vector3f(2.05f, 0.0f, 0.0f));
        const auto lakeMaterial = MakeShared<Material>(std::string(), String(u"Lake"), shader, lake, prototype->GetReflectance());
        const auto poolMaterial = MakeShared<Material>(std::string(), String(u"Pool"), shader, pool, prototype->GetReflectance());
        lakeMesh->SetMaterial(lakeMaterial);
        poolMesh->SetMaterial(poolMaterial);

        const auto box = assets.LoadStaticMesh("149344ad-a87f-45c9-bdf5-56beae41e9f6");
        const auto sphere = assets.LoadStaticMesh("6817a6ba-433f-498b-92cf-97ea454fc1dd");
        const auto unlit = assets.LoadMaterial("bd7dfc69-0839-4626-9bc9-11704ed4ad74")->GetShader();
        const auto ground = MakeShared<Material>(std::string(), String(u"Ground"), unlit,
            SurfacePropertyValues{{0.18f, 0.12f, 0.08f, 1.0f}});
        const auto tile = MakeShared<Material>(std::string(), String(u"Tile"), unlit,
            SurfacePropertyValues{{0.12f, 0.48f, 0.62f, 1.0f}});
        addMesh(box, Vector3f(0.0f, -0.70f, 0.0f), Vector3f(8.4f, 0.1f, 4.1f))->SetMaterial(ground);
        for (uint32_t index = 0; index < 6; ++index)
        {
            addMesh(box, Vector3f(0.40f + 0.62f * index, -0.52f, 0.0f), Vector3f(0.29f, 0.1f, 3.7f))->SetMaterial(tile);
        }
        const auto shore = MakeShared<StaticMesh>(StaticMeshData
        {
            .Positions =
            {
                Vector3f(-4.0f, 0.32f, -1.0f), Vector3f(-2.9f, -0.36f, -1.0f),
                Vector3f(-4.0f, 0.32f, 1.0f), Vector3f(-2.9f, -0.36f, 1.0f),
            },
            .Indices = {0, 2, 1, 1, 2, 3},
        });
        addMesh(shore, Vector3f(0.0f))->SetMaterial(ground);
        addMesh(box, Vector3f(-2.15f, 0.0f, 0.1f), Vector3f(0.48f, 0.65f, 0.8f))->SetMaterial(ground);
        addMesh(sphere, Vector3f(-0.86f, -0.03f, -0.18f), Vector3f(0.63f, 0.72f, 0.63f))->SetMaterial(ground);
        const auto sun = scene->CreateActor();
        sun->GetTransform().Rotation = Quaternionf::FromAxisAngle(Vector3f(1.0f, 0.0f, 0.0f), -std::numbers::pi_v<float> / 2.0f);
        const auto light = sun->AddComponent<DirectionalLightComponent>();

        constexpr uint32_t kExtent = 128;
        const Camera camera
        {
            .Projection = CameraProjection::Orthographic,
            .OrthographicHeight = 8.4f,
        };
        const auto view = [&](float pitch)
        {
            return OverlayView{.View = camera.CreateRenderView(Transformf
            {
                .Position = Vector3f(0.0f, -6.0f * std::sin(pitch), 6.0f * std::cos(pitch)),
                .Rotation = Quaternionf::FromAxisAngle(Vector3f(1.0f, 0.0f, 0.0f), pitch),
            }, RhiViewport{0, 0, kExtent, kExtent})};
        };
        RenderSettings settings
        {
            .Shadows = ShadowMethod::None,
            .AmbientOcclusion = AmbientOcclusionMethod::None,
            .Reflections = ReflectionMethod::None,
            .SmaaEnabled = false,
            .ToneMapping = {.Method = ToneMappingMethod::Clamp},
            .Bloom = {.Enabled = false},
        };
        const auto capture = [&](const OverlayView& selectedView)
        {
            return CaptureRenderFrame(kExtent, kExtent, *scene, std::span(&selectedView, 1), {}, nullptr, settings);
        };
        const auto pixelsChanged = [](const auto& first, const auto& second, uint32_t minX, uint32_t maxX)
        {
            std::size_t changed = 0;
            for (uint32_t y = 0; y < kExtent; ++y)
            {
                for (uint32_t x = minX; x < maxX; ++x)
                {
                    const auto offset = (y * kExtent + x) * 4;
                    const int difference = std::abs(int(first[offset]) - second[offset]) +
                        std::abs(int(first[offset + 1]) - second[offset + 1]) +
                        std::abs(int(first[offset + 2]) - second[offset + 2]);
                    changed += difference > 5;
                }
            }
            return changed;
        };

        auto overhead = view(-std::numbers::pi_v<float> / 2.0f);
        const auto oblique = view(-0.48f);
        for (const auto method : {TransparencyMethod::Rasterized, TransparencyMethod::RayTraced})
        {
            if (method == TransparencyMethod::RayTraced && !renderer.SupportsRayTracing())
            {
                continue;
            }
            settings.Transparency = method;
            lakeMaterial->SetSurface(shader, lake, prototype->GetReflectance());
            poolMaterial->SetSurface(shader, pool, prototype->GetReflectance());
            scene->BeginPlay();
            const auto start = capture(overhead);
            const auto before = renderer.RenderOffscreen(start);
            scene->Tick(0.75f);
            const auto advanced = capture(overhead);
            const auto after = renderer.RenderOffscreen(advanced);
            Require(start.Meshes[0].Surface->Values[clock->TimeSlot][0] == 0.25f &&
                advanced.Meshes[0].Surface->Values[clock->TimeSlot][0] == 1.75f &&
                advanced.Meshes[1].Surface->Values[clock->TimeSlot][0] == 0.5f &&
                lakeMaterial->GetValues()[clock->TimeSlot][0] == 0.25f,
                "Water time was not captured per material without changing the authored phase.");
            Require(pixelsChanged(before, after, 4, 62) > 100 &&
                pixelsChanged(before, after, 66, 124) == 0 && renderer.RenderOffscreen(capture(overhead)) == after,
                "The moving lake, fixed pool, or paused Play render did not match the captured time.");
            light->SetIntensity(0.0f);
            const auto unlitWater = renderer.RenderOffscreen(capture(overhead));
            Require(pixelsChanged(after, unlitWater, 66, 124) > 100, "Water did not use the current scene light.");
            light->SetIntensity(1.0f);
            scene->EndPlay();
            overhead.AnimationPreviewSeconds = 0.75f;
            const auto preview = renderer.RenderOffscreen(capture(overhead));
            Require(pixelsChanged(preview, after, 4, 124) == 0 && renderer.RenderOffscreen(capture(overhead)) == preview,
                "Frozen editor preview did not match the same Play phase.");
            overhead.AnimationPreviewSeconds.reset();
            Require(renderer.RenderOffscreen(capture(overhead)) == before, "Ending Play leaked its time into edit rendering.");

            auto optics = pool;
            set(optics, "RefractionStrength", {0.0f});
            poolMaterial->SetSurface(shader, optics, prototype->GetReflectance());
            Require(pixelsChanged(before, renderer.RenderOffscreen(capture(overhead)), 66, 124) > 45,
                "The flat pool did not refract the floor tile pattern.");

            auto shoreline = lake;
            set(shoreline, "SwellDisplacementScale", {0.0f});
            set(shoreline, "FoamWidth", {0.24f});
            for (const auto& cameraView : {overhead, oblique})
            {
                lakeMaterial->SetSurface(shader, shoreline, prototype->GetReflectance());
                const auto none = renderer.RenderOffscreen(capture(cameraView));
                auto foam = shoreline;
                set(foam, "FoamStrength", {0.38f});
                lakeMaterial->SetSurface(shader, foam, prototype->GetReflectance());
                const auto weak = renderer.RenderOffscreen(capture(cameraView));
                set(foam, "FoamStrength", {0.9f});
                lakeMaterial->SetSurface(shader, foam, prototype->GetReflectance());
                const auto strong = renderer.RenderOffscreen(capture(cameraView));
                set(foam, "FoamWidth", {0.45f});
                lakeMaterial->SetSurface(shader, foam, prototype->GetReflectance());
                const auto wide = renderer.RenderOffscreen(capture(cameraView));
                for (const auto& [first, last] : {std::pair{5u, 20u}, std::pair{23u, 38u}, std::pair{43u, 59u}})
                {
                    const auto footprint = pixelsChanged(none, strong, first, last);
                    const auto brighter = pixelsChanged(weak, strong, first, last);
                    const auto expanded = pixelsChanged(none, wide, first, last);
                    std::cout << "Water contact pixels: " << footprint << " / " << brighter << " / " << expanded << '\n';
                    Require(footprint > 8 && brighter > 8 && expanded > footprint,
                        "Water foam did not independently change strength and width at a contact.");
                }
                Require(pixelsChanged(none, wide, 69, 120) == 0, "Water contact foam leaked into the other material.");
            }
        }
        std::cout << "Built-in water plays, previews, refracts and shades independent materials.\n";

        // A suspended box overlaps the water in the tilted camera's view but never touches it.
        addMesh(box, Vector3f(2.05f, 0.64f, 0.0f), Vector3f(0.80f, 0.42f, 0.80f))->SetMaterial(ground);
        auto contact = pool;
        set(contact, "RefractionStrength", {0.0f});
        set(contact, "FoamWidth", {0.28f});
        const auto renderFoam = [&]
        {
            lakeMaterial->SetSurface(shader, contact, prototype->GetReflectance());
            poolMaterial->SetSurface(shader, contact, prototype->GetReflectance());
            return renderer.RenderOffscreen(capture(oblique));
        };
        for (const auto method : {TransparencyMethod::Rasterized, TransparencyMethod::RayTraced})
        {
            if (method == TransparencyMethod::RayTraced && !renderer.SupportsRayTracing())
            {
                continue;
            }

            settings.Transparency = method;
            set(contact, "FoamMode", {0.0f});
            set(contact, "FoamStrength", {0.0f});
            const auto none = renderFoam();
            set(contact, "FoamStrength", {0.9f});
            const auto legacy = renderFoam();
            set(contact, "FoamMode", {1.0f});
            const auto heightChecked = renderFoam();
            set(contact, "FoamMode", {2.0f});
            const auto traced = renderFoam();
            set(contact, "FoamMode", {3.0f});
            Require(renderFoam() == none, "Water foam off changed the water color.");

            const auto legacyOverhang = pixelsChanged(none, legacy, 72, 118);
            const auto checkedOverhang = pixelsChanged(none, heightChecked, 72, 118);
            const auto tracedOverhang = pixelsChanged(none, traced, 72, 118);
            const auto checkedContact = pixelsChanged(none, heightChecked, 23, 56);
            const auto tracedContact = pixelsChanged(none, traced, 23, 56);
            std::cout << "Water foam mode pixels (legacy/height/RT overhang, height/RT contact): "
                << legacyOverhang << " / " << checkedOverhang << " / " << tracedOverhang << ", "
                << checkedContact << " / " << tracedContact << '\n';
            Require(legacyOverhang > 8 && checkedOverhang == 0 && tracedOverhang == 0 &&
                checkedContact > 8 && tracedContact > 8,
                "Water foam did not remove the false overhang while keeping actual contacts.");
            Require((traced == heightChecked) == (method == TransparencyMethod::Rasterized),
                "Water foam did not use its ray path or its screen-space fallback as expected.");
        }

        if (!renderer.SupportsRayTracing())
        {
            return;
        }

        // A flat receiver refracts the center ray down to a red box outside the
        // viewport. A second water instance moves through it, in front at the
        // crest and hidden at the trough. The straight camera ray sees blue.
        scene->Clear();
        addMesh(waterMesh, Vector3f(0.0f))->SetMaterial(poolMaterial);
        addMesh(waterMesh, Vector3f(0.0f, -3.0f, -2.57f), Vector3f(1.0f, 1.0f, 0.5f))->SetMaterial(lakeMaterial);
        const auto refractedBox = addMesh(box, Vector3f(0.0f, -3.0f, -2.57f), Vector3f(1.0f, 0.2f, 0.5f));
        refractedBox->SetMaterial(
            MakeShared<Material>(std::string(), String(u"Refracted red"), unlit, SurfacePropertyValues{{1.0f, 0.0f, 0.0f, 1.0f}}));
        const auto directBox = addMesh(box, Vector3f(0.0f, -4.0f, -6.93f), Vector3f(2.0f, 0.2f, 2.0f));
        directBox->SetMaterial(
            MakeShared<Material>(std::string(), String(u"Direct blue"), unlit, SurfacePropertyValues{{0.0f, 0.0f, 1.0f, 1.0f}}));
        const auto decal = scene->CreateActor()->AddComponent<ProjectedDecalComponent>();
        decal->SetMaterial({.Tint = Vector4f(0.0f, 0.0f, 1.0f, 0.5f)});
        const Transformf projectionBox
        {
            .Position = Vector3f(0.0f, -3.0f, -2.57f),
            .Scale = Vector3f(1.0f),
        };
        Require(decal->SetProjection(projectionBox), "Could not project onto the submerged box.");
        decal->SetEnabled(false);
        set(pool, "RippleStrength", {});
        set(pool, "AbsorptionRgb", {});
        set(lake, "WaterUvScale", {4.0f, 2.0f});
        set(lake, "Swell1", {0.6f, 4.0f, 0.0f, 1.0f});
        set(lake, "Swell2", {});
        set(lake, "ShallowTint", {0.0f, 1.0f, 0.0f, 1.0f});
        set(lake, "DeepTint", {0.0f, 1.0f, 0.0f, 1.0f});
        set(lake, "AbsorptionRgb", {0.8f, 0.8f, 0.8f});
        for (const auto projection : {CameraProjection::Orthographic, CameraProjection::Perspective})
        {
            const Camera optics{.Projection = projection, .VerticalFovRadians = 0.14f, .OrthographicHeight = 1.25f};
            const OverlayView probe{.View = optics.CreateRenderView(Transformf
            {
                .Position = Vector3f(0.0f, 3.0f, 3.0f * std::sqrt(3.0f)),
                .Rotation = Quaternionf::FromAxisAngle(Vector3f(1.0f, 0.0f, 0.0f), -std::numbers::pi_v<float> / 6.0f),
            }, RhiViewport{0, 0, kExtent, kExtent})};
            const auto sample = [&](float phase, float strength)
            {
                set(lake, "PhaseOffsetSeconds", {phase});
                set(pool, "RefractionStrength", {strength});
                lakeMaterial->SetSurface(shader, lake, prototype->GetReflectance());
                poolMaterial->SetSurface(shader, pool, prototype->GetReflectance());
                const auto pixels = renderer.RenderOffscreen(capture(probe));
                constexpr auto kCenter = (kExtent / 2 * kExtent + kExtent / 2) * 4;
                return std::array{pixels[kCenter], pixels[kCenter + 1], pixels[kCenter + 2]};
            };
            settings.Transparency = TransparencyMethod::Rasterized;
            const auto raster = sample(3.0f, 1.0f);
            settings.Transparency = TransparencyMethod::RayTraced;
            const auto direct = sample(3.0f, 0.0f);
            const auto crest = sample(3.0f, 1.0f);
            const auto trough = sample(1.0f, 1.0f);
            std::cout << "Water transmission R/G: " << int(crest[0]) << '/' << int(crest[1]) << " vs "
                << int(trough[0]) << '/' << int(trough[1]) << '\n';
            Require(raster[2] > 230 && raster[0] < 100 && direct[2] > 230 && direct[0] < 100,
                "Raster and zero refraction must retain the direct snapshot.");
            Require(trough[0] > 230 && trough[1] < 100 && crest[0] > 140 && crest[0] < 215 && crest[1] > 140 &&
                crest == sample(3.0f, 1.0f), "Water lost the offscreen hit, partial coverage or current wave phase.");

            decal->SetReceiver(refractedBox);
            decal->SetEnabled(true);
            const auto& profiler = renderer.GetGpuProfiler();
            profiler->SetEnabled(true);
            const auto marked = sample(1.0f, 1.0f);
            const auto delta = profiler->Read();
            profiler->SetEnabled(false);
            Require(!PLATFORM_WINDOWS || (delta.RaySurfaceUploadBytes > 0 && delta.RaySurfaceStaticUploadBytes == 0 &&
                delta.SurfaceRebuild == RaySurfaceRebuild::NotRequired), "Adding a decal reuploaded static streams.");
            const auto markedFrame = capture(probe);
            WindowRenderer cold;
            cold.InitializeOffscreen();
            Require(renderer.RenderOffscreen(markedFrame) == cold.RenderOffscreen(markedFrame),
                "Incremental transmission with a decal differed from a fresh target.");
            Require(marked[0] < trough[0] && marked[2] > trough[2] + 100 && marked[0] > 120,
                "RT transmission lost the offscreen receiver's straight-alpha decal.");
            Require(sample(3.0f, 0.0f) == direct,
                "A decal on the refracted hit affected the zero-refraction snapshot.");
            decal->SetReceiver(directBox);
            Require(sample(1.0f, 1.0f) == trough,
                "A decal leaked from an unrelated receiver into the refracted hit.");
            decal->SetReceiver(refractedBox);
            auto moved = projectionBox;
            moved.Position[0] += 5.0f;
            Require(decal->SetProjection(moved) && sample(1.0f, 1.0f) == trough,
                "The previous projector remained on the offscreen receiver after it moved.");
            Require(decal->SetProjection(projectionBox) && sample(1.0f, 1.0f) == marked,
                "The new projector failed to return to the offscreen receiver.");
            decal->SetEnabled(false);
            Require(sample(1.0f, 1.0f) == trough, "Disabling the decal did not restore transmission.");

            // Replacing an image with the same asset identity must sample new pixels.
            // A live, hidden mask can return without uploading the atlas again.
            const auto mask = [](uint8_t alpha)
            {
                const std::array<uint8_t, 22> tga
                {
                    0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 32, 0x28,
                    255, 255, 255, alpha,
                };
                return std::make_shared<ColorTexture>(ColorTexture
                {
                    .Guid = {},
                    .Pixels = Image::Decode(std::as_bytes(std::span(tga))),
                });
            };
            const auto tint = decal->GetMaterial().Tint;
            const auto opaque = mask(255);
            decal->SetMaterial({.Tint = tint, .Texture = opaque});
            decal->SetEnabled(true);
            Require(sample(1.0f, 1.0f) == marked, "White transmission mask changed the decal.");
            decal->SetMaterial({.Tint = tint, .Texture = mask(0)});
            const std::weak_ptr<const ColorTexture> replaced = decal->GetMaterial().Texture;
            Require(sample(1.0f, 1.0f) == trough, "The new transparent mask sampled the old atlas entry.");
            decal->SetEnabled(false);
            decal->SetMaterial({.Tint = tint, .Texture = opaque});
            Require(replaced.expired(), "The atlas retained the replaced mask.");

            profiler->SetEnabled(true);
            Require(sample(1.0f, 1.0f) == trough, "A cached mask kept a hidden decal visible.");
            decal->SetEnabled(true);
            Require(sample(1.0f, 1.0f) == marked, "Restoring a cached mask lost its color.");
            const auto restored = profiler->Read();
            profiler->SetEnabled(false);
            Require(!PLATFORM_WINDOWS || (restored.Preparation && restored.Preparation->RayColorAtlasBytes == 0),
                "Restoring a resident mask reuploaded the atlas.");
            decal->SetEnabled(false);
            decal->SetMaterial({.Tint = tint});
        }
    }

    void VerifyRaySurfaceUpdates()
    {
        using Rows = std::vector<RhiRaySurfaceRow>;
        const auto stream = [](size_t size, float tag)
        {
            return std::make_shared<const Rows>(size, RhiRaySurfaceRow{tag});
        };
        std::vector<RhiRayInstance> instances(2);
        instances[0].VertexNormals = stream(1024, 1);
        instances[0].VertexUvs = stream(512, 2);
        instances[1].VertexNormals = stream(16, 3);
        instances[1].VertexUvs = instances[0].VertexUvs;
        RhiRaySurfaceLayout layout;
        Rows gpu;
        const auto update = [&](size_t changed, RaySurfaceRebuild reason = RaySurfaceRebuild::NotRequired)
        {
            auto table = BuildRaySurfaceUpdate(instances, layout);
            Require(table.Rebuild == reason && table.Rows.size() == table.Uploads.front().Count + changed,
                "Unexpected ray surface rebuild or static upload.");
            gpu.resize(table.RowCount);
            for (const auto range : table.Uploads)
            {
                Require(range.Source + range.Count <= table.Rows.size() && range.Destination + range.Count <= gpu.size(),
                    "Ray surface upload exceeds allocation.");
                std::copy_n(table.Rows.begin() + range.Source, range.Count, gpu.begin() + range.Destination);
            }
            for (size_t i = 0; i < instances.size(); ++i)
            {
                const auto matches = [&](size_t row, const Rows& rows)
                {
                    const auto first = static_cast<size_t>(gpu[i * 6 + row][3]);
                    return first + rows.size() <= gpu.size() && std::equal(rows.begin(), rows.end(), gpu.begin() + first);
                };
                Require(matches(1, *instances[i].VertexNormals) && matches(5, *instances[i].VertexUvs),
                    "Ray surface header addressed a stale stream.");
            }
            layout = std::move(table.Layout);
        };

        update(1552, RaySurfaceRebuild::Initial);
        const auto capacity = layout.Capacity;
        for (int pass = 0; pass < 64; ++pass)
        {
            std::weak_ptr<const Rows> retired = instances[1].VertexNormals;
            instances[1].VertexNormals = stream(16, static_cast<float>(pass + 4));
            update(16);
            Require(retired.expired(), "A replaced stream remained referenced.");
            instances.push_back(instances.front());
            update(0);
            std::swap(instances[0], instances[1]);
            update(0);
            instances[0].ProjectedDecals.resize(2);
            instances[0].OverlayLayers.resize(1);
            update(0);
            instances.erase(instances.begin() + 1);
            std::swap(instances[0], instances[1]);
            instances[1].ProjectedDecals.clear();
            instances[1].OverlayLayers.clear();
            update(0);
            Require(layout.Capacity == capacity && layout.Blocks.size() == 3, "Ray surface residency grew during churn.");
        }
        instances[1].VertexNormals = stream(capacity, 100);
        update(1536 + capacity, RaySurfaceRebuild::Capacity);
    }

    void VerifyTransparency()
    {
        static_assert(ResolveTransparency(RenderSettings().Transparency, false) == TransparencyMethod::Rasterized);
        static_assert(ResolveTransparency(RenderSettings().Transparency, true) == TransparencyMethod::RayTraced);

        const auto executable = PlatformProcess::GetExecutablePath().parent_path();
        AssetRegistry assets({executable / "Assets"}, executable / "Shaders");
        Require(assets.Refresh().empty(), "Could not index the deployed translucency assets.");
        const auto shader = assets.LoadShader("59e69d49-d690-4ff2-a693-1605d6edc265");
        Require(shader->IsTranslucent(), "The built-in Shader did not load as a translucent surface.");
        const auto quad = MakeShared<StaticMesh>(StaticMeshData
        {
            .Positions =
            {
                Vector3f(-1.0f, -1.0f, 0.0f), Vector3f(1.0f, -1.0f, 0.0f),
                Vector3f(1.0f, 1.0f, 0.0f), Vector3f(-1.0f, 1.0f, 0.0f),
            },
            .Indices = {0, 1, 2, 0, 2, 3},
        });
        const auto scene = MakeShared<Scene>();
        const auto createSheet = [&](const std::array<float, 4>& tint, float angle)
        {
            const auto actor = scene->CreateActor();
            actor->GetTransform().Position[2] = -3.0f;
            actor->GetTransform().Rotation = Quaternionf::FromAxisAngle(Vector3f(0.0f, 1.0f, 0.0f), angle);
            const auto mesh = actor->AddComponent<StaticMeshComponent>();
            mesh->SetMesh(quad);
            mesh->SetMaterial(MakeShared<Material>(std::string(), String(u"Sheet"), shader,
                SurfacePropertyValues{tint, std::array{0.5f, 0.0f, 0.0f, 0.0f}}));
            return actor;
        };
        const auto red = createSheet({1.0f, 0.0f, 0.0f, 1.0f}, 0.55f);
        const auto green = createSheet({0.0f, 1.0f, 0.0f, 1.0f}, -0.55f);
        const auto occluder = scene->CreateActor();
        occluder->GetTransform().Position = Vector3f(0.0f, -0.51f, -2.0f);
        occluder->GetTransform().Scale = Vector3f(1.0f, 0.22f, 1.0f);
        occluder->AddComponent<StaticMeshComponent>()->SetMesh(quad);

        constexpr uint32_t kSize = 96;
        const Camera camera
        {
            .Projection = CameraProjection::Orthographic,
            .OrthographicHeight = 3.0f,
        };
        const Camera perspective;
        const std::array views
        {
            OverlayView{.View = camera.CreateRenderView(Transformf(), RhiViewport{0, 0, kSize, kSize})},
            OverlayView{.View = perspective.CreateRenderView(Transformf(), RhiViewport{kSize, 0, kSize, kSize})},
        };
        WindowRenderer renderer;
        renderer.InitializeOffscreen();
        VerifyBuiltInWater(renderer, assets);
        RenderSettings settings
        {
            .Shadows = ShadowMethod::None,
            .AmbientOcclusion = AmbientOcclusionMethod::None,
            .Reflections = ReflectionMethod::None,
            .SmaaEnabled = false,
            .Bloom =
            {
                .Enabled = false,
            },
        };
        const auto render = [&]
        {
            return renderer.RenderOffscreen(CaptureRenderFrame(kSize * 2, kSize, *scene, views, {}, nullptr, settings));
        };
        const auto sample = [](const std::vector<uint8_t>& frame, uint32_t x, uint32_t y)
        {
            const auto offset = (y * kSize * 2 + x) * 4;
            return std::array{frame[offset], frame[offset + 1], frame[offset + 2]};
        };

        const auto ray = render();
        {
            // The first material disappears and returns ahead of a resident instance
            // sharing its mesh. Neither its row nor its TLAS entry should change.
            const auto pooled = red->GetComponent<StaticMeshComponent>();
            const auto resident = green->GetComponent<StaticMeshComponent>();
            const auto& profiler = renderer.GetGpuProfiler();
            profiler->SetEnabled(true);
            const auto snapshot = CaptureRenderFrame(kSize * 2, kSize, *scene, views, {}, nullptr, settings);
            pooled->SetVisibleInRayTracing(false);
            Require(resident->IsVisibleInRayTracing() && renderer.RenderOffscreen(snapshot) == ray,
                "A component flag leaked into shared geometry or a captured frame.");
            const auto both = profiler->Read();
            const auto mixed = render();
            const auto excluded = profiler->Read();
            for (int cycle = 0; cycle < 3; ++cycle)
            {
                red->SetActive(false);
                const auto hidden = render();
                const auto idle = profiler->Read();
                red->SetActive(true);
                Require(render() == mixed && sample(hidden, 48, 38)[0] < sample(mixed, 48, 38)[0],
                    "An excluded pooled effect disappeared or changed its direct color.");
                const auto reused = profiler->Read();
                if (PLATFORM_WINDOWS && renderer.SupportsRayTracing())
                {
                    Require(both.RayInstanceCount == 2 && excluded.RayInstanceCount == 1 &&
                        idle.RayInstanceCount == 1 && reused.RayInstanceCount == 1 &&
                        idle.RaySurfaceUploadBytes == 0 && reused.RaySurfaceUploadBytes == 0 &&
                        !idle.Milliseconds[GpuPassIndex(RhiGpuPass::TopLevel)] &&
                        !reused.Milliseconds[GpuPassIndex(RhiGpuPass::TopLevel)],
                        "Recycling an excluded instance invalidated the ray scene.");
                }
            }
            resident->SetVisibleInRayTracing(false);
            const auto allExcluded = render();
            resident->SetVisibleInRayTracing(true);
            pooled->SetVisibleInRayTracing(true);
            Require(render() == ray, "Restoring ray visibility failed.");
            const auto restored = profiler->Read();
            std::cout << "RT visibility instances " << both.RayInstanceCount << '/' << excluded.RayInstanceCount
                << '/' << restored.RayInstanceCount << ", uploads " << excluded.RaySurfaceUploadBytes
                << '/' << restored.RaySurfaceUploadBytes << ", red " << int(sample(mixed, 48, 38)[0]) << '\n';
            settings.Transparency = TransparencyMethod::Rasterized;
            Require(render() == allExcluded, "Excluded sheets must retain raster visibility.");
            profiler->SetEnabled(false);
        }
        settings.Transparency = TransparencyMethod::Rasterized;
        const auto raster = render();
        red->SetActive(false);
        green->SetActive(false);
        const auto opaque = render();
        if (!renderer.SupportsRayTracing())
        {
            Require(ray == raster, "The unavailable ray mode did not fall back to the raster output.");
        }
        for (const auto& view : views)
        {
            const auto x = view.View.GetViewport().X;
            const auto left = sample(ray, x + 33, 38);
            const auto right = sample(ray, x + 62, 38);
            std::cout << "Transparency overlap (R/G): " << int(left[0]) << '/' << int(left[1])
                << " vs " << int(right[0]) << '/' << int(right[1]) << '\n';
            if (renderer.SupportsRayTracing())
            {
                Require(left[0] > left[1] + 15 && right[1] > right[0] + 15,
                    "Ray transparency did not resolve the changing order across the intersection.");
            }
            const auto rasterLeft = sample(raster, x + 33, 38);
            const auto rasterRight = sample(raster, x + 62, 38);
            Require(rasterLeft[0] > 80 && rasterLeft[1] > 80 && rasterRight[0] > 80 && rasterRight[1] > 80 &&
                (rasterLeft[0] > rasterLeft[1]) == (rasterRight[0] > rasterRight[1]),
                "The raster fallback did not blend both sheets in mesh order.");
            const auto covered = sample(opaque, x + 48, 64);
            Require(sample(ray, x + 48, 64) == covered && sample(raster, x + 48, 64) == covered,
                "Opaque geometry failed to hide the translucent sheets.");
        }

        // The same attachments must clear stale opaque depth when all remaining meshes are translucent.
        occluder->SetActive(false);
        red->SetActive(true);
        green->SetActive(true);
        Require(sample(render(), 48, 64) != sample(opaque, 48, 64),
            "An all-translucent frame inherited opaque depth.");
        if (renderer.SupportsRayTracing())
        {
            VerifyReflectedSurfaceOverlays(renderer, assets, quad);
        }

        red->SetActive(false);
        green->SetActive(false);
        occluder->SetActive(true);
        occluder->GetTransform().Position = Vector3f(0.0f, 0.0f, -2.0f);
        const std::array slate
        {
            SlateColorRect
            {
                .X = 8,
                .Y = 8,
                .Width = 8,
                .Height = 8,
                .Color =
                {
                    0.25f, 0.5f, 0.75f, 1.0f,
                },
            },
        };
        auto frame = CaptureRenderFrame(kSize * 2, kSize, *scene, views, slate, nullptr, settings);
        frame.Light = DirectionalLight
        {
            .TowardLight = Vector3f(0.0f, 0.0f, 1.0f),
            .Radiance = Vector3f(2.0f),
        };
        frame.Settings.ToneMapping.Exposure = ExposureMode::Manual;
        const auto neutralLow = renderer.RenderOffscreen(frame);
        frame.Light.Radiance = Vector3f(4.0f);
        const auto neutralHigh = renderer.RenderOffscreen(frame);
        frame.Settings.ToneMapping.Method = ToneMappingMethod::Clamp;
        const auto clipped = renderer.RenderOffscreen(frame);
        frame.Settings.ToneMapping.ExposureStops = -2.0f;
        const auto recovered = renderer.RenderOffscreen(frame);
        for (const auto& view : views)
        {
            const auto x = view.View.GetViewport().X + 48;
            const auto low = sample(neutralLow, x, 48)[0];
            const auto high = sample(neutralHigh, x, 48)[0];
            const auto exposed = sample(recovered, x, 48)[0];
            std::cout << "HDR peak (neutral low/high, clamp, -2 stops): " << int(low) << '/' << int(high)
                << '/' << int(sample(clipped, x, 48)[0]) << '/' << int(exposed) << '\n';
            Require(high > low && high < 255 && sample(clipped, x, 48)[0] == 255 && exposed > 200 && exposed < high,
                "Tone mapping lost highlight levels or exposure was applied after clipping.");
        }
        Require(sample(neutralHigh, 12, 12) == sample(recovered, 12, 12),
            "Scene exposure altered Slate colors.");
        VerifyAutomaticExposure(renderer, assets, quad);
        VerifyLensFlare(renderer, quad);
        VerifyBloom(renderer, quad);
        VerifyProjectedDecals(renderer, quad);
        VerifyDynamicMesh(renderer, false);
#if PLATFORM_WINDOWS
        VerifyDynamicMesh(renderer, true);
#endif

        // Output UV0 directly, with neither a base-color texture nor a reflection pass.
        occluder->SetActive(false);
        red->SetActive(true);
        red->GetTransform().Rotation = Quaternionf();
        const auto sheet = red->GetComponent<StaticMeshComponent>();
        sheet->SetMaterial(MakeShared<Material>(std::string(), String(u"UV Probe"),
            assets.LoadShader("ca8c8002-c38e-4890-bd3b-390397e7a712"), SurfacePropertyValues{}));
        auto mapped = *quad->GetData();
        mapped.Uv0 =
        {
            Vector2f(0.0f, 0.0f), Vector2f(1.0f, 0.0f), Vector2f(1.0f, 1.0f), Vector2f(0.0f, 1.0f),
        };
        const auto mappedQuad = MakeShared<StaticMesh>(std::move(mapped));
        settings.ToneMapping.Method = ToneMappingMethod::Clamp;
        settings.ToneMapping.Exposure = ExposureMode::Manual;
        for (const auto method : {TransparencyMethod::Rasterized, TransparencyMethod::RayTraced})
        {
            if (method == TransparencyMethod::RayTraced && !renderer.SupportsRayTracing())
            {
                continue;
            }
            settings.Transparency = method;
            sheet->SetMesh(quad);
            Require(sample(render(), 32, 32) == std::array<uint8_t, 3>{}, "Missing UV0 should evaluate to zero.");
            sheet->SetMesh(mappedQuad);
            const auto gradient = render();
            const auto upperLeft = sample(gradient, 32, 32);
            const auto lowerRight = sample(gradient, 63, 63);
            // The orthographic quad covers 64 pixels. Linear 0.258 and 0.742 encode to sRGB 139 and 224.
            Require(std::abs(upperLeft[0] - 139) <= 2 && std::abs(upperLeft[1] - 224) <= 2 &&
                std::abs(lowerRight[0] - 224) <= 2 && std::abs(lowerRight[1] - 139) <= 2,
                "The translucent shader did not receive interpolated, bottom-left mesh UV0.");
        }

        // A narrow HDR strip behind the sheet. Sample it both in place and from empty space below.
        red->SetActive(false);
        occluder->SetActive(true);
        occluder->GetTransform().Position[2] = -4.0f;
        settings.ToneMapping.ExposureStops = -2.0f;
        const auto renderProbe = [&](uint32_t width)
        {
            auto probe = CaptureRenderFrame(width, kSize, *scene, views, {}, nullptr, settings);
            probe.Light = frame.Light;
            return renderer.RenderOffscreen(probe);
        };
        settings.Reflections = ReflectionMethod::RayTraced;
        const auto background = renderProbe(kSize * 2);
        sheet->SetMaterial(MakeShared<Material>(std::string(), String(u"Scene Probe"),
            assets.LoadShader("62f8bc14-3d9b-412b-91ac-cdfcaa2957af"), SurfacePropertyValues{}));
        red->SetActive(true);
        for (const auto method : {TransparencyMethod::Rasterized, TransparencyMethod::RayTraced})
        {
            if (method == TransparencyMethod::RayTraced && !renderer.SupportsRayTracing())
            {
                continue;
            }
            settings.Transparency = method;
            const auto sampled = renderProbe(kSize * 2);
            for (const auto& view : views)
            {
                const auto x = view.View.GetViewport().X + 48;
                const auto center = sample(background, x, 48);
                const auto upper = sample(sampled, x, 36);
                Require(center[0] > 200 && upper[0] == 0 && upper[1] > 100 && upper[2] == 0 &&
                    sample(sampled, x, 48) == center && sample(sampled, x, 60) == center,
                    "Opaque sampling lost HDR color, viewport coordinates, validity or linear camera depth.");
            }
            renderProbe(kSize * 2 + 8);
            occluder->GetTransform().Position[2] = -2.0f;
            Require(sample(renderProbe(kSize * 2), 48, 48) == sample(recovered, 48, 48),
                "Scene sampling leaked over a foreground object after a resize.");
            occluder->GetTransform().Position[2] = -4.0f;
        }

        const auto sceneDecal = scene->CreateActor()->AddComponent<ProjectedDecalComponent>();
        sceneDecal->SetReceiver(occluder->GetComponent<StaticMeshComponent>());
        Require(sceneDecal->SetProjection(Transformf
        {
            .Position = Vector3f(0.0f, 0.0f, -4.0f),
            .Scale = Vector3f(0.45f, 0.18f, 0.1f),
        }), "Could not project the transparent scene's decal.");
        sceneDecal->SetMaterial(ProjectedDecalMaterial{.Tint = Vector4f(0.0f, 0.25f, 1.0f, 1.0f)});
        red->SetActive(false);
        const auto decalOnly = renderProbe(kSize * 2);
        red->SetActive(true);
        for (const auto method : {TransparencyMethod::Rasterized, TransparencyMethod::RayTraced})
        {
            settings.Transparency = method;
            const auto throughSheet = renderProbe(kSize * 2);
            for (const auto& view : views)
            {
                const auto x = view.View.GetViewport().X + 48;
                Require(sample(decalOnly, x, 48)[2] > 100 && sample(throughSheet, x, 60) == sample(decalOnly, x, 48),
                    "The opaque snapshot lost the projected decal in world transparency.");
            }
        }
        sceneDecal->SetEnabled(false);

        const auto overlayShader = assets.LoadShader("859d063e-ae64-43a4-b850-477336d77330");
        Require(overlayShader->IsOpaqueSceneOverlay() && overlayShader->GetVertexShaderData() &&
            !overlayShader->GetDeformationShaderData(), "The opaque scene overlay must load as a raster-only surface.");
        const auto sceneOverlay = scene->CreateActor();
        sceneOverlay->GetTransform().Position[2] = -3.5f;
        const auto overlayMesh = sceneOverlay->AddComponent<StaticMeshComponent>();
        overlayMesh->SetMesh(mappedQuad);
        overlayMesh->SetMaterial(MakeShared<Material>(std::string(), String(u"Opaque Scene Overlay Probe"),
            overlayShader, SurfacePropertyValues{}));
        red->SetActive(false);
        const auto overlayOnly = renderProbe(kSize * 2);
        red->SetActive(true);
        const auto verifyOverlay = [&](TransparencyMethod method)
        {
            settings.Transparency = method;
            const auto composited = renderProbe(kSize * 2);
            for (const auto& view : views)
            {
                const auto x = view.View.GetViewport().X + 48;
                const auto corrected = sample(overlayOnly, x, 48);
                Require(corrected[0] == 0 && corrected[1] == sample(background, x, 48)[0] && corrected[2] == 0 &&
                    sample(composited, x, 48) == corrected && sample(composited, x, 60) == corrected,
                    "World transparency did not sample the opaque scene with the overlay already applied.");
            }
        };
        verifyOverlay(TransparencyMethod::Rasterized);
        renderProbe(kSize * 2 + 8);
        verifyOverlay(TransparencyMethod::RayTraced);
        sceneOverlay->SetActive(false);

        // A tilted shading normal sends the center ray diagonally toward an off-center strip.
        const auto mirror = assets.LoadShader("a089a019-202f-4fce-8775-afa1b77f60ab");
        const auto tilt = [&](float sign)
        {
            sheet->SetMaterial(MakeShared<Material>(std::string(), String(u"Reflection Probe"), mirror,
                SurfacePropertyValues{{sign}, {}, {0.75f}}));
        };
        RhiDevice probe;
        probe.Initialize();
        const auto& info = probe.GetInfo();
        const bool rasterQueries = info.SupportsRayQuery && info.SupportsRaySurfaceConstants;
        const auto blocker = scene->CreateActor();
        blocker->GetTransform().Position = Vector3f(0.45f, 0.0f, -2.5f);
        blocker->GetTransform().Scale = Vector3f(0.25f, 0.6f, 1.0f);
        blocker->AddComponent<StaticMeshComponent>()->SetMesh(quad);
        blocker->SetActive(false);
        occluder->GetTransform().Scale = Vector3f(0.15f, 0.5f, 1.0f);
        for (const auto method : {TransparencyMethod::Rasterized, TransparencyMethod::RayTraced})
        {
            if (method == TransparencyMethod::RayTraced && !renderer.SupportsRayTracing())
            {
                continue;
            }
            settings.Transparency = method;
            settings.Reflections = ReflectionMethod::None;
            tilt(1.0f);
            occluder->GetTransform().Position = Vector3f(0.52f, 0.0f, -3.5f);
            const auto disabled = renderProbe(kSize * 2);
            settings.Reflections = ReflectionMethod::Ssr;
            const auto right = renderProbe(kSize * 2);
            occluder->GetTransform().Position[0] = -0.52f;
            const auto missed = renderProbe(kSize * 2);
            tilt(-1.0f);
            const auto left = renderProbe(kSize * 2);
            for (const auto& view : views)
            {
                const auto x = view.View.GetViewport().X + 48;
                const auto fallback = sample(disabled, x, 48);
                Require(sample(missed, x, 48) == fallback && sample(right, x, 48)[0] > fallback[0] + 90 &&
                    sample(left, x, 48)[0] > fallback[0] + 90,
                    "Translucent reflection ignored object motion, shading normal, viewport or disabled fallback.");
            }

            // The reflected ray travels diagonally away from the camera. Neither viewport
            // contains the remote quad, so SSR must miss even when hardware rays are available.
            occluder->GetTransform().Scale[0] = 0.4f;
            occluder->GetTransform().Position = Vector3f(-6.0f, 0.0f, -9.0f);
            const auto outside = renderProbe(kSize * 2);
            settings.Reflections = ReflectionMethod::RayTraced;
            const auto traced = renderProbe(kSize * 2);
            tilt(1.0f);
            const auto rayMiss = renderProbe(kSize * 2);
            const bool expectsHit = method == TransparencyMethod::RayTraced || rasterQueries;
            for (const auto& view : views)
            {
                const auto x = view.View.GetViewport().X + 48;
                const auto fallback = sample(disabled, x, 48);
                Require(sample(outside, x, 48) == fallback && sample(rayMiss, x, 48) == fallback &&
                    (expectsHit ? sample(traced, x, 48)[0] > fallback[0] + 90 : sample(traced, x, 48) == fallback),
                    "Offscreen translucent reflection lost the opaque hit, ray miss or SSR fallback.");
            }
            occluder->GetTransform().Scale[0] = 0.15f;
            occluder->GetTransform().Position = Vector3f(0.52f, 0.0f, -3.5f);
            const auto visible = renderProbe(kSize * 2);
            blocker->SetActive(true);
            const auto hidden = renderProbe(kSize * 2);
            if (method == TransparencyMethod::RayTraced)
            {
                WindowRenderer cold;
                cold.InitializeOffscreen();
                auto reference = CaptureRenderFrame(kSize * 2, kSize, *scene, views, {}, nullptr, settings);
                reference.Light = frame.Light;
                Require(hidden == cold.RenderOffscreen(reference), "Incremental reflection differed from a fresh target.");
            }
            blocker->SetActive(false);
            for (const auto& view : views)
            {
                const auto x = view.View.GetViewport().X + 48;
                Require(sample(visible, x, 48)[0] > sample(disabled, x, 48)[0] + 90,
                    "Ray Traced must still reflect visible objects on an SSR-only receiver.");
                if (expectsHit)
                {
                    Require(sample(hidden, x, 48) == sample(visible, x, 48),
                        "A foreground blocker hid an opaque reflection visible from the receiver.");
                }
            }
        }

        const auto offsetShader = assets.LoadShader("42995028-3013-4981-9fab-b1dc61cc41ce");
        if (renderer.SupportsRayTracing())
        {
            Require(offsetShader->HasSecondaryRayEntry() && mirror->HasSecondaryRayEntry(),
                "The compiled shaders lost their secondary ray entries.");
            const auto receiver = MakeShared<Material>(std::string(), String(u"Secondary ray receiver"), mirror,
                SurfacePropertyValues{{-1.0f}, {}, {1.0f}});
            sheet->SetMaterial(receiver);
            const auto targetTransform = Transformf
            {
                .Position = Vector3f(-7.0f, 0.0f, -10.0f),
                .Scale = Vector3f(0.4f, 0.6f, 1.0f),
            };
            const auto makeTarget = [&]
            {
                const auto actor = scene->CreateActor();
                actor->GetTransform() = targetTransform;
                const auto component = actor->AddComponent<StaticMeshComponent>();
                component->SetMesh(mappedQuad);
                component->SetMaterial(MakeShared<Material>(std::string(), String(u"Secondary ray target"), offsetShader,
                    SurfacePropertyValues{}));
                return actor;
            };
            const auto nearTarget = makeTarget();
            const auto farTarget = makeTarget();
            const auto setTarget = [&](Actor& actor, bool near, std::array<float, 4> color)
            {
                const std::array<float, 4> shift = near ? std::array{2.5f, 0.0f, 1.0f, 0.0f} : std::array<float, 4>{};
                actor.GetComponent<StaticMeshComponent>()->GetMaterial()->SetSurface(offsetShader,
                    SurfacePropertyValues{{}, {}, shift, {}, color}, {});
            };
            const auto deep = scene->CreateActor();
            deep->GetTransform().Position = Vector3f(-8.0f, 0.0f, -11.0f);
            const auto deepMesh = deep->AddComponent<StaticMeshComponent>();
            deepMesh->SetMesh(quad);
            const auto unlit = assets.LoadShader("0d559df5-ff39-40e0-b746-c610b4c0a5e9");
            deepMesh->SetMaterial(MakeShared<Material>(std::string(), String(u"Secondary ray opaque backdrop"),
                unlit, SurfacePropertyValues{{0.0f, 0.0f, 1.0f, 1.0f}}));
            const auto stop = scene->CreateActor();
            stop->GetTransform().Position = Vector3f(-5.0f, 0.0f, -8.0f);
            const auto stopMesh = stop->AddComponent<StaticMeshComponent>();
            stopMesh->SetMesh(quad);
            stopMesh->SetMaterial(deepMesh->GetMaterial());
            occluder->SetActive(false);
            settings.ToneMapping.ExposureStops = 0.0f;

            const std::array halfRed{1.0f, 0.0f, 0.0f, 0.5f};
            const std::array halfGreen{0.0f, 1.0f, 0.0f, 0.5f};
            for (const bool transmits : {false, true})
            {
                receiver->SetSurface(mirror, SurfacePropertyValues{{transmits ? 1.0f : -1.0f},
                    {transmits ? 1.0f : 0.0f}, {1.0f}}, {});
                settings.Reflections = transmits ? ReflectionMethod::None : ReflectionMethod::RayTraced;
                settings.Transparency = TransparencyMethod::RayTraced;
                stop->SetActive(false);
                setTarget(*nearTarget, true, halfRed);
                setTarget(*farTarget, false, halfGreen);
                const auto redFirst = render();
                setTarget(*nearTarget, false, halfRed);
                setTarget(*farTarget, true, halfGreen);
                const auto greenFirst = render();
                stop->SetActive(true);
                const auto occluded = render();
                // A same-size replacement must invalidate the static table and the TLAS immediately.
                auto edited = *quad->GetData();
                for (auto& position : edited.Positions)
                {
                    position[1] += 5.0f;
                }
                stopMesh->SetMesh(MakeShared<StaticMesh>(std::move(edited)));
                const auto excavated = render();
                stopMesh->SetMesh(quad);
                stop->SetActive(false);
                settings.Transparency = TransparencyMethod::Rasterized;
                const auto fallback = render();
                for (const auto& view : views)
                {
                    const auto x = view.View.GetViewport().X + 48;
                    const auto redPixel = sample(redFirst, x, 48);
                    const auto greenPixel = sample(greenFirst, x, 48);
                    const std::array<uint8_t, 3> opaqueBlue{0, 0, 255};
                    std::cout << "Secondary " << (transmits ? "transmission" : "reflection") << " (R/G/B): "
                        << int(redPixel[0]) << '/' << int(redPixel[1]) << '/' << int(redPixel[2]) << " vs "
                        << int(greenPixel[0]) << '/' << int(greenPixel[1]) << '/' << int(greenPixel[2]) << '\n';
                    Require(std::abs(redPixel[0] - 188) <= 2 && std::abs(redPixel[1] - 137) <= 2 &&
                        std::abs(redPixel[2] - 137) <= 2 && greenPixel[0] == redPixel[1] &&
                        greenPixel[1] == redPixel[0] && greenPixel[2] == redPixel[2],
                        "Secondary rays lost the updated offscreen intersection order, hit color, or opaque backdrop.");
                    Require(sample(excavated, x, 48) == greenPixel,
                        "The replaced opaque mesh still occluded the secondary ray for one frame.");
                    Require(sample(occluded, x, 48) == opaqueBlue && sample(fallback, x, 48) == opaqueBlue,
                        "Secondary hits were not bounded by opaque depth or leaked into the raster path.");
                }
            }
            settings.Transparency = TransparencyMethod::RayTraced;
            deep->SetActive(false);
            receiver->SetSurface(mirror, SurfacePropertyValues{{1.0f}, {2.0f}, {1.0f}}, {});
            Require(sample(render(), 48, 48) == std::array<uint8_t, 3>{0, 255, 0},
                "A valid transmission ray with no opaque hit must report a missing distance.");
            nearTarget->SetActive(false);
            farTarget->SetActive(false);
            occluder->SetActive(true);
        }

        // Move an entirely offscreen mesh into view in local space. A UV-dependent
        // slope changes the silhouette and a Z shift crosses the opaque strip.
        settings.ToneMapping.ExposureStops = 0.0f;
        settings.Reflections = ReflectionMethod::None;
        occluder->GetTransform().Position = Vector3f(0.0f, 0.0f, -2.5f);
        occluder->GetTransform().Scale = Vector3f(1.0f, 0.15f, 1.0f);
        red->GetTransform().Position[0] = 3.5f;
        red->GetTransform().Scale = Vector3f(0.5f, 0.55f, 1.0f);
        const auto material = MakeShared<Material>(std::string(), String(u"Offset Probe"), offsetShader, SurfacePropertyValues{});
        sheet->SetMaterial(material);
        const auto unshifted = render();
        const auto offsetValues = [](float slope, float z, float side, const std::array<float, 4>& color) -> SurfacePropertyValues
        {
            return
            {
                {}, {}, {-7.0f, 0.0f, z, side}, {slope, 0.0f, 0.0f, 0.0f}, color,
            };
        };
        const std::array greenColor{0.0f, 1.0f, 0.0f, 1.0f};
        const std::array blueColor{0.0f, 0.0f, 1.0f, 1.0f};
        const auto shift = [&](float slope, float z, const std::array<float, 4>& color)
        {
            material->SetSurface(offsetShader, offsetValues(slope, z, 0.0f, color), {});
            return render();
        };
        Require(offsetShader->GetDeformationShaderData() != nullptr, "The offset shader is missing its compute stage.");
        for (const auto method : {TransparencyMethod::Rasterized, TransparencyMethod::RayTraced})
        {
            settings.Transparency = method;
            const auto raised = shift(1.0f, 1.0f, greenColor);
            const auto recolored = shift(1.0f, 1.0f, blueColor);
            const auto reversed = shift(-1.0f, 1.0f, greenColor);
            auto previewViews = views;
            previewViews[0].AnimationPreviewSeconds = 2.0f;
            const auto preview = CaptureRenderFrame(kSize * 2, kSize, *scene, previewViews, {}, nullptr, settings);
            Require(renderer.RenderOffscreen(preview) == raised && render() == reversed && material->GetValues()[3][0] == -1.0f,
                "Animation preview must move the deformed surface without changing its Material.");
            const auto behind = shift(0.0f, 0.0f, greenColor);
            for (const auto& view : views)
            {
                const auto x = view.View.GetViewport().X + 48;
                const std::array<uint8_t, 3> greenPixel{0, 255, 0};
                const std::array<uint8_t, 3> bluePixel{0, 0, 255};
                Require(sample(raised, x + 11, 26) == greenPixel && sample(raised, x - 11, 26) == sample(unshifted, x - 11, 26) &&
                    sample(reversed, x - 11, 26) == greenPixel && sample(reversed, x + 11, 26) == sample(unshifted, x + 11, 26) &&
                    sample(raised, x, 48) == greenPixel && sample(behind, x, 48) == sample(unshifted, x, 48),
                    "Local vertex offsets lost UV0, live property changes, projected depth or opaque occlusion.");
                Require(sample(recolored, x + 11, 26) == bluePixel && sample(recolored, x, 48) == bluePixel &&
                    sample(recolored, x - 11, 26) == sample(raised, x - 11, 26),
                    "The fifth Material property must change shading on the same deformed triangles.");
            }
        }

        if (renderer.SupportsRayTracing())
        {
            occluder->SetActive(false);
            sceneOverlay->SetActive(true);
            green->GetTransform() = red->GetTransform();
            green->SetActive(true);
            const auto secondSheet = green->GetComponent<StaticMeshComponent>();
            secondSheet->SetMesh(mappedQuad);
            const auto second = MakeShared<Material>(std::string(), String(u"Second Offset Probe"), offsetShader, SurfacePropertyValues{});
            secondSheet->SetMaterial(second);
            const auto cross = [&](float direction)
            {
                material->SetSurface(offsetShader, offsetValues(direction, 1.0f, 1.0f, greenColor), {});
                second->SetSurface(offsetShader, offsetValues(-direction, 1.0f, -1.0f, greenColor), {});
                return render();
            };
            const auto& profiler = renderer.GetGpuProfiler();
            profiler->SetEnabled(true);
            const auto crossed = cross(1.0f);
            const auto initial = profiler->Read();
            const auto swapped = cross(-1.0f);
            const auto moving = profiler->Read();
            Require(swapped == render(), "An unchanged deformation changed the cached ray intersections.");
            const auto paused = profiler->Read();
            profiler->SetEnabled(false);
            if (PLATFORM_WINDOWS)
            {
                Require(initial.FrameId != 0 && moving.FrameId == initial.FrameId + 1 &&
                    paused.FrameId == moving.FrameId + 1 && moving.WaitReason == RhiFenceWait::Readback &&
                    moving.WaitFence == moving.FrameId && moving.QueueDepth == 1 &&
                    moving.Timeline.EncodeStart > 0 && moving.Timeline.EncodeStart <= moving.Timeline.SubmitStart &&
                    moving.Timeline.SubmitStart <= moving.Timeline.SubmitEnd && moving.Timeline.PresentEnd == 0,
                    "Offscreen timings must describe the exact synchronous submission and its fence.");
                Require(initial.SampleNumber > 0 && moving.SampleNumber > initial.SampleNumber &&
                    paused.SampleNumber > moving.SampleNumber &&
                    // The previous frame already used mappedQuad. Adding a second
                    // instance and changing both poses must each write only headers.
                    initial.RaySurfaceStaticUploadBytes == 0 && moving.RaySurfaceStaticUploadBytes == 0 &&
                    initial.RaySurfaceUploadBytes == moving.RaySurfaceUploadBytes &&
                    moving.RaySurfaceUploadBytes > 0 && paused.RaySurfaceUploadBytes == 0,
                    "Ray surface uploads must omit resident UVs and skip unchanged geometry.");
                for (const auto pass : {RhiGpuPass::Deformation, RhiGpuPass::BottomLevel,
                    RhiGpuPass::TopLevel, RhiGpuPass::RaySurfaceCopy})
                {
                    const auto& time = moving.Milliseconds[GpuPassIndex(pass)];
                    Require(time && std::isfinite(*time) && *time >= 0 && !paused.Milliseconds[GpuPassIndex(pass)],
                        "A D3D12 geometry pass was missing or repeated on a cached frame.");
                }
                for (const auto pass : {RhiCpuPass::Encode, RhiCpuPass::RaySurfaceBuild,
                    RhiCpuPass::RaySurfaceUpload, RhiCpuPass::Submit, RhiCpuPass::FenceWait})
                {
                    const auto& time = moving.CpuMilliseconds[CpuPassIndex(pass)];
                    Require(time && std::isfinite(*time) && *time >= 0, "Missing D3D12 CPU timings.");
                }
                Require(!paused.CpuMilliseconds[CpuPassIndex(RhiCpuPass::RaySurfaceBuild)] &&
                    !paused.CpuMilliseconds[CpuPassIndex(RhiCpuPass::RaySurfaceUpload)] &&
                    !paused.CpuMilliseconds[CpuPassIndex(RhiCpuPass::Present)],
                    "A cached offscreen frame should skip ray surface work and Present.");
            }
            for (const auto& view : views)
            {
                const auto x = view.View.GetViewport().X + 48;
                const std::array<uint8_t, 3> redPixel{255, 0, 0};
                const std::array<uint8_t, 3> bluePixel{0, 0, 255};
                Require(sample(crossed, x - 10, 48) == bluePixel && sample(crossed, x + 10, 48) == redPixel &&
                    sample(swapped, x - 10, 48) == redPixel && sample(swapped, x + 10, 48) == bluePixel,
                    "Shared geometry with distinct material offsets lost per-instance depth ordering or the current frame pose.");
            }

            const auto viewOffset = assets.LoadShader("f4731b42-466d-44e8-a768-2ef3a05f71ed");
            Require(viewOffset->GetVertexShaderData() && !viewOffset->GetDeformationShaderData(),
                "A camera-dependent offset must retain its raster vertex stage.");
            const auto& extendedValues = second->GetValues();
            second->SetSurface(viewOffset, {extendedValues[2], extendedValues[3]}, {});
            const auto fallback = render();
            settings.Transparency = TransparencyMethod::Rasterized;
            Require(fallback == render(), "A camera-dependent offset did not keep the frame's layers in the raster pass.");
        }
    }

    void VerifySurfaceMaterials(Engine& engine, Scene& scene)
    {
        std::vector<SharedPtr<StaticMeshComponent>> meshes;
        scene.ForEachActor([&](Actor& actor)
        {
            if (const auto mesh = actor.GetComponent<StaticMeshComponent>(); mesh && mesh->GetMaterial())
            {
                meshes.push_back(mesh);
            }
        });
        Require(meshes.size() == 2, "The Material scene should restore two material-bearing meshes.");
        const auto first = meshes[0]->GetMaterial();
        const auto second = meshes[1]->GetMaterial();
        Require(first != second && first->GetShader().AsPtr() == second->GetShader().AsPtr() &&
            meshes[0]->GetMesh() == meshes[1]->GetMesh(), "The two materials should share one Shader and mesh.");
        Require(first->GetValues()[1][0] == 1.0f && second->GetValues()[1][0] == 1.0f,
            "The Shader default was not applied to a missing Material override.");

        const auto assertTints = [](std::span<const uint8_t> pixels)
        {
            std::size_t rose = 0;
            std::size_t lime = 0;
            for (int32_t y = 35; y < static_cast<int32_t>(kHeight); ++y)
            {
                for (int32_t x = kViewLeft + 1; x < kRightHandle; ++x)
                {
                    const auto offset = 4 * (static_cast<std::size_t>(y) * kWidth + x);
                    const auto r = pixels[offset];
                    const auto g = pixels[offset + 1];
                    const auto b = pixels[offset + 2];
                    rose += r > g + 35 && b > g + 20;
                    lime += g > r + 35 && g > b + 40;
                }
            }
            Require(rose > 100 && lime > 100, "The viewport did not render both Material tints.");
        };

        const auto game = TickWorkspace(engine, kWidth, kHeight, kDeltaTime);
        assertTints(game);
        const auto switchView = Click(MouseButton::Left, kViewLeft + 115, 14);
        const auto sceneView = TickWorkspace(engine, kWidth, kHeight, kDeltaTime, switchView);
        assertTints(sceneView);
        Require(game != sceneView, "Scene View did not replace the Game View frame.");
        const auto executable = PlatformProcess::GetExecutablePath().parent_path();
        AssetRegistry assets({executable / "Assets", std::filesystem::current_path() / "Assets"}, executable / "Shaders");
        Require(assets.Refresh().empty(), "The Material fixture contains invalid asset metadata.");
        SaveScene("Assets/RoundTripMaterial.libeasset", scene);
        Require(assets.Refresh().empty(), "The saved Material scene was not indexed.");
        const auto reloaded = LoadScene("Assets/RoundTripMaterial.libeasset", assets);
        Require(SerializeScene(*reloaded) == SerializeScene(scene), "Saving and reopening changed the Material references.");

        // Drive the real Project -> Selection -> Properties path, using a detached schema only for hit positions.
        constexpr int32_t kBrowserY = static_cast<int32_t>((kHeight - kHandleWidth) * 0.6f) + kHandleWidth + 30;
        constexpr int32_t kAssetRowY = kBrowserY + 59;
        std::size_t filterLength = 0;
        const auto filterAsset = [&](std::u32string_view query)
        {
            std::vector<PlatformEvent> events;
            AppendClick(events, MouseButton::Left, 175, kBrowserY + 14);
            for (std::size_t index = 0; index < filterLength; ++index)
            {
                events.emplace_back(KeyEvent
                {
                    .KeyCode = Key::Backspace, .IsDown = true,
                });
            }
            filterLength = query.size();
            for (const auto scalar : query)
            {
                events.emplace_back(TextInputEvent{scalar});
            }
            (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, events);
        };
        const auto selectMaterial = [&](std::u32string_view name)
        {
            filterAsset(name);
            return TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
                Click(MouseButton::Left, 175, kAssetRowY));
        };
        const auto historyShortcut = [&](Key key)
        {
            const std::array events
            {
                PlatformEvent(KeyEvent{.KeyCode = key, .IsDown = true, .HasShortcutModifier = true}),
                PlatformEvent(KeyEvent{.KeyCode = key}),
            };
            return TickWorkspace(engine, kWidth, kHeight, kDeltaTime, events);
        };
        const auto readFile = [](const std::filesystem::path& path)
        {
            std::ifstream stream(path, std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
        };
        const auto materialPath = assets.FindPath(first->GetGuid()).value();
        const auto metadataPath = GetAssetMetadataPath(materialPath);
        const auto originalFile = readFile(materialPath);
        const auto originalMetadata = readFile(metadataPath);
        const auto originalValues = first->GetValues();
        EditHistory history;
        MaterialAssetEditor document(assets, first.AsRef(), std::filesystem::current_path() / "Assets", history);
        PropertyDrawerRegistry drawers;
        drawers.RegisterAssembly(*EditorWorkspace::StaticType()->GetAssembly());
        PropertiesEditor schema;
        document.Build(schema, drawers);
        const SlateRect propertiesBounds
        {
            static_cast<float>(kRightHandle + kHandleWidth), 30,
            static_cast<float>(kWidth - kRightHandle - kHandleWidth), static_cast<float>(kHeight - 30),
        };
        const auto tint = schema.GetFieldLayout(schema.GetRowLayout(propertiesBounds, 4), {4, 1}).Label;
        const int32_t tintX = static_cast<int32_t>(tint.X + 2);
        const int32_t tintY = static_cast<int32_t>(tint.Y + 10);
        const auto stateRow = schema.GetRowLayout(propertiesBounds, 1).Content;
        const auto equalState = [stateRow](const auto& firstFrame, const auto& secondFrame)
        {
            for (int32_t y = static_cast<int32_t>(stateRow.Y); y < stateRow.Y + stateRow.Height; ++y)
            {
                const auto offset = 4 * (static_cast<std::size_t>(y) * kWidth + static_cast<int32_t>(stateRow.X));
                const auto length = static_cast<std::size_t>(stateRow.Width) * 4;
                if (!std::equal(firstFrame.data() + offset, firstFrame.data() + offset + length, secondFrame.data() + offset))
                {
                    return false;
                }
            }
            return true;
        };
        const auto initial = selectMaterial(U"Rose");
        const std::array<PlatformEvent, 2> preview
        {
            Button(MouseButton::Left, true, tintX, tintY), MouseMoveEvent{tintX + 20, tintY},
        };
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, preview);
        Require(first->GetValues()[0][1] > originalValues[0][1] + 0.1f,
            "Properties did not edit the scene's shared Material instance.");
        const std::array<PlatformEvent, 2> cancel
        {
            KeyEvent{.KeyCode = Key::Escape, .IsDown = true}, Button(MouseButton::Left, false, tintX + 20, tintY),
        };
        const auto cancelled = TickWorkspace(engine, kWidth, kHeight, kDeltaTime, cancel);
        Require(first->GetValues() == originalValues && readFile(materialPath) == originalFile &&
            equalState(cancelled, initial),
            "Cancelling a Material field changed its saved or live value.");
        const auto changed = TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
            Drag(MouseButton::Left, tintX, tintY, 20, 0));
        const auto editedValues = first->GetValues();
        Require(editedValues != originalValues && readFile(materialPath) == originalFile && !equalState(changed, initial),
            "A Material preview was lost or saved without an explicit request.");
        std::size_t changedSurfacePixels = 0;
        for (uint32_t y = 35; y < kHeight; ++y)
        {
            for (int32_t x = kViewLeft + 1; x < kRightHandle; ++x)
            {
                const auto offset = 4 * (static_cast<std::size_t>(y) * kWidth + x);
                changedSurfacePixels += std::abs(int(changed[offset + 1]) - sceneView[offset + 1]) > 12;
            }
        }
        Require(changedSurfacePixels > 100, "A Material edit did not update Scene View rendering.");
        const auto undone = historyShortcut(Key::Z);
        Require(first->GetValues() == originalValues && equalState(undone, initial),
            "Material Undo did not restore the original value and saved state in a single step.");
        (void)historyShortcut(Key::Y);
        Require(first->GetValues() == editedValues, "Material Redo did not restore the live preview.");
        selectMaterial(U"Lime");
        const auto revert = schema.GetRowLayout(propertiesBounds, schema.GetRowCount() - 1).Label;
        selectMaterial(U"Rose");
        Require(first->GetValues() == editedValues, "Changing selection discarded an unsaved Material edit.");
        const auto hiddenMetadata = metadataPath.string() + ".backup";
        std::filesystem::rename(metadataPath, hiddenMetadata);
        const auto failedSave = historyShortcut(Key::S);
        std::filesystem::rename(hiddenMetadata, metadataPath);
        Require(first->GetValues() == editedValues && readFile(materialPath) == originalFile &&
            !equalState(failedSave, changed),
            "A failed Material save lost the draft or changed the source document.");
        // Revert uses the previous save point even after a save attempt failed.
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
            Click(MouseButton::Left, static_cast<int32_t>(revert.X + 15), static_cast<int32_t>(revert.Y + 10)));
        Require(first->GetValues() == originalValues, "A failed Material save changed the Revert baseline.");
        (void)historyShortcut(Key::Z);
        const auto saved = historyShortcut(Key::S);
        Require(readFile(materialPath) != originalFile && readFile(metadataPath) == originalMetadata,
            "Saving a Material failed to preserve its existing metadata.");
        const auto verifySaved = [&]
        {
            AssetRegistry fresh({executable / "Assets", std::filesystem::current_path() / "Assets"}, executable / "Shaders");
            Require(fresh.Refresh().empty(), "Saved Material metadata was not valid.");
            return fresh.LoadMaterial(first->GetGuid());
        };
        Require(verifySaved()->GetValues() == editedValues, "Saved Material parameters did not round-trip.");
        Require(equalState(saved, initial), "Saving an edited Material did not clear the modified indicator.");
        const auto afterSaveUndo = historyShortcut(Key::Z);
        Require(first->GetValues() == originalValues && equalState(afterSaveUndo, changed),
            "Undo across a save point did not mark the Material modified.");
        const auto afterSaveRedo = historyShortcut(Key::Y);
        Require(first->GetValues() == editedValues && equalState(afterSaveRedo, saved) &&
            verifySaved()->GetValues() == editedValues, "Redo across a save point did not restore the saved state.");
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
            Drag(MouseButton::Left, tintX, tintY, 10, 0));
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
            Click(MouseButton::Left, static_cast<int32_t>(revert.X + 15), static_cast<int32_t>(revert.Y + 10)));
        Require(first->GetValues() == editedValues, "Revert did not restore the last saved Material values.");

        const auto choices = schema.GetChoices(3);
        const auto unlitChoice = std::ranges::find(choices, String(u"Unlit.shader"), &PropertiesEditor::Choice::Label);
        Require(unlitChoice != choices.end(), "The Shader picker omitted an engine Shader.");
        const auto shaderButton = schema.GetRowLayout(propertiesBounds, 3).Label;
        const auto shaderY = static_cast<int32_t>(shaderButton.Y + 10);
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
            Click(MouseButton::Left, kWidth - 70, shaderY));
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
            Click(MouseButton::Left, kWidth - 70, shaderY + 4 + static_cast<int32_t>(unlitChoice - choices.begin()) * 22 + 10));
        Require(first->GetShader()->IsUnlit() && first->GetValues()[0] == editedValues[0],
            "Changing Shader did not preserve matching Material properties.");
        (void)historyShortcut(Key::Z);
        Require(first->GetShader().AsPtr() == second->GetShader().AsPtr() && first->GetValues() == editedValues,
            "Shader Undo did not restore the previous Material schema and values.");
        (void)historyShortcut(Key::Y);
        Require(first->GetShader()->IsUnlit() && first->GetValues()[0] == editedValues[0],
            "Shader Redo did not restore the replacement Shader and values.");
        schema.Clear();
        document.Build(schema, drawers);
        const auto revertShader = schema.GetRowLayout(propertiesBounds, schema.GetRowCount() - 1).Label;
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
            Click(MouseButton::Left, static_cast<int32_t>(revertShader.X + 15), static_cast<int32_t>(revertShader.Y + 10)));
        Require(first->GetShader().AsPtr() == second->GetShader().AsPtr() && first->GetValues() == editedValues,
            "Revert did not restore the Material Shader and its parameter layout.");
        selectMaterial(U"Lime");
        const auto limeValues = second->GetValues();
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
            Drag(MouseButton::Left, tintX, tintY, 5, 0));
        Require(second->GetValues() != limeValues && first->GetValues() == editedValues,
            "Asset selection did not redirect the Properties edit target.");
        selectMaterial(U"Rose");
        (void)historyShortcut(Key::Z);
        Require(second->GetValues() == limeValues && first->GetValues() == editedValues,
            "Material Undo did not target the last edited document while another Material was selected.");
        filterAsset(U"");

        constexpr std::string_view kLit = "17e8709e-d8ce-4fa0-9eb9-57dec7ea05ca";
        constexpr std::string_view kUnlit = "bd7dfc69-0839-4626-9bc9-11704ed4ad74";
        const auto lit = assets.LoadMaterial(kLit);
        const auto unlit = assets.LoadMaterial(kUnlit);
        VerifyDeformingMesh(unlit);

        // A restored component must retain its asset references and remain a target for later history entries.
        const auto skeleton = MakeShared<Skeleton>("187b1dd0-b02d-4971-9c40-5ec4c3ed8ba7", u8"Skeleton",
            std::vector<SkeletonNode>
            {
                SkeletonNode
                {
                    .Parent = -1,
                    .Name = u8"Root",
                    .LocalPose = {},
                },
            });
        const auto skeletalAsset = MakeShared<SkeletalMesh>("6159aa04-30fb-4428-9cd9-e342b1907d69", u8"Mesh", skeleton,
            SkeletalMeshData());
        const auto clip = MakeShared<AnimationClip>("f8c449ff-23cc-450a-b01d-3a368ce89081", u8"Clip",
            std::string(skeleton->GetGuid()), 1.0f, true, std::vector<AnimationTrack>());
        const auto historyScene = MakeShared<Scene>();
        EditHistory skeletalHistory;
        SceneEdits sceneEdits(skeletalHistory, nullptr, nullptr);
        const auto actor = MakeShared<Actor>();
        const auto skeletal = actor->AddComponent<SkeletalMeshComponent>();
        skeletal->SetMesh(skeletalAsset);
        skeletal->SetClip(clip);
        skeletal->SetMaterial(lit);
        sceneEdits.AddActor(*historyScene, actor);
        sceneEdits.AssignMaterial(skeletal, unlit);
        skeletalHistory.Undo();
        skeletalHistory.Undo();
        Require(historyScene->GetActorCount() == 0, "Undo did not remove the added skeletal Actor.");
        skeletalHistory.Redo();
        Require(historyScene->GetActorCount() == 1, "Redo did not restore the added skeletal Actor.");
        historyScene->ForEachActor([&](Actor& restored)
        {
            const auto component = restored.GetComponent<SkeletalMeshComponent>();
            Require(component && component->GetMesh() == skeletalAsset.AsPtr() && component->GetClip() == clip.AsPtr() &&
                component->GetMaterial() == lit, "Redo did not restore the skeletal component's asset references.");
            skeletalHistory.Redo();
            Require(component->GetMaterial() == unlit, "Redo did not assign the Material to the restored skeletal component.");
        });
        Require(lit->GetShader()->GetName() == "libe/Lit" && unlit->GetShader()->GetName() == "libe/Unlit",
            "The external project did not resolve both engine shaders.");
        meshes[0]->SetMaterial(lit);

        // Open Engine Assets, enter Materials, and drag Unlit onto the right Box.
        const auto rightBox = FindViewportPixel(sceneView, [](int r, int g, int b)
        {
            return g > r + 35 && g > b + 40;
        });
        constexpr int32_t kFirstAssetY = kAssetRowY;
        constexpr int32_t kSecondAssetY = kFirstAssetY + 22;
        constexpr int32_t kAssetX = 170;
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, Click(MouseButton::Left, 67, kSecondAssetY));
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, Click(MouseButton::Left, kAssetX, kFirstAssetY));
        filterAsset(U"Unlit");
        const auto previousAssignment = meshes[1]->GetMaterial();
        const auto assigned = TickWorkspace(engine, kWidth, kHeight, kDeltaTime, Drag(MouseButton::Left, kAssetX, kFirstAssetY,
            rightBox.X - kAssetX - 8, rightBox.Y - kFirstAssetY + 18));
        Require(meshes[1]->GetMaterial()->GetGuid() == kUnlit, "Dragging the built-in Unlit Material did not apply it.");
        const auto undoneAssignment = ReplayEdit(engine, Key::Z);
        Require(meshes[1]->GetMaterial() == previousAssignment, "Undo did not restore the previous Material assignment.");
        const auto redoneAssignment = ReplayEdit(engine, Key::Y);
        Require(meshes[1]->GetMaterial()->GetGuid() == kUnlit, "Redo did not restore the dropped Material assignment.");
        const auto sameProperties = [](const std::vector<uint8_t>& left, const std::vector<uint8_t>& right)
        {
            constexpr auto kPropertiesX = kRightHandle + kHandleWidth;
            for (std::size_t y = 30; y < kHeight; ++y)
            {
                const auto start = 4 * (y * kWidth + kPropertiesX);
                const auto end = 4 * ((y + 1) * kWidth);
                if (!std::equal(left.data() + start, left.data() + end, right.data() + start))
                {
                    return false;
                }
            }
            return true;
        };
        Require(!sameProperties(assigned, undoneAssignment) && sameProperties(assigned, redoneAssignment),
            "Properties did not refresh the displayed Material assignment during Undo and Redo.");

        const auto owner = meshes[1]->GetOwner()->AsRef();
        ActorInspector actorInspector;
        actorInspector.AddProperty(0);
        ComponentInspector componentInspector;
        componentInspector.RegisterAssembly(*EditorWorkspace::StaticType()->GetAssembly());
        schema.Clear();
        actorInspector.Build(schema, drawers, WeakPtr<Actor>(owner), false, sceneEdits);
        componentInspector.Build(schema, drawers, *owner, nullptr, sceneEdits);
        const auto materialRow = schema.GetRowCount() - 1;
        Require(componentInspector.GetMaterialTargetAt(materialRow) == meshes[1], "Expected the selected Box Material field.");
        const auto materialField = schema.GetFieldLayout(schema.GetRowLayout(propertiesBounds, materialRow),
            {materialRow, 0}).Value;
        const auto fieldX = static_cast<int32_t>(materialField.X + 12);
        const auto fieldY = static_cast<int32_t>(materialField.Y + 10);
        filterAsset(U"Hidden by filter");
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, Click(MouseButton::Left, fieldX, fieldY));
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, Drag(MouseButton::Left, kAssetX, kFirstAssetY,
            fieldX - kAssetX, fieldY - kFirstAssetY));
        Require(meshes[1]->GetMaterial()->GetGuid() == kLit,
            "Revealing the Material did not preserve the Actor inspector and restore the filtered folder for a field drop.");
        (void)ReplayEdit(engine, Key::Z);
        Require(meshes[1]->GetMaterial()->GetGuid() == kUnlit, "Undo did not restore the previous Material after a field drop.");

        const auto light = scene.CreateActor();
        light->GetTransform().Rotation = Quaternionf::FromAxisAngle(Vector3f(1.0f, 0.0f, 0.0f), -0.4f);
        light->AddComponent<DirectionalLightComponent>()->SetIntensity(0.45f);
        // Read surface color without neighborhood blending or the highlight shoulder.
        const auto originalSettings = engine.GetRenderSettings();
        auto settings = originalSettings;
        settings.SmaaEnabled = false;
        settings.ToneMapping.Method = ToneMappingMethod::Clamp;
        engine.SetRenderSettings(settings);
        (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, Click(MouseButton::Left, kViewLeft + 4, 14));

        const auto verifyLightResponse = [&]()
        {
            const auto withLight = TickWorkspace(engine, kWidth, kHeight, kDeltaTime);
            light->SetActive(false);
            const auto withoutLight = TickWorkspace(engine, kWidth, kHeight, kDeltaTime);
            light->SetActive(true);

            int litPixels = 0;
            int unlitPixels = 0;
            for (int32_t y = 70; y < static_cast<int32_t>(kHeight); ++y)
            {
                for (int32_t x = kViewLeft + 1; x < kRightHandle; ++x)
                {
                    const auto offset = 4 * (static_cast<std::size_t>(y) * kWidth + x);
                    const auto before = withoutLight[offset];
                    const auto after = withLight[offset];
                    if (x > kViewX && before == 255 && withoutLight[offset + 1] == 255 && withoutLight[offset + 2] == 255)
                    {
                        Require(after == before && withLight[offset + 1] == 255 && withLight[offset + 2] == 255,
                            "Lighting changed the Unlit surface.");
                        ++unlitPixels;
                    }
                    else if (x < kViewX && before >= 95 && before <= 139 &&
                        withoutLight[offset + 1] == before && withoutLight[offset + 2] == before && after > before + 20)
                    {
                        ++litPixels;
                    }
                }
            }
            Require(litPixels > 100 && unlitPixels > 100, "The built-in Lit and Unlit materials did not render as expected.");
        };
        verifyLightResponse();

        // A singular instance selects the shadow-map path on devices that support ray queries.
        const auto singular = scene.CreateActor();
        singular->GetTransform().Scale = Vector3f(0.0f);
        singular->AddComponent<StaticMeshComponent>()->SetMesh(meshes[0]->GetMesh());
        verifyLightResponse();
        engine.SetRenderSettings(originalSettings);
    }

    void VerifyManagedRefresh(Engine& engine)
    {
        const auto factory = ScriptActorFactory::TakePlayerStartupFactory();
        Require(factory && factory->ManageSession(ScriptSessionOperation::SupportsReload), "Missing reloadable script factory.");
        const auto edit = engine.GetScene();
        const auto actor = factory->Construct(String(u"ReloadProbe.ReloadActor, test.GameScripts"));
        edit->AddActor(actor);
        actor->SetName(String(u"Author"));
        actor->GetTransform().Position = Vector3f(2, 3, 4);
        actor->BeginPlay();
#if defined(LIBE_NATIVE_GAME_MODULE_ID)
        const auto root = PlatformProcess::GetExecutablePath().parent_path().parent_path() / "NativeGame" / "test.Live";
        std::string original;
        std::ifstream(root / "current.txt") >> original;
        Require(!original.empty() && IsGameModuleMapped(root / original), "Missing original game DLL.");
        {
            NativeGamePlay modules;
            const auto producer = edit->CreateActor();
            producer->SetName(String(u"Producer"));
            producer->AddComponent(*modules.GetEditAssembly()->GetTypes().front())->SetTickEnabled(true);
        }
        edit->AddActor(factory->Construct(String(u"ReloadProbe.Receiver, test.GameScripts")));
#endif
        const auto before = SerializeScene(*edit, factory.Get());
        const auto toggle = Click(MouseButton::Left, kWidth / 2, kToolbarHeight / 2);
        const auto play = [&]
        {
            const auto source = engine.GetScene();
            (void)engine.TickOffscreen(kWidth, kHeight + kToolbarHeight, kDeltaTime, toggle);
            const auto playing = engine.GetScene();
            Require(playing && playing != source, "Managed Play did not create its own scene.");
#if defined(LIBE_NATIVE_GAME_MODULE_ID)
            playing->Tick(kDeltaTime);
            Require(playing->FindActorByName(ScriptText{String(u"Received")}) != nullptr,
                "Game DLL event did not reach the C# actor.");
#endif
            (void)engine.TickOffscreen(kWidth, kHeight + kToolbarHeight, kDeltaTime, toggle);
            Require(engine.GetScene() == source && !playing, "Managed Stop did not destroy the Play scene.");
        };
        play();
        play();

        const std::filesystem::path script = "Source/Runtime/GameScripts/Scripts/ReloadActor.cs";
        std::ifstream file("Artifacts/ScriptVariants/Next.txt");
        const std::string next((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        Require(!next.empty(), "Missing edited game script fixture.");
        const auto refresh = [&](const std::string& content, std::u16string_view outcome)
        {
            std::ofstream(script) << content;
            const auto sequence = detail::LatestLogSequence();
            const std::array<PlatformEvent, 1> key
            {
                KeyEvent
                {
                    .KeyCode = Key::R,
                    .IsDown = true,
                    .HasShortcutModifier = true,
                },
            };
            (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, key);
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(45);
            while (!std::ranges::any_of(detail::ReadLogAfter(sequence), [&](const detail::LogEntry& entry)
            {
                return entry.Message.Contains(outcome);
            }))
            {
                if (std::chrono::steady_clock::now() >= deadline)
                {
                    std::ifstream log("Artifacts/Editor/Refresh.log");
                    std::cerr << log.rdbuf();
                    throw std::runtime_error("Managed Ctrl+R did not reach the expected outcome.");
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime);
            }
        };

        refresh("This does not compile.", u"Build failed. See Artifacts/Editor/Refresh.log");
        Require(engine.GetScene() == edit && SerializeScene(*edit, factory.Get()) == before,
            "A failed C# build replaced or changed the edit scene.");
        play();

        auto missingActor = next;
        missingActor.replace(missingActor.find("class ReloadActor"), std::string_view("class ReloadActor").size(), "class RemovedActor");
        refresh(missingActor, u"Refresh failed. See the editor log.");
        Require(engine.GetScene() == edit && SerializeScene(*edit, factory.Get()) == before,
            "A C# scene restore failure replaced or changed the edit scene.");
        play();

#if defined(LIBE_NATIVE_GAME_MODULE_ID)
        // Both ends of the contract must switch to the new value on this same Play.
        const std::filesystem::path implementation = "Source/Runtime/Live/Private/LiveComponent.cpp";
        std::ifstream input(implementation);
        std::string code((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        input.close();
        code.replace(code.find("Progress{17"), 11, "Progress{19");
        std::ofstream(implementation) << code;
#endif
        refresh(next, u"Refresh complete.");
        Require(!edit && !actor && SerializeScene(*engine.GetScene(), factory.Get()) == before,
            "Successful C# refresh did not restore the unsaved edit scene.");
        play();
#if defined(LIBE_NATIVE_GAME_MODULE_ID)
        Require(!IsGameModuleMapped(root / original), "A listener kept the previous game DLL mapped.");
#endif
    }

    struct Probe
    {
        Engine Instance;
        std::exception_ptr Failure;
        std::string_view Mode;
    };

    int32_t RunProbe(void* context, const char*) noexcept
    {
        auto& probe = *static_cast<Probe*>(context);
        try
        {
            if (probe.Mode == "restore-script")
            {
                const auto factory = ScriptActorFactory::TakePlayerStartupFactory();
                Require(static_cast<bool>(factory), "Managed probe factory missing.");
                VerifyScriptSceneProperties(*factory, false);
                return 0;
            }
            auto& engine = probe.Instance;
            engine.InitializeOffscreen();
            GetApplicationDesc().Configure(engine);
            constexpr auto kEditorShadowDefault = PLATFORM_WINDOWS
                ? ShadowMethod::Adaptive16 : ShadowMethod::RayTraced16Upscaled;
            Require(engine.GetRenderSettings().Shadows == kEditorShadowDefault,
                "The editor did not select its platform shadow default.");
            auto settings = engine.GetRenderSettings();
            Require(settings.ToneMapping.Exposure == ExposureMode::Automatic,
                "The editor must start with automatic exposure.");
            Require(settings.Bloom.Enabled && settings.Bloom.Intensity == 0.3f,
                "The editor must start with Bloom enabled at its default intensity.");
            // Keep unrelated workspace pixel comparisons at fixed exposure without bloom.
            settings.ToneMapping.Exposure = ExposureMode::Manual;
            settings.Bloom.Enabled = false;
            engine.SetRenderSettings(settings);

            const auto scene = engine.GetScene();
            if (probe.Mode == "managed-refresh")
            {
                VerifyManagedRefresh(engine);
                return 0;
            }
            if (probe.Mode == "refresh")
            {
                NativeGamePlay original;
                const auto* assembly = original.GetEditAssembly();
                Require(assembly && assembly->GetTypes().size() == 1, "Missing native game component assembly.");
                const auto actor = scene->CreateActor();
                actor->SetName(String(u"Unsaved"));
                actor->AddComponent(*assembly->GetTypes().front())->SetTickEnabled(true);
                namespace fs = std::filesystem;
                const auto meshes = PlatformProcess::GetExecutablePath().parent_path() / "Assets" / "Meshes" / "Primitives";
                fs::create_directories("Assets");
                const fs::path file("Assets/LiveMesh.libeasset");
                fs::copy_file(meshes / "Box.libeasset", file);
                std::ofstream(GetAssetMetadataPath(file)) <<
                    "version: 1\nguid: a11708ef-b32a-43c4-afe2-62efecf7b690\ntype: StaticMesh\n";
                AssetRegistry assets({fs::absolute("Assets")});
                Require(assets.Refresh().empty(), "Could not index the refresh mesh.");
                const auto mesh = assets.LoadStaticMesh(LoadAssetMetadata(file).Guid);
                actor->AddComponent<StaticMeshComponent>()->SetMesh(mesh);
                fs::copy_file(meshes / "Sphere.libeasset", file, fs::copy_options::overwrite_existing);
                const auto before = SerializeScene(*scene);
                Require(before.find(R"("m_speed": "7.25")") != std::string::npos, "Missing original game field.");
                const std::array<PlatformEvent, 1> refresh
                {
                    KeyEvent
                    {
                        .KeyCode = Key::R,
                        .IsDown = true,
                        .HasShortcutModifier = true,
                    },
                };
                (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, refresh);
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(45);
                while (scene && std::chrono::steady_clock::now() < deadline)
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                    (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime);
                }
                if (scene)
                {
                    std::ifstream log("Artifacts/Editor/Refresh.log");
                    std::cerr << log.rdbuf();
                    throw std::runtime_error("Ctrl+R did not install the rebuilt game DLL.");
                }
                const auto refreshed = engine.GetScene();
                bool reimported = false;
                refreshed->ForEachActor([&](const Actor& value)
                {
                    if (const auto component = value.GetComponent<StaticMeshComponent>())
                    {
                        reimported = component->GetMesh()->GetPositions().size() != mesh->GetPositions().size();
                    }
                });
                Require(reimported, "Refresh did not replace the edited mesh by GUID.");
                const auto after = SerializeScene(*refreshed);
                Require(!actor && after.find("Unsaved") != std::string::npos &&
                    after.find(R"("m_moveSpeed": "7.25")") != std::string::npos &&
                    after.find(R"("m_added": "13")") != std::string::npos,
                    "Refresh lost unsaved values or a newly introduced component default.");
                bool previous = false;
                String unsupported;
                const auto oldScene = detail::DeserializeScene(before, assets, nullptr, assembly);
                const auto play = original.Start(*oldScene, unsupported, nullptr, previous);
                Require(play && !previous && SerializeScene(*play) == after,
                    "Play failed to restore the refreshed component.");
                original.Commit();
                play->Tick(1.0f);
                Require(SerializeScene(*play).find(R"("m_moveSpeed": "20.25")") != std::string::npos,
                    "Play did not invoke the newly compiled Tick implementation.");
#if defined(LIBE_NATIVE_GAME_MODULE_ID)
                VerifyGameUnload(assets, before, after);
#endif
                return 0;
            }
            if (probe.Mode == "layout")
            {
                Capture(engine, "layout-restored");
                constexpr int32_t kDockTabX = static_cast<int32_t>(kWidth * 0.31f) + 12;
                const auto moved = TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
                    Drag(MouseButton::Left, 10, 14, kDockTabX - 10, 0));
                const auto contentPixel = (40 * kWidth + kDockTabX) * 4;
                Require(moved[contentPixel] == 255 && moved[contentPixel + 1] == 0 && moved[contentPixel + 2] == 255,
                    "Docking a managed editor window did not move its content.");
                const auto returned = TickWorkspace(engine, kWidth, kHeight, kDeltaTime,
                    Drag(MouseButton::Left, kDockTabX, 14, 10 - kDockTabX, 0));
                const auto returnedPixel = (40 * kWidth + 12) * 4;
                Require(returned[returnedPixel] == 255 && returned[returnedPixel + 1] == 0 && returned[returnedPixel + 2] == 255,
                    "Returning a managed editor window to its original group lost its content.");
                const std::array<PlatformEvent, 1> wheel
                {
                    MouseWheelEvent
                    {
                        .Vertical = -1,
                        .Position = MouseMoveEvent
                        {
                            12, 40,
                        },
                    },
                };
                const auto scrolled = TickWorkspace(engine, kWidth, kHeight, kDeltaTime, wheel);
                Require(scrolled[returnedPixel] == 0 && scrolled[returnedPixel + 1] == 0 && scrolled[returnedPixel + 2] == 255,
                    "A docked editor ScrollBox did not scroll under the wheel's pointer.");
                // Keep the restored custom tab, close its right siblings, then close the final tab.
                (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, MenuAction(10, 69));
                (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, MenuAction(10, 25));
                DockLayout saved;
                saved.Main.Tabs.push_back(String(u"test.first"));
                saved.MainPlacement = WindowPlacement
                {
                    .Normal =
                    {
                        .Position = WindowPoint{-1800, 30},
                        .Width = 1180,
                        .Height = 750,
                    },
                    .IsMaximized = true,
                    .Display = WindowPoint{-960, 540},
                };
                saved.Floating.push_back(FloatingDockLayout
                {
                    .Placement =
                    {
                        .Normal =
                        {
                            .Position = WindowPoint{40, 50},
                            .Width = 480,
                            .Height = 300,
                        },
                    },
                    .Root = DockLayoutNode
                    {
                        .Tabs = {String(u"test.floating")},
                    },
                });
                const auto path = std::filesystem::path("Artifacts/overwrite.layout");
                WriteDockLayout(path, saved);
                saved.Main.Tabs[0] = String(u"test.second");
                WriteDockLayout(path, saved);
                const auto restored = ReadDockLayout(path);
                Require(restored && restored->Main.Tabs == saved.Main.Tabs,
                    "The latest saved layout did not replace the previous session.");
                Require(restored->MainPlacement && restored->MainPlacement->IsMaximized &&
                    restored->MainPlacement->Display && restored->MainPlacement->Display->X == -960 &&
                    restored->MainPlacement->Display->Y == 540 && restored->MainPlacement->Normal.Position.X == -1800 &&
                    restored->MainPlacement->Normal.Position.Y == 30 && restored->MainPlacement->Normal.Width == 1180 &&
                    restored->MainPlacement->Normal.Height == 750 && restored->Floating.size() == 1 &&
                    !restored->Floating[0].Placement.IsMaximized && !restored->Floating[0].Placement.Display &&
                    restored->Floating[0].Placement.Normal.Width == 480,
                    "The saved layout did not preserve the main and floating window placements.");
                return 0;
            }
            if (probe.Mode == "asset-ref")
            {
                VerifyMaterialReferencePickers(engine, *scene);
                return 0;
            }
            if (probe.Mode == "materials")
            {
                VerifyEditTransaction();
                VerifySurfaceMaterials(engine, *scene);
                return 0;
            }
            if (probe.Mode == "restore")
            {
                std::ifstream saved("Assets/Scenes/RenamedScene.libeasset.expected", std::ios::binary);
                Require(saved.is_open(), "Could not read the relocated scene fixture.");
                const std::string expected(std::istreambuf_iterator<char>{saved}, std::istreambuf_iterator<char>{});
                Require(SerializeScene(*scene) == expected,
                    "Editor startup did not restore the renamed scene by GUID.");
                return 0;
            }

            SharedPtr<Actor> camera;
            SharedPtr<Actor> light;
            scene->ForEachActor([&](Actor& actor)
            {
                if (actor.GetName() == String(u"Main Camera") && actor.GetComponent<CameraComponent>())
                {
                    camera = actor.AsRef().AsPtr();
                }
                if (actor.GetComponent<DirectionalLightComponent>())
                {
                    light = actor.AsRef().AsPtr();
                }
            });
            Require(camera && light && scene->GetActorCount() == 2,
                "A new editor scene should contain only the main camera and directional light.");

            if (probe.Mode == "missing")
            {
                return 0;
            }

            VerifySlateImage();
            VerifyEditorRedraw(engine);
            VerifyDpiChanges(engine, *camera);
            const auto factory = ScriptActorFactory::TakePlayerStartupFactory();
            Require(static_cast<bool>(factory), "Managed probe factory missing.");
            VerifyGameViewport(*factory);
            VerifyScriptSceneProperties(*factory, true);
            VerifyComponentInspector(engine, *scene, *factory);


            auto createBox = MainMenuAction(2, 0);
            AppendClick(createBox, MouseButton::Left, 36, 142);
            (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, createBox);
            SharedPtr<Actor> box;
            scene->ForEachActor([&](Actor& actor)
            {
                if (actor.GetName() == String(u"Box") && actor.GetComponent<StaticMeshComponent>())
                {
                    box = actor.AsRef();
                }
            });
            Require(box && scene->GetActorCount() == 3, "Actor > Create Box did not create a Box.");
            box->GetTransform().Position[0] = 1.0f;
            box->GetTransform().Rotation = Quaternionf::FromAxisAngle(Vector3f(0.0f, 1.0f, 0.0f), -0.35f);

#if LIBE_TEST_PIE_PHYSICS
            VerifyPhysicsQueries();
            VerifyCapsuleMovement();
#endif
            VerifyPlayInEditor(engine, *scene, box);
            VerifyShadows(engine, *scene, *camera, *box, *light);
            VerifyLighting(engine, *light);
            VerifyReflections(engine, *scene, *camera, *box, *light);
            VerifyRaySurfaceUpdates();
            VerifyTransparency();

            // Exercise both view rendering and picking with no authored vertex channels beyond position.
            const auto meshComponent = box->GetComponent<StaticMeshComponent>();
            const auto originalMesh = meshComponent->GetMesh();
            const auto positions = originalMesh->GetPositions();
            const auto indices = originalMesh->GetIndices();
            meshComponent->SetMesh(MakeShared<StaticMesh>(StaticMeshData
            {
                .Positions = std::vector(positions.begin(), positions.end()),
                .Indices = std::vector(indices.begin(), indices.end()),
            }));
            VerifyViews(engine, *box);
            meshComponent->SetMesh(originalMesh);

            VerifyInspector(engine, *camera, *box);
            (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, MenuAction(92, 216));
            Require(!light, "Delete Actor did not remove the default Directional Light.");
            VerifyOutliner(engine, scene, camera, box);
            VerifySplitters(engine);
            VerifyActorHierarchy();
            VerifySceneFiles(engine);

            const auto editorScene = engine.GetScene();
            const auto actorCount = editorScene->GetActorCount();
            const auto click = Click(MouseButton::Left, kViewX, kMiddleY);
            (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, click);
            const std::array<PlatformEvent, 1> playAgain
            {
                KeyEvent
                {
                    .KeyCode = Key::F5,
                    .IsDown = true,
                },
            };
            (void)TickWorkspace(engine, kWidth, kHeight, kDeltaTime, playAgain);
            const auto replayScene = engine.GetScene();
            Require(replayScene != editorScene && replayScene->GetActorCount() == actorCount + 1 &&
                editorScene->GetActorCount() == actorCount, "Restarting Play did not leave the editor scene intact.");
            engine.Shutdown();
            Require(!replayScene && !editorScene, "Shutting down did not discard both scenes.");

            return 0;
        }
        catch (...)
        {
            probe.Failure = std::current_exception();
            return 1;
        }
    }
}

int main(int argc, char** argv)
{
    try
    {
        Probe probe;
        if (argc > 2)
        {
            probe.Mode = argv[2];
        }
        const auto* objects = LibeGetObjectBindingApi();
        Require(objects != nullptr, "Cannot initialize the editor binding API.");
        const std::array arguments
        {
            "--project", argc > 1 ? argv[1] : "Game.libeproj",
        };
        const auto result = libe::RunManagedApplication(libe::GetManagedApplicationDesc(), *objects,
            RunProbe, &probe, arguments);
        if (probe.Failure)
        {
            std::rethrow_exception(probe.Failure);
        }
        return result;
    }
    catch (const std::exception& exception)
    {
        std::cerr << exception.what() << '\n';
        return 1;
    }
}

#if defined(LIBE_NATIVE_GAME_MODULE_ID)
#pragma push_macro("TEXT")
#undef TEXT
#include <Windows.h>
#pragma pop_macro("TEXT")

namespace
{
    bool IsGameModuleMapped(const std::filesystem::path& path)
    {
        return GetModuleHandleW(path.c_str()) != nullptr;
    }

    void VerifyGameUnload(const AssetRegistry& assets, const std::string& before, const std::string& after)
    {
        namespace fs = std::filesystem;
        const auto root = PlatformProcess::GetExecutablePath().parent_path().parent_path() / "NativeGame" / "test.Live";
        const auto pointer = root / "current.txt";
        std::string published;
        std::ifstream(pointer) >> published;
        const auto source = root / published;
        const auto stage = [&](char id)
        {
            const auto path = root / std::string(32, id) / source.filename();
            fs::create_directory(path.parent_path());
            fs::copy_file(source, path);
            fs::copy_file(source.parent_path() / "host.sha256", path.parent_path() / "host.sha256");
            return path;
        };
        const std::array copies{stage('a'), stage('b')};
        const auto rejected = stage('c');
        const auto select = [&](const fs::path& file)
        {
            std::ofstream(pointer) << file.lexically_relative(root).generic_string() << '\n';
        };
        const auto mapped = [](const fs::path& file)
        {
            return GetModuleHandleW(file.c_str()) != nullptr;
        };
        const auto count = []
        {
            return fs::exists("Artifacts/UnloadCount") ? fs::file_size("Artifacts/UnloadCount") : 0;
        };
        const auto initial = count();
        const auto initialSequence = detail::LatestLogSequence();
        auto invalid = before;
        invalid.replace(invalid.find("7.25"), 4, "invalid");
        {
            NativeGamePlay modules;
            select(copies[0]);
            for (int index = 0; index < 100; ++index)
            {
                const auto* current = modules.GetEditAssembly();
                if (index % 10 == 0)
                {
                    select(rejected);
                    const auto* candidate = modules.PrepareRefresh();
                    bool failed = false;
                    try
                    {
                        (void)detail::DeserializeScene(invalid, assets, nullptr, candidate);
                    }
                    catch (const std::exception&)
                    {
                        failed = true;
                    }
                    modules.FinishRefresh(false);
                    Require(failed && modules.GetEditAssembly() == current && !mapped(rejected),
                        "Failed migration did not retire the candidate and preserve the edit DLL.");
                }

                select(copies[(index + 1) % 2]);
                const auto* next = modules.PrepareRefresh();
                {
                    const auto migrated = detail::DeserializeScene(before, assets, nullptr, next);
                    Require(SerializeScene(*migrated) == after, "Repeated migration lost scene data.");
                    const auto component = current->GetTypes().front()->CreateInstance();
                    const auto pin = component.Borrow();
                    component.Destroy();
                    modules.FinishRefresh(true);
                    Require(mapped(copies[index % 2]), "A borrowed object lost its DLL before destruction.");
                }
                Require(!mapped(copies[index % 2]), "A retired game DLL remained mapped.");
            }
        }
        select(source);
        Require(!mapped(copies[0]) && !mapped(copies[1]) && count() == initial + 111,
            "Expected one cleanup hook for each retired game DLL.");
        const auto entries = detail::ReadLogAfter(initialSequence);
        Require(std::ranges::count_if(entries, [](const detail::LogEntry& entry)
        {
            return entry.Category.View() == u"Live" && entry.Message.View() == u"Game module retired";
        }) == 111, "Game DLL logs must remain readable in the editor after unload.");
    }
}
#endif
