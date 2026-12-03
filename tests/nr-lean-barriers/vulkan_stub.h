#pragma once
// Host stub for tests/nr-lean-barriers only. The real Vulkan interfaces are compiled by the Windows
// Release build; this stub exists so the transition-batch logic can run and be compared on the host.
#include <cstdint>
#include <vector>

#define VK_NULL_HANDLE nullptr
#define VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER 1000222000
#define VK_IMAGE_ASPECT_COLOR_BIT 1
#define VK_QUEUE_FAMILY_IGNORED (~0u)
#define VK_ACCESS_SHADER_WRITE_BIT (1 << 5)
#define VK_ACCESS_SHADER_READ_BIT (1 << 4)
#define VK_PIPELINE_STAGE_ALL_COMMANDS_BIT 0x00000001u

using VkImage = void*;
using VkDeviceMemory = void*;
using VkImageView = void*;
using VkCommandBuffer = void*;
using VkFormat = int;
constexpr int VK_FORMAT_UNDEFINED = 0;

enum VkImageLayout
{
    VK_IMAGE_LAYOUT_UNDEFINED = 1000,
    VK_IMAGE_LAYOUT_GENERAL = 1001,
    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL = 1005,
    VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL = 1006,
    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL = 1007,
};

struct VkImageSubresourceRange
{
    uint32_t aspectMask;
    uint32_t baseMipLevel;
    uint32_t levelCount;
    uint32_t baseArrayLayer;
    uint32_t layerCount;
};

struct VkImageMemoryBarrier
{
    int32_t sType;
    const void* pNext;
    int32_t srcAccessMask;
    int32_t dstAccessMask;
    int32_t oldLayout;
    int32_t newLayout;
    uint32_t srcQueueFamilyIndex;
    uint32_t dstQueueFamilyIndex;
    VkImage image;
    VkImageSubresourceRange subresourceRange;
};

struct VkMemoryBarrier
{
};
struct VkBufferMemoryBarrier
{
};
using VkPipelineStageFlags = uint32_t;
using VkDependencyFlags = uint32_t;

struct NVSDK_NGX_Resource_VK
{
};

struct RecordedVkBarrier
{
    VkImage image;
    int from;
    int to;

    bool operator==(const RecordedVkBarrier& other) const
    {
        return image == other.image && from == other.from && to == other.to;
    }
};

inline std::vector<std::vector<RecordedVkBarrier>>& VkBarrierLog()
{
    static std::vector<std::vector<RecordedVkBarrier>> log;
    return log;
}

inline void vkCmdPipelineBarrier(VkCommandBuffer, VkPipelineStageFlags, VkPipelineStageFlags, VkDependencyFlags,
                                 uint32_t, const VkMemoryBarrier*, uint32_t, const VkBufferMemoryBarrier*,
                                 uint32_t imageCount, const VkImageMemoryBarrier* barriers)
{
    std::vector<RecordedVkBarrier> call;
    for (uint32_t i = 0; i < imageCount; ++i)
        call.push_back({ barriers[i].image, barriers[i].oldLayout, barriers[i].newLayout });
    VkBarrierLog().push_back(std::move(call));
}
