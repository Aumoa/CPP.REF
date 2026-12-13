#pragma once

#include "WindowSurface.h"
#include <cstdint>
#include <memory>
#include <string>

namespace libe
{
    enum class GraphicsApi
    {
        Direct3D12,
        Vulkan,
        Metal,
    };

    struct RhiDeviceInfo
    {
        GraphicsApi Api = GraphicsApi::Direct3D12;
        std::string AdapterName;
        bool IsSoftwareAdapter = false;
        bool SupportsRayQuery = false;
        bool SupportsRayDispatch = false;
        uint32_t MaxTextureDimension = 0;
        bool SupportsRaySurfaceConstants = true;
        bool SupportsDynamicMeshUpdates = false;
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
        friend class D3d12FrameTarget;
        friend struct VulkanFrameTarget;
        friend class RhiOffscreenTarget;
        friend class RhiPipeline;
        friend class RhiTexture;
        struct State;
        std::shared_ptr<State> m_state;
        RhiDeviceInfo m_info;
    };
}
