#pragma once
#include <vulkan/vulkan.h>
struct Shader_Vk
{
    static uint32_t FindMemoryType(VkPhysicalDevice, uint32_t, VkMemoryPropertyFlags) { return 0; }
};
struct IFGFeature_Vk
{
    static VkFormat WithoutSrgb(VkFormat);
    static void ImageBarrier(VkCommandBuffer, VkImage, VkFormat, VkImageLayout, VkImageLayout) {}
};
