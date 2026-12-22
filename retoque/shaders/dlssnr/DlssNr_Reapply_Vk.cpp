#include "pch.h"

#include "DlssNr_Reapply_Vk.h"
#include "precompile/DlssNr_Reapply_Shader_Vk.h"

#include <cstring>
#include <iterator>
#include <vector>

namespace
{
constexpr VkDescriptorSetLayoutBinding kBindings[] = {
    { 0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr }, // gAnswer
    { 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr }, // gShown
    { 2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr }, // gOut
};
} // namespace

VkResult DlssNr_Reapply_Vk::Create(VkDevice device, std::string& why)
{
    if (Ready())
        return VK_SUCCESS;

    _device = device;

    const auto fail = [this, &why](VkResult result, const char* what)
    {
        why = std::string(what) + " could not be made (VkResult " + std::to_string((int) result) + ")";
        if (result == VK_ERROR_DEVICE_LOST)
            Abandon();
        else
            Destroy();
        return result;
    };

    _push = reinterpret_cast<PFN_vkCmdPushDescriptorSetKHR>(vkGetDeviceProcAddr(device, "vkCmdPushDescriptorSetKHR"));
    if (_push == nullptr)
    {
        why = "VK_KHR_push_descriptor is not enabled on the device";
        Abandon();
        return VK_ERROR_EXTENSION_NOT_PRESENT;
    }

    VkDescriptorSetLayoutCreateInfo setInfo { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    setInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    setInfo.bindingCount = (uint32_t) std::size(kBindings);
    setInfo.pBindings = kBindings;
    if (const VkResult result = vkCreateDescriptorSetLayout(device, &setInfo, nullptr, &_setLayout))
        return fail(result, "the descriptor set layout");

    const VkPushConstantRange range { VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Push) };
    VkPipelineLayoutCreateInfo layoutInfo { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &_setLayout;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &range;
    if (const VkResult result = vkCreatePipelineLayout(device, &layoutInfo, nullptr, &_layout))
        return fail(result, "the pipeline layout");

    // The generated array is bytes; pCode must be 4-byte aligned words.
    std::vector<uint32_t> words((sizeof(dlssnr_reapply_spv) + 3) / 4, 0u);
    std::memcpy(words.data(), dlssnr_reapply_spv, sizeof(dlssnr_reapply_spv));

    VkShaderModuleCreateInfo moduleInfo { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    moduleInfo.codeSize = sizeof(dlssnr_reapply_spv);
    moduleInfo.pCode = words.data();
    VkShaderModule module = VK_NULL_HANDLE;
    if (const VkResult result = vkCreateShaderModule(device, &moduleInfo, nullptr, &module))
        return fail(result, "the shader module");

    VkComputePipelineCreateInfo pipelineInfo { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    pipelineInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    pipelineInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    pipelineInfo.stage.module = module;
    pipelineInfo.stage.pName = "CSMain";
    pipelineInfo.layout = _layout;
    const VkResult made = vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &_pipeline);
    if (made != VK_ERROR_DEVICE_LOST)
        vkDestroyShaderModule(device, module, nullptr);
    if (made != VK_SUCCESS)
    {
        _pipeline = VK_NULL_HANDLE;
        return fail(made, "the compute pipeline");
    }

    return VK_SUCCESS;
}

void DlssNr_Reapply_Vk::Record(VkCommandBuffer cmd, VkImageView answer, VkImageView shown, VkImageView out,
                               const Push& push) const
{
    const VkDescriptorImageInfo images[] = {
        { VK_NULL_HANDLE, answer, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
        { VK_NULL_HANDLE, shown, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL },
        { VK_NULL_HANDLE, out, VK_IMAGE_LAYOUT_GENERAL },
    };

    VkWriteDescriptorSet writes[std::size(kBindings)] {};
    for (uint32_t i = 0; i < std::size(kBindings); ++i)
    {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = kBindings[i].descriptorType;
        writes[i].pImageInfo = &images[i];
    }

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, _pipeline);
    _push(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, _layout, 0, (uint32_t) std::size(writes), writes);
    vkCmdPushConstants(cmd, _layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
    vkCmdDispatch(cmd, (push.Width + 7) / 8, (push.Height + 7) / 8, 1);
}

void DlssNr_Reapply_Vk::Destroy()
{
    if (_device != VK_NULL_HANDLE)
    {
        // Each accepts VK_NULL_HANDLE
        vkDestroyPipeline(_device, _pipeline, nullptr);
        vkDestroyPipelineLayout(_device, _layout, nullptr);
        vkDestroyDescriptorSetLayout(_device, _setLayout, nullptr);
    }

    Abandon();
}
