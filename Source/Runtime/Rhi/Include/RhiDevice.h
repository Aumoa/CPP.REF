#pragma once

#include <WindowSurface.h>
#include <memory>
#include <string>

namespace libe
{
    enum class GraphicsApi
    {
        Direct3D12,
        Vulkan,
    };

    struct RhiDeviceInfo
    {
        GraphicsApi m_api = GraphicsApi::Direct3D12;
        std::string m_adapterName;
        bool m_isSoftwareAdapter = false;
    };

    // One backend supplies device construction through link-time selection.
    // Device initialization and destruction belong to the engine's main thread.
    class RhiDevice final
    {
    public:
        RhiDevice() noexcept;
        ~RhiDevice() noexcept;

        RhiDevice(const RhiDevice&) = delete;
        RhiDevice& operator=(const RhiDevice&) = delete;
        RhiDevice(RhiDevice&&) = delete;
        RhiDevice& operator=(RhiDevice&&) = delete;

        void Initialize();
        void Initialize(const WindowSurface& surface);
        void Shutdown() noexcept;
        bool IsInitialized() const noexcept;
        const RhiDeviceInfo& GetInfo() const;

    private:
        friend class RhiSwapchain;
        struct State;
        std::unique_ptr<State> m_state;
        RhiDeviceInfo m_info;
    };
}
