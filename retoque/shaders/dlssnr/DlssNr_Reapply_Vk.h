#pragma once

// Repeats the model's change instead of running it again, on Vulkan (docs/dlssnr/design/2026-12-22-reapply-pass.md).
// The shader is the D3D12 one, precompile/dlssnr_reapply.hlsl, built with -D VK_MODE.
//
// A plain bundle of handles, as DlssNr_GuideMatch_Vk: it logs nothing and no destructor touches Vulkan.
// tests/nr-reapply/vulkan.py runs it on a real device.

#include <vulkan/vulkan.h>

#include <cstdint>
#include <string>

class DlssNr_Reapply_Vk
{
    VkDevice _device = VK_NULL_HANDLE;
    VkDescriptorSetLayout _setLayout = VK_NULL_HANDLE;
    VkPipelineLayout _layout = VK_NULL_HANDLE;
    VkPipeline _pipeline = VK_NULL_HANDLE;
    PFN_vkCmdPushDescriptorSetKHR _push = nullptr;

  public:
    // dlssnr_reapply.hlsl's push-constant block
    struct Push
    {
        uint32_t Width;
        uint32_t Height;
        float Gain;
    };

    // What the route's surfaces are: the shader names this format, so it needs no device feature
    static constexpr VkFormat kFormat = VK_FORMAT_R16G16B16A16_SFLOAT;

    // On a device with VK_KHR_push_descriptor enabled. VK_SUCCESS, or `why` is set and nothing is kept.
    VkResult Create(VkDevice device, std::string& why);

    bool Ready() const { return _pipeline != VK_NULL_HANDLE; }
    VkDevice Device() const { return _device; }

    // One dispatch. `answer` and `shown` are readable in SHADER_READ_ONLY_OPTIMAL, `out` writable in GENERAL and
    // neither of them; the caller's barriers go around it.
    void Record(VkCommandBuffer cmd, VkImageView answer, VkImageView shown, VkImageView out, const Push& push) const;

    // Only once the GPU is done with it
    void Destroy();
    // The device is gone
    void Abandon() { *this = DlssNr_Reapply_Vk {}; }
};
