#include "PlatformApplication.h"
#include <android/configuration.h>
#include <android/native_window.h>
#include <algorithm>
#include <stdexcept>

namespace libe
{
    struct PlatformApplication::State
    {
        ANativeWindow* Window;
        AAssetManager* Assets;
        std::unique_ptr<AConfiguration, decltype(&AConfiguration_delete)> Configuration
        {
            AConfiguration_new(), AConfiguration_delete,
        };
    };

    PlatformApplication::PlatformApplication() noexcept = default;
    PlatformApplication::~PlatformApplication() noexcept = default;

    void PlatformApplication::AttachWindow(uintptr_t windowHandle, void* assetManager)
    {
        if (HasWindow())
        {
            throw std::logic_error("An Android window is already attached.");
        }
        if (!windowHandle || !assetManager)
        {
            throw std::invalid_argument("Android requires a native window and activity asset manager.");
        }

        m_state = std::make_unique<State>(reinterpret_cast<ANativeWindow*>(windowHandle),
            static_cast<AAssetManager*>(assetManager));
    }

    void PlatformApplication::CloseWindow() noexcept
    {
        m_state.reset();
    }

    WindowSurface PlatformApplication::GetWindowSurface() const
    {
        if (!HasWindow())
        {
            throw std::logic_error("No Android window is attached.");
        }

        const auto& state = *m_state;
        AConfiguration_fromAssetManager(state.Configuration.get(), state.Assets);
        const auto density = AConfiguration_getDensity(state.Configuration.get());
        return WindowSurface
        {
            .System = WindowSystem::Android,
            .WindowHandle = reinterpret_cast<uintptr_t>(state.Window),
            .Width = static_cast<uint32_t>(std::max(0, ANativeWindow_getWidth(state.Window))),
            .Height = static_cast<uint32_t>(std::max(0, ANativeWindow_getHeight(state.Window))),
            .DpiScale = density > 0 && density < ACONFIGURATION_DENSITY_ANY ? density / 160.0f : 1.0f,
        };
    }
}
