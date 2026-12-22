// The production DlssNr_Reapply_Vk on every Vulkan device of this machine, against the rule's own C++.
#include "pch.h"
#include <dlssnr/DlssNr_Reapply.h>
#include <shaders/dlssnr/DlssNr_Reapply_Vk.h>

#include <bit>
#include <cstdio>
#include <cstring>
#include <vector>

namespace
{
int errors = 0;
#define VK(call)                                                                                                       \
    if (const VkResult r = (call); r != VK_SUCCESS)                                                                    \
    std::printf("FAIL %s: %d\n", #call, (int) r), std::exit(1)

VKAPI_ATTR VkBool32 VKAPI_CALL Said(VkDebugUtilsMessageSeverityFlagBitsEXT, VkDebugUtilsMessageTypeFlagsEXT,
                                    const VkDebugUtilsMessengerCallbackDataEXT* data, void*)
{
    ++errors;
    std::printf("validation: %s\n", data->pMessage);
    return VK_FALSE;
}

uint16_t Half(float f) // exact for the values used here
{
    if (std::isnan(f))
        return 0x7e00;
    const uint32_t b = std::bit_cast<uint32_t>(f), sign = (b >> 16) & 0x8000;
    if (std::isinf(f))
        return uint16_t(sign | 0x7c00);
    const int exponent = int((b >> 23) & 255) - 112;
    return exponent <= 0 ? uint16_t(sign) : uint16_t(sign | uint32_t(exponent) << 10 | ((b >> 13) & 1023));
}
float Float(uint16_t h)
{
    const int exponent = (h >> 10) & 31, mantissa = h & 1023;
    const float s = h & 0x8000 ? -1.f : 1.f;
    if (exponent == 31)
        return mantissa ? NAN : s * INFINITY;
    return s * (exponent ? std::ldexp(1.f + mantissa / 1024.f, exponent - 15) : std::ldexp(mantissa / 1024.f, -14));
}

struct Image
{
    VkImage image;
    VkDeviceMemory memory;
    VkImageView view;
};

struct Rig
{
    VkPhysicalDevice physical;
    VkDevice device;
    VkQueue queue;
    VkCommandPool pool;

    uint32_t Memory(uint32_t bits, VkMemoryPropertyFlags want) const
    {
        VkPhysicalDeviceMemoryProperties p;
        vkGetPhysicalDeviceMemoryProperties(physical, &p);
        for (uint32_t i = 0; i < p.memoryTypeCount; ++i)
            if (bits >> i & 1 && (p.memoryTypes[i].propertyFlags & want) == want)
                return i;
        std::exit(1);
    }
    Image Make(uint32_t w, uint32_t h) const
    {
        Image out {};
        VkImageCreateInfo info { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = DlssNr_Reapply_Vk::kFormat;
        info.extent = { w, h, 1 };
        info.mipLevels = info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                     VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        VK(vkCreateImage(device, &info, nullptr, &out.image));
        VkMemoryRequirements need;
        vkGetImageMemoryRequirements(device, out.image, &need);
        VkMemoryAllocateInfo allocate { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, need.size,
                                        Memory(need.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) };
        VK(vkAllocateMemory(device, &allocate, nullptr, &out.memory));
        VK(vkBindImageMemory(device, out.image, out.memory, 0));
        VkImageViewCreateInfo view { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        view.image = out.image;
        view.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view.format = info.format;
        view.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        VK(vkCreateImageView(device, &view, nullptr, &out.view));
        return out;
    }
    void Free(Image i) const
    {
        vkDestroyImageView(device, i.view, nullptr);
        vkDestroyImage(device, i.image, nullptr);
        vkFreeMemory(device, i.memory, nullptr);
    }
};

// The route's own barrier: every stage, shader access
void Move(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to, VkAccessFlags src,
          VkAccessFlags dst)
{
    VkImageMemoryBarrier b { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    b.srcAccessMask = src, b.dstAccessMask = dst, b.oldLayout = from, b.newLayout = to, b.image = image;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0,
                         nullptr, 1, &b);
}

float Worst(const Rig& rig, const DlssNr_Reapply_Vk& pass, uint32_t w, uint32_t h, float gain)
{
    const size_t values = size_t(w) * h * 4, bytes = values * 2;
    VkBufferCreateInfo info { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    info.size = bytes * 3;
    info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkBuffer buffer;
    VkDeviceMemory memory;
    VK(vkCreateBuffer(rig.device, &info, nullptr, &buffer));
    VkMemoryRequirements need;
    vkGetBufferMemoryRequirements(rig.device, buffer, &need);
    VkMemoryAllocateInfo allocate { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, need.size,
                                    rig.Memory(need.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                                        VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) };
    VK(vkAllocateMemory(rig.device, &allocate, nullptr, &memory));
    VK(vkBindBufferMemory(rig.device, buffer, memory, 0));
    uint16_t* map;
    VK(vkMapMemory(rig.device, memory, 0, VK_WHOLE_SIZE, 0, (void**) &map));

    uint32_t seed = 1;
    for (size_t i = 0; i < values * 2; ++i)
    {
        seed = seed * 1664525 + 1013904223;
        const uint32_t pick = seed >> 24;
        // Mostly an encoded picture; some passthrough values above one, below zero, and not finite
        const float v = float(seed >> 8 & 0x3fff) / 16384.f;
        map[i] = Half(pick == 0 ? NAN : pick == 1 ? INFINITY : pick < 16 ? v * 8 - 2 : v);
    }

    const Image shown = rig.Make(w, h), answer = rig.Make(w, h), out = rig.Make(w, h);
    VkCommandBufferAllocateInfo one { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, rig.pool,
                                      VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1 };
    VkCommandBuffer cmd;
    VK(vkAllocateCommandBuffers(rig.device, &one, &cmd));
    VkCommandBufferBeginInfo begin { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    VK(vkBeginCommandBuffer(cmd, &begin));
    constexpr auto shader = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    VkBufferImageCopy copy {};
    copy.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    copy.imageExtent = { w, h, 1 };
    for (const Image& image : { shown, answer })
    {
        Move(cmd, image.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
             VK_ACCESS_TRANSFER_WRITE_BIT);
        vkCmdCopyBufferToImage(cmd, buffer, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        Move(cmd, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
             VK_ACCESS_TRANSFER_WRITE_BIT, shader);
        copy.bufferOffset += bytes;
    }
    Move(cmd, out.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, 0, shader);
    pass.Record(cmd, answer.view, shown.view, out.view, { w, h, gain });
    Move(cmd, out.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, shader,
         VK_ACCESS_TRANSFER_READ_BIT);
    vkCmdCopyImageToBuffer(cmd, out.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &copy);
    VkMemoryBarrier host { VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_TRANSFER_WRITE_BIT,
                           VK_ACCESS_HOST_READ_BIT };
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0, nullptr, 0,
                         nullptr);
    VK(vkEndCommandBuffer(cmd));
    VkSubmitInfo submit { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    VK(vkQueueSubmit(rig.queue, 1, &submit, VK_NULL_HANDLE));
    VK(vkQueueWaitIdle(rig.queue));

    // In steps of the 16-bit float, which is what the texture can hold
    float worst = 0;
    for (size_t i = 0; i < values; ++i)
    {
        const float s = Float(map[i]), a = Float(map[values + i]), got = Float(map[values * 2 + i]);
        const float want = i % 4 == 3 ? (std::isfinite(a)   ? a
                                         : std::isfinite(s) ? s
                                                            : 1.f)
                                      : DlssNr::Reapply::Reference::ReapplyChannel(a, s, gain);
        const float step = std::ldexp(1.f, std::max(std::ilogb(std::max(std::abs(want), 1e-4f)), -14) - 10);
        const float off = std::isfinite(got) ? std::abs(got - want) / step : INFINITY;
        worst = std::max(worst, off);
    }

    vkFreeCommandBuffers(rig.device, rig.pool, 1, &cmd);
    for (const Image& image : { shown, answer, out })
        rig.Free(image);
    vkDestroyBuffer(rig.device, buffer, nullptr);
    vkFreeMemory(rig.device, memory, nullptr);
    return worst;
}
} // namespace

int main()
{
    const char* layer = "VK_LAYER_KHRONOS_validation";
    const char* debug = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
    const VkValidationFeatureEnableEXT sync = VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
    VkDebugUtilsMessengerCreateInfoEXT messenger { VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT };
    messenger.messageSeverity =
        VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT;
    messenger.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
    messenger.pfnUserCallback = Said;
    VkValidationFeaturesEXT features { VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT, &messenger, 1, &sync, 0, nullptr };
    VkApplicationInfo app { VK_STRUCTURE_TYPE_APPLICATION_INFO };
    app.apiVersion = VK_API_VERSION_1_1; // the floor of DLSS's Vulkan path
    VkInstanceCreateInfo info { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, &features };
    info.pApplicationInfo = &app;
    info.enabledLayerCount = info.enabledExtensionCount = 1;
    info.ppEnabledLayerNames = &layer;
    info.ppEnabledExtensionNames = &debug;
    VkInstance instance;
    VK(vkCreateInstance(&info, nullptr, &instance));
    VkDebugUtilsMessengerEXT listener;
    VK(((PFN_vkCreateDebugUtilsMessengerEXT) vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"))(
        instance, &messenger, nullptr, &listener));

    uint32_t count = 8;
    VkPhysicalDevice devices[8];
    VK(vkEnumeratePhysicalDevices(instance, &count, devices));
    bool failed = count == 0;
    for (uint32_t d = 0; d < count; ++d)
    {
        VkPhysicalDeviceProperties about;
        vkGetPhysicalDeviceProperties(devices[d], &about);
        const float priority = 1;
        VkDeviceQueueCreateInfo queue { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, 0, 1, &priority };
        const char* push = VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME;
        VkDeviceCreateInfo make { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
        make.queueCreateInfoCount = 1;
        make.pQueueCreateInfos = &queue;
        std::string why;
        Rig rig { devices[d], {}, {}, {} };

        // Without the extension the pass says so and keeps nothing
        VK(vkCreateDevice(devices[d], &make, nullptr, &rig.device));
        DlssNr_Reapply_Vk pass;
        failed |= pass.Create(rig.device, why) != VK_ERROR_EXTENSION_NOT_PRESENT || pass.Ready() || why.empty();
        vkDestroyDevice(rig.device, nullptr);

        make.enabledExtensionCount = 1;
        make.ppEnabledExtensionNames = &push;
        VK(vkCreateDevice(devices[d], &make, nullptr, &rig.device));
        vkGetDeviceQueue(rig.device, 0, 0, &rig.queue);
        VkCommandPoolCreateInfo pool { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
        VK(vkCreateCommandPool(rig.device, &pool, nullptr, &rig.pool));
        VK(pass.Create(rig.device, why));

        for (const auto [w, h] : { std::pair { 1720u, 720u }, { 641u, 363u }, { 7u, 3u } })
            for (const float gain : { 0.f, 0.81f, 1.62f, 18.f })
            {
                const float worst = Worst(rig, pass, w, h, gain);
                const bool ok = worst <= (gain == 0.f ? 0.f : 1.01f);
                failed |= !ok;
                std::printf("%s %s %ux%u gain %.2f: worst %.2f steps\n", ok ? "ok  " : "FAIL", about.deviceName, w, h,
                            gain, worst);
            }

        pass.Destroy();
        vkDestroyCommandPool(rig.device, rig.pool, nullptr);
        vkDestroyDevice(rig.device, nullptr); // validation names anything the pass left behind
    }

    std::printf("%s: %u devices, %d validation messages\n", failed || errors ? "FAIL" : "PASS", count, errors);
    return failed || errors;
}
