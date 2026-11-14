#include <RhiSwapchain.h>
#include "RhiDeviceState.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace libe
{
    namespace
    {
        void Check(VkResult result, const char* operation)
        {
            if (result != VK_SUCCESS)
            {
                throw std::runtime_error(std::string(operation) + " failed (VkResult " + std::to_string(result) + ").");
            }
        }
    }

    struct RhiSwapchain::State
    {
        RhiDevice::State* m_device = nullptr;
        VkSwapchainKHR m_swapchain = VK_NULL_HANDLE;
        VkCommandPool m_pool = VK_NULL_HANDLE;
        VkCommandBuffer m_commands = VK_NULL_HANDLE;
        VkSemaphore m_acquired = VK_NULL_HANDLE;
        VkFence m_fence = VK_NULL_HANDLE;
        std::vector<VkImage> m_images;
        std::vector<VkSemaphore> m_finished;
        std::vector<bool> m_initialized;
        uint32_t m_width = 0;
        uint32_t m_height = 0;
        bool m_needsRecreate = false;

        void DestroySwapchain() noexcept
        {
            for (auto semaphore : m_finished)
            {
                vkDestroySemaphore(m_device->m_device, semaphore, nullptr);
            }

            m_finished.clear();
            m_images.clear();
            m_initialized.clear();
            if (m_swapchain != VK_NULL_HANDLE)
            {
                vkDestroySwapchainKHR(m_device->m_device, m_swapchain, nullptr);
                m_swapchain = VK_NULL_HANDLE;
            }
        }

        ~State() noexcept
        {
            vkDeviceWaitIdle(m_device->m_device);
            DestroySwapchain();
            vkDestroyFence(m_device->m_device, m_fence, nullptr);
            vkDestroySemaphore(m_device->m_device, m_acquired, nullptr);
            vkDestroyCommandPool(m_device->m_device, m_pool, nullptr);
        }

        bool Recreate(uint32_t width, uint32_t height)
        {
            VkSurfaceCapabilitiesKHR capabilities;
            Check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_device->m_physicalDevice, m_device->m_surface,
                &capabilities), "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
            if ((capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) == 0)
            {
                throw std::runtime_error("The Vulkan surface does not support transfer-destination swapchain images.");
            }

            auto extent = capabilities.currentExtent;
            if (extent.width == std::numeric_limits<uint32_t>::max())
            {
                extent.width = std::clamp(width, capabilities.minImageExtent.width, capabilities.maxImageExtent.width);
                extent.height = std::clamp(height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height);
            }

            if (extent.width == 0 || extent.height == 0)
            {
                return false;
            }

            uint32_t count = 0;
            std::vector<VkSurfaceFormatKHR> formats;
            VkResult result;
            do
            {
                Check(vkGetPhysicalDeviceSurfaceFormatsKHR(m_device->m_physicalDevice, m_device->m_surface,
                    &count, nullptr), "Get surface format count");
                formats.resize(count);
                result = vkGetPhysicalDeviceSurfaceFormatsKHR(m_device->m_physicalDevice, m_device->m_surface,
                    &count, formats.data());
            }
            while (result == VK_INCOMPLETE);
            Check(result, "Get surface formats");
            formats.resize(count);
            if (formats.empty())
            {
                throw std::runtime_error("No Vulkan surface formats are available.");
            }

            auto format = formats.front();
            if (formats.size() == 1 && format.format == VK_FORMAT_UNDEFINED)
            {
                format.format = VK_FORMAT_B8G8R8A8_UNORM;
            }

            for (const auto& candidate : formats)
            {
                if ((candidate.format == VK_FORMAT_B8G8R8A8_UNORM || candidate.format == VK_FORMAT_R8G8B8A8_UNORM) &&
                    candidate.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
                {
                    format = candidate;
                    break;
                }
            }

            uint32_t images = capabilities.minImageCount + 1;
            if (capabilities.maxImageCount != 0)
            {
                images = std::min(images, capabilities.maxImageCount);
            }

            VkCompositeAlphaFlagBitsKHR alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
            constexpr VkCompositeAlphaFlagBitsKHR kAlphaModes[]
            {
                VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
                VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
                VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
                VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
            };
            for (auto candidate : kAlphaModes)
            {
                if ((capabilities.supportedCompositeAlpha & candidate) != 0)
                {
                    alpha = candidate;
                    break;
                }
            }

            Check(vkDeviceWaitIdle(m_device->m_device), "Wait before swapchain recreation");
            DestroySwapchain();
            VkSwapchainCreateInfoKHR desc
            {
            };
            desc.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
            desc.surface = m_device->m_surface;
            desc.minImageCount = images;
            desc.imageFormat = format.format;
            desc.imageColorSpace = format.colorSpace;
            desc.imageExtent = extent;
            desc.imageArrayLayers = 1;
            desc.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
            desc.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
            desc.preTransform = capabilities.currentTransform;
            desc.compositeAlpha = alpha;
            desc.presentMode = VK_PRESENT_MODE_FIFO_KHR;
            desc.clipped = VK_TRUE;
            Check(vkCreateSwapchainKHR(m_device->m_device, &desc, nullptr, &m_swapchain), "vkCreateSwapchainKHR");
            do
            {
                Check(vkGetSwapchainImagesKHR(m_device->m_device, m_swapchain, &count, nullptr), "Get swapchain image count");
                m_images.resize(count);
                result = vkGetSwapchainImagesKHR(m_device->m_device, m_swapchain, &count, m_images.data());
            }
            while (result == VK_INCOMPLETE);
            Check(result, "vkGetSwapchainImagesKHR");
            m_images.resize(count);
            m_initialized.assign(count, false);
            m_finished.assign(count, VK_NULL_HANDLE);
            VkSemaphoreCreateInfo semaphore
            {
            };
            semaphore.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
            for (auto& finished : m_finished)
            {
                Check(vkCreateSemaphore(m_device->m_device, &semaphore, nullptr, &finished), "Create per-image present semaphore");
            }

            m_width = width;
            m_height = height;
            m_needsRecreate = false;
            return true;
        }
    };

    RhiSwapchain::RhiSwapchain() noexcept = default;
    RhiSwapchain::~RhiSwapchain() noexcept = default;

    void RhiSwapchain::Initialize(RhiDevice& device)
    {
        if (m_state || !device.IsInitialized() || device.m_state->m_surface == VK_NULL_HANDLE)
        {
            throw std::logic_error("A fresh swapchain and a window-backed device are required.");
        }

        auto state = std::make_unique<State>();
        state->m_device = device.m_state.get();
        VkCommandPoolCreateInfo pool
        {
        };
        pool.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pool.queueFamilyIndex = state->m_device->m_graphicsFamily;
        Check(vkCreateCommandPool(state->m_device->m_device, &pool, nullptr, &state->m_pool), "vkCreateCommandPool");
        VkCommandBufferAllocateInfo commands
        {
        };
        commands.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        commands.commandPool = state->m_pool;
        commands.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        commands.commandBufferCount = 1;
        Check(vkAllocateCommandBuffers(state->m_device->m_device, &commands, &state->m_commands), "vkAllocateCommandBuffers");
        VkSemaphoreCreateInfo semaphore
        {
        };
        semaphore.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        Check(vkCreateSemaphore(state->m_device->m_device, &semaphore, nullptr, &state->m_acquired), "Create acquire semaphore");
        VkFenceCreateInfo fence
        {
        };
        fence.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        Check(vkCreateFence(state->m_device->m_device, &fence, nullptr, &state->m_fence), "vkCreateFence");
        m_state = std::move(state);
    }

    void RhiSwapchain::ClearAndPresent(uint32_t width, uint32_t height, const std::array<float, 4>& clearColor)
    {
        if (!m_state)
        {
            throw std::logic_error("Swapchain is not initialized.");
        }

        if (width == 0 || height == 0)
        {
            return;
        }

        auto& state = *m_state;
        const auto device = state.m_device->m_device;
        for (int attempt = 0; attempt < 3; ++attempt)
        {
            if (state.m_swapchain == VK_NULL_HANDLE || state.m_needsRecreate || state.m_width != width || state.m_height != height)
            {
                if (!state.Recreate(width, height))
                {
                    return;
                }
            }

            Check(vkWaitForFences(device, 1, &state.m_fence, VK_TRUE, 10000000000ULL), "Wait frame fence");
            uint32_t index = 0;
            const auto acquired = vkAcquireNextImageKHR(device, state.m_swapchain, std::numeric_limits<uint64_t>::max(),
                state.m_acquired, VK_NULL_HANDLE, &index);
            if (acquired == VK_ERROR_OUT_OF_DATE_KHR)
            {
                state.m_needsRecreate = true;
                continue;
            }

            if (acquired != VK_SUBOPTIMAL_KHR)
            {
                Check(acquired, "vkAcquireNextImageKHR");
            }

            Check(vkResetCommandBuffer(state.m_commands, 0), "vkResetCommandBuffer");
            VkCommandBufferBeginInfo begin
            {
            };
            begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
            begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            Check(vkBeginCommandBuffer(state.m_commands, &begin), "vkBeginCommandBuffer");
            VkImageMemoryBarrier barrier
            {
            };
            barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.oldLayout = state.m_initialized[index] ? VK_IMAGE_LAYOUT_PRESENT_SRC_KHR : VK_IMAGE_LAYOUT_UNDEFINED;
            barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            barrier.image = state.m_images[index];
            barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            barrier.subresourceRange.levelCount = 1;
            barrier.subresourceRange.layerCount = 1;
            // Match the acquire semaphore's wait stage so the layout transition cannot run before acquisition.
            vkCmdPipelineBarrier(state.m_commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                0, 0, nullptr, 0, nullptr, 1, &barrier);
            const VkClearColorValue color
            {
                .float32 =
                {
                    clearColor[0], clearColor[1], clearColor[2], clearColor[3],
                },
            };
            vkCmdClearColorImage(state.m_commands, state.m_images[index], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                &color, 1, &barrier.subresourceRange);
            barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
            barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            barrier.dstAccessMask = 0;
            vkCmdPipelineBarrier(state.m_commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                0, 0, nullptr, 0, nullptr, 1, &barrier);
            Check(vkEndCommandBuffer(state.m_commands), "vkEndCommandBuffer");
            Check(vkResetFences(device, 1, &state.m_fence), "vkResetFences");
            const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
            VkSubmitInfo submit
            {
            };
            submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
            submit.waitSemaphoreCount = 1;
            submit.pWaitSemaphores = &state.m_acquired;
            submit.pWaitDstStageMask = &waitStage;
            submit.commandBufferCount = 1;
            submit.pCommandBuffers = &state.m_commands;
            submit.signalSemaphoreCount = 1;
            submit.pSignalSemaphores = &state.m_finished[index];
            Check(vkQueueSubmit(state.m_device->m_graphicsQueue, 1, &submit, state.m_fence), "vkQueueSubmit");
            state.m_initialized[index] = true;
            VkPresentInfoKHR present
            {
            };
            present.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
            present.waitSemaphoreCount = 1;
            present.pWaitSemaphores = &state.m_finished[index];
            present.swapchainCount = 1;
            present.pSwapchains = &state.m_swapchain;
            present.pImageIndices = &index;
            const auto result = vkQueuePresentKHR(state.m_device->m_graphicsQueue, &present);
            state.m_needsRecreate = acquired == VK_SUBOPTIMAL_KHR || result == VK_SUBOPTIMAL_KHR || result == VK_ERROR_OUT_OF_DATE_KHR;
            if (result == VK_ERROR_OUT_OF_DATE_KHR)
            {
                continue;
            }

            if (result != VK_SUBOPTIMAL_KHR)
            {
                Check(result, "vkQueuePresentKHR");
            }

            return;
        }

        throw std::runtime_error("Vulkan surface remained out of date after swapchain recreation.");
    }

    void RhiSwapchain::Shutdown() noexcept
    {
        m_state.reset();
    }
}
