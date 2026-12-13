#include "RhiDeviceState.h"
#include "PlatformDefines.h"

#include <stdexcept>
#include <utility>

namespace libe
{
    RhiDevice::RhiDevice() noexcept = default;
    RhiDevice::~RhiDevice() noexcept = default;

    void RhiDevice::Initialize(const WindowSurface& surface)
    {
        if (IsInitialized())
        {
            throw std::logic_error("RHI device is already initialized.");
        }

        constexpr auto kWindowSystem = PLATFORM_IOS ? WindowSystem::UIKit : WindowSystem::Cocoa;
        if (surface.System != WindowSystem::Unknown &&
            (surface.System != kWindowSystem || surface.WindowHandle == 0))
        {
            throw std::invalid_argument("Metal requires a native view for this platform.");
        }

        @autoreleasepool
        {
            auto state = std::make_shared<State>();
            state->Surface = surface;
            // Create/new APIs return owned references; State releases both without ARC.
            state->Device = MTLCreateSystemDefaultDevice();
            if (state->Device == nil)
            {
                throw std::runtime_error("MTLCreateSystemDefaultDevice found no Metal device.");
            }

            state->GraphicsQueue = [state->Device newCommandQueue];
            if (state->GraphicsQueue == nil)
            {
                throw std::runtime_error("Metal newCommandQueue failed.");
            }

            const char* adapterName = [[state->Device name] UTF8String];
            if (adapterName == nullptr)
            {
                throw std::runtime_error("Cannot encode Metal adapter name as UTF-8.");
            }

            m_info = RhiDeviceInfo
            {
                .Api = GraphicsApi::Metal,
                .AdapterName = adapterName,
                .IsSoftwareAdapter = false,
                .SupportsRayQuery = state->Device.supportsRaytracingFromRender != NO,
                .SupportsRayDispatch = state->Device.supportsRaytracing != NO,
                .MaxTextureDimension = 16384,
            };
            m_state = std::move(state);
        }
    }

    void RhiDevice::Shutdown() noexcept
    {
        m_state.reset();
    }
}
