#pragma once

#ifndef VK_USE_PLATFORM_ANDROID_KHR
#define VK_USE_PLATFORM_ANDROID_KHR
#endif
#include <vulkan/vulkan.h>
#include <cstdint>

// Inventaire des capacites du GPU. Les capacites optionnelles sont detectees,
// jamais supposees : le renderer peut ainsi choisir un chemin HDR ou un fallback.
struct RenderCapabilitiesVk {
    VkPhysicalDeviceProperties properties{};
    VkPhysicalDeviceFeatures features{};
    bool hdrColorAttachment = false;
    bool hdrSampledImage = false;
    bool depthD32 = false;
    bool depthD24S8 = false;
    bool depthD16 = false;
    uint64_t deviceLocalHeapBytes = 0;

    static RenderCapabilitiesVk query(VkPhysicalDevice device);
};
