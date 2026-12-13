#include "Launch.h"
#include "Internal/LogHistory.h"
#include "Log.h"
#include "PlatformApplication.h"
#include "MobileGraphics.h"
#if LIBE_WITH_ENGINE
#include "AndroidContent.h"
#endif
#include <android/choreographer.h>
#include <android/input.h>
#include <android/log.h>
#include <android/native_activity.h>
#include <exception>
#include <filesystem>
#include <functional>
#include <memory>
#include <utility>

namespace
{
    constexpr auto kTag = "libe";

    void OnFrame(long, void* data) noexcept;

    struct FrameRequest
    {
        ANativeActivity* Owner;
    };

    struct Activity
    {
        explicit Activity(ANativeActivity* owner)
            : ReadyFrame(std::make_unique<FrameRequest>(owner))
        {
#if LIBE_WITH_ENGINE
            Graphics.ContentRoot = libe::PrepareAndroidContent(*owner);
#endif
        }

        libe::ApplicationDesc Application = libe::GetApplicationDesc();
        libe::MobileGraphics Graphics;
        libe::PlatformApplication& Platform = Graphics.GetPlatform();
        libe::MobileFrameState Frames;
        AChoreographer* Choreographer = AChoreographer_getInstance();
        std::unique_ptr<FrameRequest> ReadyFrame;
        FrameRequest* PendingFrame = nullptr;
        AInputQueue* Input = nullptr;
        bool IsResumed = false;

        void Draw()
        {
            if (!IsResumed || !Platform.HasWindow())
            {
                return;
            }

            const auto surface = Platform.GetWindowSurface();
            if (surface.Width == 0 || surface.Height == 0)
            {
                Frames.Suspend();
                return;
            }

            if (Graphics.Draw(Application, surface, Frames))
            {
                __android_log_print(ANDROID_LOG_INFO, kTag, "Vulkan adapter: %s, Redraw %ux%u",
                    Graphics.GetInfo().AdapterName.c_str(), surface.Width, surface.Height);
            }

            if (ReadyFrame)
            {
                // API 26 supports the original callback. We do not use its long timestamp.
                PendingFrame = ReadyFrame.release();
                AChoreographer_postFrameCallback(Choreographer, OnFrame, PendingFrame);
            }
        }

        void ReleaseGraphics() noexcept
        {
            Frames.Reset();
            Graphics.Shutdown();
        }

        void CloseWindow() noexcept
        {
            ReleaseGraphics();
            if (Platform.HasWindow())
            {
                Platform.CloseWindow();
                __android_log_write(ANDROID_LOG_INFO, kTag, "Window released");
            }
        }

        void DetachInput() noexcept
        {
            if (Input)
            {
                AInputQueue_detachLooper(Input);
                Input = nullptr;
            }
        }

        ~Activity() noexcept
        {
            // Choreographer cannot cancel a posted callback. It owns the request until delivery.
            if (PendingFrame)
            {
                PendingFrame->Owner = nullptr;
            }
            DetachInput();
            CloseWindow();
        }
    };

    bool HandleTouch(libe::MobileFrameState& frames, const AInputEvent* event)
    {
        using libe::TouchPhase;
        const auto action = AMotionEvent_getAction(event);
        const auto index = (action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;
        const auto send = [&](size_t pointer, TouchPhase phase)
        {
            frames.Touch(AMotionEvent_getPointerId(event, pointer), phase,
                AMotionEvent_getX(event, pointer), AMotionEvent_getY(event, pointer));
        };

        switch (action & AMOTION_EVENT_ACTION_MASK)
        {
        case AMOTION_EVENT_ACTION_DOWN:
            frames.CancelTouches();
            send(0, TouchPhase::Began);
            return true;
        case AMOTION_EVENT_ACTION_POINTER_DOWN:
            send(index, TouchPhase::Began);
            return true;
        case AMOTION_EVENT_ACTION_MOVE:
            for (size_t i = 0; i < AMotionEvent_getPointerCount(event); ++i)
            {
                send(i, TouchPhase::Moved);
            }
            return true;
        case AMOTION_EVENT_ACTION_POINTER_UP:
        case AMOTION_EVENT_ACTION_UP:
            send(index, TouchPhase::Ended);
            return true;
        case AMOTION_EVENT_ACTION_CANCEL:
            frames.CancelTouches();
            return true;
        default:
            return false;
        }
    }

    void Destroy(ANativeActivity* activity) noexcept
    {
        std::unique_ptr<Activity> state(static_cast<Activity*>(activity->instance));
        activity->instance = nullptr;
    }

    // All callbacks run on the activity thread. Never unwind through the Android framework.
    template<typename Callback>
    void Guard(ANativeActivity* activity, Callback callback) noexcept
    {
        try
        {
            callback();
            return;
        }
        catch (const std::exception& error)
        {
            libe::detail::LogException(u"NativeActivity failed", error.what(), u"Launch");
            __android_log_write(ANDROID_LOG_ERROR, kTag, error.what());
        }
        catch (...)
        {
            libe::Log::Error(u"Unknown NativeActivity failure", u"Launch");
            __android_log_write(ANDROID_LOG_ERROR, kTag, "Unknown NativeActivity failure");
        }
        Destroy(activity);
        ANativeActivity_finish(activity);
    }

    template<typename Callback>
    void Dispatch(ANativeActivity* activity, Callback callback) noexcept
    {
        // A failed startup or redraw can leave callbacks pending until finish takes effect.
        if (auto* state = static_cast<Activity*>(activity->instance))
        {
            Guard(activity, [&]
            {
                std::invoke(callback, *state);
            });
        }
    }

    int DrainInput(int, int, void* data) noexcept
    {
        auto* activity = static_cast<ANativeActivity*>(data);
        Dispatch(activity, [&](Activity& state)
        {
            auto* queue = state.Input;
            AInputEvent* event = nullptr;
            while (AInputQueue_getEvent(queue, &event) >= 0)
            {
                if (AInputQueue_preDispatchEvent(queue, event))
                {
                    continue;
                }

                const auto type = AInputEvent_getType(event);
                bool handled = false;
                if (type == AINPUT_EVENT_TYPE_MOTION &&
                    (AInputEvent_getSource(event) & AINPUT_SOURCE_TOUCHSCREEN) == AINPUT_SOURCE_TOUCHSCREEN)
                {
                    try
                    {
                        handled = HandleTouch(state.Frames, event);
                    }
                    catch (...)
                    {
                        AInputQueue_finishEvent(queue, event, false);
                        throw;
                    }
                }
                else if (type == AINPUT_EVENT_TYPE_KEY && AKeyEvent_getKeyCode(event) == AKEYCODE_BACK)
                {
                    handled = true;
                    if (AKeyEvent_getAction(event) == AKEY_EVENT_ACTION_UP &&
                        !(AKeyEvent_getFlags(event) & AKEY_EVENT_FLAG_CANCELED))
                    {
                        ANativeActivity_finish(activity);
                    }
                }
                AInputQueue_finishEvent(queue, event, handled);
            }
        });
        return 1;
    }

    void OnFrame(long, void* data) noexcept
    {
        std::unique_ptr<FrameRequest> request(static_cast<FrameRequest*>(data));
        if (request->Owner)
        {
            Dispatch(request->Owner, [&](Activity& state)
            {
                state.PendingFrame = nullptr;
                state.ReadyFrame = std::move(request);
                state.Draw();
            });
        }
    }
}

extern "C" void ANativeActivity_onCreate(ANativeActivity* activity, void*, size_t)
{
    auto& callbacks = *activity->callbacks;
    callbacks.onDestroy = Destroy;
    callbacks.onResume = [](ANativeActivity* activity)
    {
        Dispatch(activity, [](Activity& state)
        {
            libe::Log::Info(u"Resume", u"Launch");
            __android_log_write(ANDROID_LOG_INFO, kTag, "Resume");
            state.IsResumed = true;
            state.Draw();
        });
    };
    callbacks.onPause = [](ANativeActivity* activity)
    {
        Dispatch(activity, [](Activity& state)
        {
            state.IsResumed = false;
            state.Frames.Suspend();
            libe::Log::Info(u"Pause", u"Launch");
            __android_log_write(ANDROID_LOG_INFO, kTag, "Pause");
        });
    };
    callbacks.onStop = [](ANativeActivity* activity)
    {
        // The framework may keep the window alive across a background transition.
        Dispatch(activity, &Activity::ReleaseGraphics);
    };
    callbacks.onNativeWindowCreated = [](ANativeActivity* activity, ANativeWindow* window)
    {
        Dispatch(activity, [&](Activity& state)
        {
            state.Platform.AttachWindow(reinterpret_cast<uintptr_t>(window), activity->assetManager);
            state.Draw();
        });
    };
    callbacks.onNativeWindowResized = [](ANativeActivity* activity, ANativeWindow*)
    {
        Dispatch(activity, &Activity::Draw);
    };
    callbacks.onNativeWindowRedrawNeeded = callbacks.onNativeWindowResized;
    callbacks.onNativeWindowDestroyed = [](ANativeActivity* activity, ANativeWindow*)
    {
        Dispatch(activity, &Activity::CloseWindow);
    };
    callbacks.onInputQueueCreated = [](ANativeActivity* activity, AInputQueue* queue)
    {
        Dispatch(activity, [&](Activity& state)
        {
            state.Input = queue;
            AInputQueue_attachLooper(queue, ALooper_forThread(), ALOOPER_POLL_CALLBACK, DrainInput, activity);
        });
    };
    callbacks.onInputQueueDestroyed = [](ANativeActivity* activity, AInputQueue*)
    {
        Dispatch(activity, [](Activity& state)
        {
            state.DetachInput();
            state.Frames.CancelTouches();
        });
    };

    Guard(activity, [&]
    {
        // NativeActivity may be recreated on the main thread in the same process.
        static bool started = false;
        if (!started)
        {
            if (activity->internalDataPath && *activity->internalDataPath)
            {
                libe::detail::StartLogFile(std::filesystem::path(activity->internalDataPath) / "libmain.so");
            }
            libe::Log::Info(u"Application starting", u"Launch");
            started = true;
        }
        activity->instance = std::make_unique<Activity>(activity).release();
    });
}
