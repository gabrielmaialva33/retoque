#pragma once

#include "SysUtils.h"

#include <shaders/Shader_Vk.h>

// Forward declaration (scoped enum with a fixed underlying type -> complete type) so this header need
// not include Config.h.
enum class Scaler : uint32_t;

class OS_Vk : public Shader_Vk
{
    bool _upsample = false;
    bool _useFsr1 = false;

    // Size the dispatch from the images passed in, not from the current feature
    bool _sizeFromImages = false;

  public:
    OS_Vk(std::string InName, VkDevice InDevice, VkPhysicalDevice InPhysicalDevice, float InRatio);

    // Neural Rendering picks its own filter (DlssNrScalingDownscaler), independent of Output Scaling's
    OS_Vk(std::string InName, VkDevice InDevice, VkPhysicalDevice InPhysicalDevice, bool InUpsample, Scaler InScaler);
    ~OS_Vk() = default;

    // Wrappers to maintain the original public API while using the generalized base methods
    bool CreateImageResource(VkDevice device, VkPhysicalDevice physicalDevice, uint32_t width, uint32_t height,
                             VkFormat format, VkImageUsageFlags usage)
    {
        return Shader_Vk::CreateImageResource(width, height, format, usage);
    }
    void SetImageLayout(VkCommandBuffer cmdBuffer, VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout,
                        VkImageSubresourceRange subresourceRange)
    {
        Shader_Vk::SetImageLayout(cmdBuffer, image, oldLayout, newLayout, subresourceRange);
    }

    bool Dispatch(VkCommandBuffer InCmdList, const VkImageInfo& InResourceView, const VkImageInfo& OutResourceView);
};
