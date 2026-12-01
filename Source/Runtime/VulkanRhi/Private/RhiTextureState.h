#pragma once
#include "RhiTexture.h"
#include "RhiDeviceState.h"
namespace libe
{
    struct RhiTexture::State
    {
        std::shared_ptr<RhiDevice::State> Device;
        VkFormat Format = VK_FORMAT_UNDEFINED;
        uint32_t Width = 0;
        uint32_t Height = 0;
        uint32_t PixelBytes = 4;
        void Upload(const RhiTextureRegion& region, bool initial);
        VkDescriptorSetLayout Layout = VK_NULL_HANDLE;
        VkDescriptorPool Pool = VK_NULL_HANDLE;
        VkDescriptorSet Set = VK_NULL_HANDLE;
        VkSampler Sampler = VK_NULL_HANDLE;
        VkImageView View = VK_NULL_HANDLE;
        VkImage Texture = VK_NULL_HANDLE;
        VkDeviceMemory Memory = VK_NULL_HANDLE;
        VkRenderPass Pass = VK_NULL_HANDLE;
        VkFramebuffer Framebuffer = VK_NULL_HANDLE;

        ~State() noexcept
        {
            if (Device && Device->Device != VK_NULL_HANDLE)
            {
                vkDeviceWaitIdle(Device->Device);
                vkDestroyDescriptorPool(Device->Device, Pool, nullptr);
                vkDestroyDescriptorSetLayout(Device->Device, Layout, nullptr);
                vkDestroySampler(Device->Device, Sampler, nullptr);
                vkDestroyFramebuffer(Device->Device, Framebuffer, nullptr);
                vkDestroyRenderPass(Device->Device, Pass, nullptr);
                vkDestroyImageView(Device->Device, View, nullptr);
                vkDestroyImage(Device->Device, Texture, nullptr);
                vkFreeMemory(Device->Device, Memory, nullptr);
            }
        }
    };

}
