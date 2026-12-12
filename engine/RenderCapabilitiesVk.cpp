#include "RenderCapabilitiesVk.h"

RenderCapabilitiesVk RenderCapabilitiesVk::query(VkPhysicalDevice device) {
    RenderCapabilitiesVk result{};
    if (device == VK_NULL_HANDLE) return result;

    vkGetPhysicalDeviceProperties(device, &result.properties);
    vkGetPhysicalDeviceFeatures(device, &result.features);

    VkFormatProperties format{};
    vkGetPhysicalDeviceFormatProperties(device, VK_FORMAT_R16G16B16A16_SFLOAT, &format);
    result.hdrColorAttachment =
        (format.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) != 0;
    result.hdrSampledImage =
        (format.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) != 0;

    vkGetPhysicalDeviceFormatProperties(device, VK_FORMAT_D32_SFLOAT, &format);
    result.depthD32 =
        (format.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) != 0;
    vkGetPhysicalDeviceFormatProperties(device, VK_FORMAT_D24_UNORM_S8_UINT, &format);
    result.depthD24S8 =
        (format.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) != 0;
    vkGetPhysicalDeviceFormatProperties(device, VK_FORMAT_D16_UNORM, &format);
    result.depthD16 =
        (format.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) != 0;

    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceMemoryProperties(device, &memory);
    for (uint32_t i = 0; i < memory.memoryHeapCount; ++i) {
        if (memory.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
            result.deviceLocalHeapBytes += memory.memoryHeaps[i].size;
    }
    return result;
}
