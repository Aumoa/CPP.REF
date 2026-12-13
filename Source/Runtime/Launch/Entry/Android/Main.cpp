#include "Launch.h"
#include "PlatformApplication.h"
#include "RhiDevice.h"
#include "RhiSwapchain.h"
#include <android/input.h>
#include <android/log.h>
#include <android/native_activity.h>
#include <exception>
#include <functional>
#include <memory>
#include <stdexcept>

namespace
{
    constexpr auto kTag = "libe";

    struct Activity
    {
        libe::ApplicationDesc Application = libe::GetApplicationDesc();
        libe::PlatformApplication Platform;
        libe::RhiDevice Device;
        libe::RhiSwapchain Swapchain;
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
                return;
            }

            if (!Device.IsInitialized())
            {
                Device.Initialize(surface);
                Swapchain.Initialize(Device);
                __android_log_print(ANDROID_LOG_INFO, kTag, "Vulkan adapter: %s", Device.GetInfo().AdapterName.c_str());
            }

            Application.Render(Swapchain, surface);
            __android_log_print(ANDROID_LOG_INFO, kTag, "Redraw %ux%u", surface.Width, surface.Height);
        }

        void ReleaseGraphics() noexcept
        {
            Swapchain.Shutdown();
            Device.Shutdown();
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
            DetachInput();
            CloseWindow();
        }
    };

    // Finish every event so the system dispatcher can continue even without gameplay input.
    int DrainInput(int, int, void* data)
    {
        auto* activity = static_cast<ANativeActivity*>(data);
        auto* queue = static_cast<Activity*>(activity->instance)->Input;
        AInputEvent* event = nullptr;
        while (AInputQueue_getEvent(queue, &event) >= 0)
        {
            if (AInputQueue_preDispatchEvent(queue, event))
            {
                continue;
            }

            const bool back = AInputEvent_getType(event) == AINPUT_EVENT_TYPE_KEY &&
                AKeyEvent_getKeyCode(event) == AKEYCODE_BACK;
            if (back && AKeyEvent_getAction(event) == AKEY_EVENT_ACTION_UP &&
                !(AKeyEvent_getFlags(event) & AKEY_EVENT_FLAG_CANCELED))
            {
                ANativeActivity_finish(activity);
            }
            AInputQueue_finishEvent(queue, event, back);
        }
        return 1;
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
            __android_log_write(ANDROID_LOG_ERROR, kTag, error.what());
        }
        catch (...)
        {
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
}

extern "C" void ANativeActivity_onCreate(ANativeActivity* activity, void*, size_t)
{
    auto& callbacks = *activity->callbacks;
    callbacks.onDestroy = Destroy;
    callbacks.onResume = [](ANativeActivity* activity)
    {
        Dispatch(activity, [](Activity& state)
        {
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
        Dispatch(activity, &Activity::DetachInput);
    };

    Guard(activity, [&]
    {
        auto state = std::make_unique<Activity>();
        if (!state->Application.Render)
        {
            throw std::invalid_argument("Android requires a Render callback.");
        }
        activity->instance = state.release();
    });
}
