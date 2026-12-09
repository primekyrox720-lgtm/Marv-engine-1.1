#include "VulkanEngine.h"
#include "TextureLoader.h"
#include <android/log.h>
#include <algorithm>
#include <cstddef>
#include <cmath>
#include <cstring>

#define LOG_TAG "VulkanEngine"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

// SPIR-V genere par glslc au moment du build (voir CMakeLists.txt)
static const uint32_t kStaticVertSpv[] = {
#include "static.vert.inc"
};
static const uint32_t kSkinnedVertSpv[] = {
#include "skinned.vert.inc"
};
static const uint32_t kPbrFragSpv[] = {
#include "pbr.frag.inc"
};
static const uint32_t kShadowVertSpv[] = {
#include "shadow.vert.inc"
};
static const uint32_t kShadowSkinnedVertSpv[] = {
#include "shadow_skinned.vert.inc"
};
static const uint32_t kShadowFragSpv[] = {
#include "shadow.frag.inc"
};
static const uint32_t kUiVertSpv[] = {
#include "ui.vert.inc"
};
static const uint32_t kUiFragSpv[] = {
#include "ui.frag.inc"
};

struct UIVertex {
    float x, y;
    float sx, sy, ring, rect;
    float r, g, b, a;
};

VulkanEngine::VulkanEngine(const WorldConfig& config)
    : config_(config), culler_(config.chunkSize, config.viewRadiusChunks) {}

VulkanEngine::~VulkanEngine() { shutdown(); }

bool VulkanEngine::init(ANativeWindow* window, uint32_t width, uint32_t height) {
    if (!window) {
        LOGE("ANativeWindow nul");
        return false;
    }
    window_ = window;
    if (!createInstance()) { LOGE("createInstance"); return false; }
    if (!createSurface(window)) { LOGE("createSurface"); return false; }
    if (!pickPhysicalDevice()) { LOGE("pickPhysicalDevice"); return false; }
    if (!createLogicalDevice()) { LOGE("createLogicalDevice"); return false; }
    if (!createSwapchain(width, height)) { LOGE("createSwapchain"); return false; }
    if (!createDepthResources()) { LOGE("createDepthResources"); return false; }
    if (!createRenderPass()) { LOGE("createRenderPass"); return false; }
    if (!createFramebuffers()) { LOGE("createFramebuffers"); return false; }
    if (!createDescriptorLayoutsAndPool()) { LOGE("createDescriptorLayoutsAndPool"); return false; }
    if (!createTextureSampler()) { LOGE("createTextureSampler"); return false; }
    if (!createShadowResources()) { LOGE("createShadowResources"); return false; }
    if (!createPipelines()) { LOGE("createPipelines"); return false; }
    if (!createUIPipeline()) { LOGE("createUIPipeline"); return false; }
    if (!createCommandPoolAndBuffers()) { LOGE("createCommandPoolAndBuffers"); return false; }
    if (!createSyncObjects()) { LOGE("createSyncObjects"); return false; }
    if (!createFrameResources()) { LOGE("createFrameResources"); return false; }
    if (!createDefaultTextures()) { LOGE("createDefaultTextures"); return false; }

    initialized_ = true;
    LOGI("Moteur Vulkan initialise (%ux%u, GPU %s, MSAA %dx)", swapchainExtent_.width, swapchainExtent_.height, deviceProps_.deviceName,
         static_cast<int>(msaaSamples_));
    return true;
}

void VulkanEngine::setLighting(const LightingState& l) {
    config_.sunDirection = l.sunDirection;
    config_.sunColor = l.sunColor;
    config_.skyAmbient = l.skyAmbient;
    config_.groundAmbient = l.groundAmbient;
    config_.skyFogColor = l.skyFogColor;
    config_.shadowStrength = l.shadowStrength;
}

void VulkanEngine::registerWorldChunks(const std::vector<ChunkDef>& chunks) { culler_.registerChunks(chunks); }
void VulkanEngine::registerModel(const Model* model) { if (model) models_[model->id] = model; }

static void destroyTexture(VkDevice device, GpuTexture& t) {
    if (t.view) vkDestroyImageView(device, t.view, nullptr);
    if (t.image) vkDestroyImage(device, t.image, nullptr);
    if (t.memory) vkFreeMemory(device, t.memory, nullptr);
    t = GpuTexture{};
}

void VulkanEngine::flushPendingDeletes(bool all) {
    if (device_ == VK_NULL_HANDLE) { pendingDeletes_.clear(); return; }
    size_t kept = 0;
    for (size_t i = 0; i < pendingDeletes_.size(); ++i) {
        PendingDelete& pd = pendingDeletes_[i];
        // Liberee entre deux frames : la derniere frame qui l'utilisait est currentFrame-1 au moment de la
        // liberation. Elle est terminee quand on a attendu sa fence, soit maxFramesInFlight frames plus tard.
        bool safe = all || currentFrame_ >= pd.frame + config_.maxFramesInFlight;
        if (!safe) {
            if (kept != i) pendingDeletes_[kept] = std::move(pd);
            ++kept;
            continue;
        }
        for (GpuMesh& m : pd.meshes) {
            vkDestroyBuffer(device_, m.vertexBuffer, nullptr);
            vkFreeMemory(device_, m.vertexMemory, nullptr);
            vkDestroyBuffer(device_, m.indexBuffer, nullptr);
            vkFreeMemory(device_, m.indexMemory, nullptr);
        }
        for (GpuTexture& t : pd.textures) destroyTexture(device_, t);
        if (!pd.sets.empty())
            vkFreeDescriptorSets(device_, descriptorPool_, static_cast<uint32_t>(pd.sets.size()), pd.sets.data());
    }
    pendingDeletes_.resize(kept);
}

void VulkanEngine::releaseModel(Model& model) {
    models_.erase(model.id);
    PendingDelete pd;
    pd.frame = currentFrame_;
    for (const std::string& id : model.gpuMeshIds) {
        auto it = meshes_.find(id);
        if (it == meshes_.end()) continue;
        pd.meshes.push_back(it->second);
        meshes_.erase(it);
    }
    for (const std::string& id : model.gpuMaterialIds) {
        auto it = materials_.find(id);
        if (it == materials_.end()) continue;
        if (it->second.descriptorSet) pd.sets.push_back(it->second.descriptorSet);
        materials_.erase(it);
    }
    for (const std::string& id : model.gpuTextureIds) {
        auto it = textures_.find(id);
        if (it == textures_.end()) continue;
        pd.textures.push_back(it->second);
        textures_.erase(it);
    }
    model.gpuMeshIds.clear();
    model.gpuMaterialIds.clear();
    model.gpuTextureIds.clear();
    if (!pd.meshes.empty() || !pd.textures.empty() || !pd.sets.empty()) pendingDeletes_.push_back(std::move(pd));
}

void VulkanEngine::setCamera(Vec3 pos, Vec3 target, float fovDegrees) {
    cameraPos_ = pos;
    cameraTarget_ = target;
    fovDegrees_ = fovDegrees;
    float aspect = (swapchainExtent_.height > 0)
        ? static_cast<float>(swapchainExtent_.width) / static_cast<float>(swapchainExtent_.height)
        : 16.0f / 9.0f;
    Mat4 view = Mat4::lookAt(pos, target, {0.0f, 1.0f, 0.0f});
    Mat4 proj = Mat4::perspectiveVulkan(fovDegrees * kPi / 180.0f, aspect, 0.1f, 600.0f);
    viewProj_ = Mat4::multiply(proj, view);

    float rowMajor[16];
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) rowMajor[r * 4 + c] = viewProj_.m[c * 4 + r];
    culler_.updateFrustum(rowMajor);
}

// ---------------------------------------------------------------------------
// Initialisation Vulkan
// ---------------------------------------------------------------------------
bool VulkanEngine::createInstance() {
    VkApplicationInfo appInfo{};
    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = "MarvEngine";
    appInfo.applicationVersion = VK_MAKE_VERSION(1, 1, 0);
    appInfo.pEngineName = "MarvEngine";
    appInfo.engineVersion = VK_MAKE_VERSION(1, 1, 0);
    appInfo.apiVersion = VK_API_VERSION_1_0;

    const char* extensions[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_ANDROID_SURFACE_EXTENSION_NAME};
    VkInstanceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    createInfo.pApplicationInfo = &appInfo;
    createInfo.enabledExtensionCount = 2;
    createInfo.ppEnabledExtensionNames = extensions;
    return vkCreateInstance(&createInfo, nullptr, &instance_) == VK_SUCCESS;
}

bool VulkanEngine::createSurface(ANativeWindow* window) {
    VkAndroidSurfaceCreateInfoKHR createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR;
    createInfo.window = window;
    return vkCreateAndroidSurfaceKHR(instance_, &createInfo, nullptr, &surface_) == VK_SUCCESS;
}

bool VulkanEngine::pickPhysicalDevice() {
    uint32_t deviceCount = 0;
    vkEnumeratePhysicalDevices(instance_, &deviceCount, nullptr);
    if (deviceCount == 0) return false;
    std::vector<VkPhysicalDevice> devices(deviceCount);
    vkEnumeratePhysicalDevices(instance_, &deviceCount, devices.data());

    for (const auto& dev : devices) {
        uint32_t queueCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(dev, &queueCount, nullptr);
        std::vector<VkQueueFamilyProperties> queues(queueCount);
        vkGetPhysicalDeviceQueueFamilyProperties(dev, &queueCount, queues.data());
        for (uint32_t i = 0; i < queueCount; ++i) {
            VkBool32 presentSupport = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(dev, i, surface_, &presentSupport);
            if ((queues[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && presentSupport) {
                physicalDevice_ = dev;
                graphicsQueueFamily_ = i;
                vkGetPhysicalDeviceProperties(dev, &deviceProps_);
                VkPhysicalDeviceFeatures feats{};
                vkGetPhysicalDeviceFeatures(dev, &feats);
                anisotropySupported_ = feats.samplerAnisotropy == VK_TRUE;
                // MSAA 4x : bords nets sur les voitures, persos et (plus tard) les feuillages via alpha-to-coverage.
                // Quasi gratuit sur les GPU mobiles a tuiles (Mali, Adreno) : la resolution se fait en memoire tuile.
                VkSampleCountFlags counts = deviceProps_.limits.framebufferColorSampleCounts &
                                            deviceProps_.limits.framebufferDepthSampleCounts;
                msaaSamples_ = (counts & VK_SAMPLE_COUNT_4_BIT) ? VK_SAMPLE_COUNT_4_BIT : VK_SAMPLE_COUNT_1_BIT;
                return true;
            }
        }
    }
    return false;
}

bool VulkanEngine::createLogicalDevice() {
    float queuePriority = 1.0f;
    VkDeviceQueueCreateInfo queueCreateInfo{};
    queueCreateInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queueCreateInfo.queueFamilyIndex = graphicsQueueFamily_;
    queueCreateInfo.queueCount = 1;
    queueCreateInfo.pQueuePriorities = &queuePriority;

    const char* deviceExtensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    VkPhysicalDeviceFeatures features{};
    features.samplerAnisotropy = anisotropySupported_ ? VK_TRUE : VK_FALSE;

    VkDeviceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    createInfo.queueCreateInfoCount = 1;
    createInfo.pQueueCreateInfos = &queueCreateInfo;
    createInfo.enabledExtensionCount = 1;
    createInfo.ppEnabledExtensionNames = deviceExtensions;
    createInfo.pEnabledFeatures = &features;
    if (vkCreateDevice(physicalDevice_, &createInfo, nullptr, &device_) != VK_SUCCESS) return false;
    vkGetDeviceQueue(device_, graphicsQueueFamily_, 0, &graphicsQueue_);
    return true;
}

bool VulkanEngine::createSwapchain(uint32_t width, uint32_t height) {
    VkSurfaceCapabilitiesKHR caps;
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physicalDevice_, surface_, &caps);

    uint32_t formatCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice_, surface_, &formatCount, nullptr);
    if (formatCount == 0) return false;
    std::vector<VkSurfaceFormatKHR> formats(formatCount);
    vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice_, surface_, &formatCount, formats.data());

    VkSurfaceFormatKHR chosen = formats[0];
    for (const auto& fmt : formats) {
        if (fmt.format == VK_FORMAT_R8G8B8A8_SRGB || fmt.format == VK_FORMAT_B8G8R8A8_SRGB) { chosen = fmt; break; }
        if (fmt.format == VK_FORMAT_R8G8B8A8_UNORM || fmt.format == VK_FORMAT_B8G8R8A8_UNORM) chosen = fmt;
    }
    swapchainFormat_ = chosen.format;
    swapchainIsSrgb_ = chosen.format == VK_FORMAT_R8G8B8A8_SRGB || chosen.format == VK_FORMAT_B8G8R8A8_SRGB;

    if (caps.currentExtent.width != 0xFFFFFFFFu && caps.currentExtent.width > 0) {
        swapchainExtent_ = caps.currentExtent;
    } else {
        swapchainExtent_.width = std::clamp(width, caps.minImageExtent.width, caps.maxImageExtent.width);
        swapchainExtent_.height = std::clamp(height, caps.minImageExtent.height, caps.maxImageExtent.height);
    }
    if (swapchainExtent_.width == 0 || swapchainExtent_.height == 0) return false;

    uint32_t imageCount = std::max(config_.maxFramesInFlight + 1, caps.minImageCount);
    if (caps.maxImageCount > 0) imageCount = std::min(imageCount, caps.maxImageCount);

    VkCompositeAlphaFlagBitsKHR composite = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if (!(caps.supportedCompositeAlpha & composite)) composite = VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;

    VkSwapchainCreateInfoKHR createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    createInfo.surface = surface_;
    createInfo.minImageCount = imageCount;
    createInfo.imageFormat = swapchainFormat_;
    createInfo.imageColorSpace = chosen.colorSpace;
    createInfo.imageExtent = swapchainExtent_;
    createInfo.imageArrayLayers = 1;
    createInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    createInfo.preTransform = (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
                                  ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR : caps.currentTransform;
    createInfo.compositeAlpha = composite;
    createInfo.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    createInfo.clipped = VK_TRUE;
    if (vkCreateSwapchainKHR(device_, &createInfo, nullptr, &swapchain_) != VK_SUCCESS) return false;

    vkGetSwapchainImagesKHR(device_, swapchain_, &imageCount, nullptr);
    swapchainImages_.resize(imageCount);
    vkGetSwapchainImagesKHR(device_, swapchain_, &imageCount, swapchainImages_.data());

    swapchainImageViews_.resize(imageCount);
    for (uint32_t i = 0; i < imageCount; ++i) {
        VkImageViewCreateInfo viewInfo{};
        viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        viewInfo.image = swapchainImages_[i];
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = swapchainFormat_;
        viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        viewInfo.subresourceRange.levelCount = 1;
        viewInfo.subresourceRange.layerCount = 1;
        if (vkCreateImageView(device_, &viewInfo, nullptr, &swapchainImageViews_[i]) != VK_SUCCESS) return false;
    }
    return true;
}

bool VulkanEngine::createDepthResources() {
    const VkFormat candidates[] = {VK_FORMAT_D32_SFLOAT, VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D16_UNORM};
    for (VkFormat f : candidates) {
        VkFormatProperties props;
        vkGetPhysicalDeviceFormatProperties(physicalDevice_, f, &props);
        if (props.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) { depthFormat_ = f; break; }
    }

    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.extent = {swapchainExtent_.width, swapchainExtent_.height, 1};
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.format = depthFormat_;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imageInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    imageInfo.samples = msaaSamples_;
    if (vkCreateImage(device_, &imageInfo, nullptr, &depthImage_) != VK_SUCCESS) return false;

    VkMemoryRequirements memReq;
    vkGetImageMemoryRequirements(device_, depthImage_, &memReq);
    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memReq.size;
    allocInfo.memoryTypeIndex = findMemoryType(memReq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (allocInfo.memoryTypeIndex == UINT32_MAX) {
        vkDestroyImage(device_, depthImage_, nullptr);
        depthImage_ = VK_NULL_HANDLE;
        return false;
    }
    if (vkAllocateMemory(device_, &allocInfo, nullptr, &depthMemory_) != VK_SUCCESS) {
        vkDestroyImage(device_, depthImage_, nullptr);
        depthImage_ = VK_NULL_HANDLE;
        return false;
    }
    if (vkBindImageMemory(device_, depthImage_, depthMemory_, 0) != VK_SUCCESS) {
        vkFreeMemory(device_, depthMemory_, nullptr);
        depthMemory_ = VK_NULL_HANDLE;
        vkDestroyImage(device_, depthImage_, nullptr);
        depthImage_ = VK_NULL_HANDLE;
        return false;
    }

    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = depthImage_;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = depthFormat_;
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    viewInfo.subresourceRange.levelCount = 1;
    viewInfo.subresourceRange.layerCount = 1;
    if (vkCreateImageView(device_, &viewInfo, nullptr, &depthImageView_) != VK_SUCCESS) return false;
    return createMsaaColor();
}

bool VulkanEngine::createMsaaColor() {
    if (msaaSamples_ == VK_SAMPLE_COUNT_1_BIT) return true;
    VkImageCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.extent = {swapchainExtent_.width, swapchainExtent_.height, 1};
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.format = swapchainFormat_;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    ci.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT;
    ci.samples = msaaSamples_;
    if (vkCreateImage(device_, &ci, nullptr, &msaaColorImage_) != VK_SUCCESS) return false;

    VkMemoryRequirements mr;
    vkGetImageMemoryRequirements(device_, msaaColorImage_, &mr);
    // Memoire "lazily allocated" si dispo : sur mobile l'image multi-echantillons ne quitte jamais la tuile
    VkPhysicalDeviceMemoryProperties memProps;
    vkGetPhysicalDeviceMemoryProperties(physicalDevice_, &memProps);
    uint32_t typeIndex = UINT32_MAX;
    for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
        VkMemoryPropertyFlags f = memProps.memoryTypes[i].propertyFlags;
        if ((mr.memoryTypeBits & (1u << i)) && (f & VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT)) { typeIndex = i; break; }
    }
    if (typeIndex == UINT32_MAX) typeIndex = findMemoryType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (typeIndex == UINT32_MAX) {
        vkDestroyImage(device_, msaaColorImage_, nullptr);
        msaaColorImage_ = VK_NULL_HANDLE;
        return false;
    }
    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = mr.size;
    ai.memoryTypeIndex = typeIndex;
    if (vkAllocateMemory(device_, &ai, nullptr, &msaaColorMemory_) != VK_SUCCESS) {
        vkDestroyImage(device_, msaaColorImage_, nullptr);
        msaaColorImage_ = VK_NULL_HANDLE;
        return false;
    }
    if (vkBindImageMemory(device_, msaaColorImage_, msaaColorMemory_, 0) != VK_SUCCESS) {
        vkFreeMemory(device_, msaaColorMemory_, nullptr);
        msaaColorMemory_ = VK_NULL_HANDLE;
        vkDestroyImage(device_, msaaColorImage_, nullptr);
        msaaColorImage_ = VK_NULL_HANDLE;
        return false;
    }

    VkImageViewCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = msaaColorImage_;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = swapchainFormat_;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = 1;
    vi.subresourceRange.layerCount = 1;
    return vkCreateImageView(device_, &vi, nullptr, &msaaColorView_) == VK_SUCCESS;
}

bool VulkanEngine::createRenderPass() {
    const bool msaa = msaaSamples_ != VK_SAMPLE_COUNT_1_BIT;
    VkAttachmentDescription colorAttachment{};
    colorAttachment.format = swapchainFormat_;
    colorAttachment.samples = msaaSamples_;
    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    colorAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    colorAttachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    if (msaa) {
        // L'image multi-echantillons n'est pas conservee : seule la resolution (attachement 2) est presentee
        colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        colorAttachment.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    }
    VkAttachmentDescription resolveAttachment{};
    resolveAttachment.format = swapchainFormat_;
    resolveAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
    resolveAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    resolveAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    resolveAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    resolveAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    resolveAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    resolveAttachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

    VkAttachmentDescription depthAttachment{};
    depthAttachment.format = depthFormat_;
    depthAttachment.samples = msaaSamples_;
    depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depthAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    depthAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depthAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    depthAttachment.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkAttachmentReference colorRef{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkAttachmentReference depthRef{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkAttachmentReference resolveRef{2, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};

    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &colorRef;
    subpass.pDepthStencilAttachment = &depthRef;
    if (msaa) subpass.pResolveAttachments = &resolveRef;

    VkSubpassDependency dependency{};
    dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
    dependency.dstSubpass = 0;
    dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

    VkAttachmentDescription attachments[3] = {colorAttachment, depthAttachment, resolveAttachment};
    VkRenderPassCreateInfo rpInfo{};
    rpInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rpInfo.attachmentCount = msaa ? 3 : 2;
    rpInfo.pAttachments = attachments;
    rpInfo.subpassCount = 1;
    rpInfo.pSubpasses = &subpass;
    rpInfo.dependencyCount = 1;
    rpInfo.pDependencies = &dependency;
    return vkCreateRenderPass(device_, &rpInfo, nullptr, &renderPass_) == VK_SUCCESS;
}

bool VulkanEngine::createFramebuffers() {
    framebuffers_.resize(swapchainImageViews_.size());
    for (size_t i = 0; i < swapchainImageViews_.size(); ++i) {
        const bool msaa = msaaSamples_ != VK_SAMPLE_COUNT_1_BIT;
        VkImageView attachments[3] = {msaa ? msaaColorView_ : swapchainImageViews_[i], depthImageView_, swapchainImageViews_[i]};
        VkFramebufferCreateInfo fbInfo{};
        fbInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fbInfo.renderPass = renderPass_;
        fbInfo.attachmentCount = msaa ? 3 : 2;
        fbInfo.pAttachments = attachments;
        fbInfo.width = swapchainExtent_.width;
        fbInfo.height = swapchainExtent_.height;
        fbInfo.layers = 1;
        if (vkCreateFramebuffer(device_, &fbInfo, nullptr, &framebuffers_[i]) != VK_SUCCESS) return false;
    }
    return true;
}

bool VulkanEngine::createDescriptorLayoutsAndPool() {
    // Set 0 : donnees de frame
    VkDescriptorSetLayoutBinding frameBinding{};
    frameBinding.binding = 0;
    frameBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    frameBinding.descriptorCount = 1;
    frameBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutBinding frameBindings[2] = {frameBinding, {}};
    frameBindings[1].binding = 1;  // shadow map
    frameBindings[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    frameBindings[1].descriptorCount = 1;
    frameBindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo li{};
    li.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    li.bindingCount = 2;
    li.pBindings = frameBindings;
    if (vkCreateDescriptorSetLayout(device_, &li, nullptr, &frameSetLayout_) != VK_SUCCESS) return false;

    // Set 1 : materiau (albedo, normal, ORM, lightmap)
    VkDescriptorSetLayoutBinding matBindings[4]{};
    for (uint32_t i = 0; i < 4; ++i) {
        matBindings[i].binding = i;
        matBindings[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        matBindings[i].descriptorCount = 1;
        matBindings[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    li.bindingCount = 4;
    li.pBindings = matBindings;
    if (vkCreateDescriptorSetLayout(device_, &li, nullptr, &materialSetLayout_) != VK_SUCCESS) return false;

    // Set 2 : palette d'os (UBO dynamique)
    VkDescriptorSetLayoutBinding skinBinding{};
    skinBinding.binding = 0;
    skinBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    skinBinding.descriptorCount = 1;
    skinBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    li.bindingCount = 1;
    li.pBindings = &skinBinding;
    if (vkCreateDescriptorSetLayout(device_, &li, nullptr, &skinSetLayout_) != VK_SUCCESS) return false;

    VkDescriptorPoolSize poolSizes[3] = {
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4 * 4096 + 16},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 16},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 16},
    };
    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.poolSizeCount = 3;
    poolInfo.pPoolSizes = poolSizes;
    poolInfo.maxSets = 4096 + 32;
    // Les materiaux des modeles streames sont liberes un par un (VulkanEngine::releaseModel)
    poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    return vkCreateDescriptorPool(device_, &poolInfo, nullptr, &descriptorPool_) == VK_SUCCESS;
}

bool VulkanEngine::createTextureSampler() {
    VkSamplerCreateInfo samplerInfo{};
    samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter = VK_FILTER_LINEAR;
    samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerInfo.anisotropyEnable = anisotropySupported_ ? VK_TRUE : VK_FALSE;
    samplerInfo.maxAnisotropy = anisotropySupported_ ? std::min(16.0f, deviceProps_.limits.maxSamplerAnisotropy) : 1.0f;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    samplerInfo.minLod = 0.0f;
    samplerInfo.maxLod = VK_LOD_CLAMP_NONE;
    return vkCreateSampler(device_, &samplerInfo, nullptr, &textureSampler_) == VK_SUCCESS;
}

VkShaderModule VulkanEngine::createShaderModule(const uint32_t* code, size_t sizeBytes) {
    VkShaderModuleCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    createInfo.codeSize = sizeBytes;
    createInfo.pCode = code;
    VkShaderModule m = VK_NULL_HANDLE;
    if (vkCreateShaderModule(device_, &createInfo, nullptr, &m) != VK_SUCCESS) return VK_NULL_HANDLE;
    return m;
}

bool VulkanEngine::createPipelines() {
    VkPushConstantRange pushRange{};
    pushRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pushRange.offset = 0;
    pushRange.size = sizeof(PushConstantData);

    VkDescriptorSetLayout layouts[3] = {frameSetLayout_, materialSetLayout_, skinSetLayout_};
    VkPipelineLayoutCreateInfo pli{};
    pli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pli.setLayoutCount = 3;
    pli.pSetLayouts = layouts;
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges = &pushRange;
    if (vkCreatePipelineLayout(device_, &pli, nullptr, &pipelineLayout_) != VK_SUCCESS) return false;

    for (int key = 0; key < 8; ++key) {
        pipelines_[key] = createPipeline(key & 1, key & 2, key & 4);
        if (pipelines_[key] == VK_NULL_HANDLE) return false;
    }
    for (int key = 0; key < 4; ++key) {
        shadowPipelines_[key] = createShadowPipeline(key & 1, key & 2);
        if (shadowPipelines_[key] == VK_NULL_HANDLE) return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Ombres
// ---------------------------------------------------------------------------
bool VulkanEngine::createShadowResources() {
    shadowSize_ = std::max<uint32_t>(512, config_.shadowMapSize);
    // D16 est garanti par la norme Vulkan comme attachement de profondeur ET image echantillonnable
    shadowFormat_ = VK_FORMAT_D16_UNORM;
    VkFormatProperties fp;
    vkGetPhysicalDeviceFormatProperties(physicalDevice_, shadowFormat_, &fp);
    bool linearCompare = (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) != 0;

    VkImageCreateInfo ii{};
    ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.extent = {shadowSize_, shadowSize_, 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.format = shadowFormat_;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    ii.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    if (vkCreateImage(device_, &ii, nullptr, &shadowImage_) != VK_SUCCESS) return false;
    VkMemoryRequirements mr;
    vkGetImageMemoryRequirements(device_, shadowImage_, &mr);
    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = mr.size;
    ai.memoryTypeIndex = findMemoryType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (ai.memoryTypeIndex == UINT32_MAX) {
        vkDestroyImage(device_, shadowImage_, nullptr);
        shadowImage_ = VK_NULL_HANDLE;
        return false;
    }
    if (vkAllocateMemory(device_, &ai, nullptr, &shadowMemory_) != VK_SUCCESS) {
        vkDestroyImage(device_, shadowImage_, nullptr);
        shadowImage_ = VK_NULL_HANDLE;
        return false;
    }
    if (vkBindImageMemory(device_, shadowImage_, shadowMemory_, 0) != VK_SUCCESS) {
        vkFreeMemory(device_, shadowMemory_, nullptr);
        shadowMemory_ = VK_NULL_HANDLE;
        vkDestroyImage(device_, shadowImage_, nullptr);
        shadowImage_ = VK_NULL_HANDLE;
        return false;
    }

    VkImageViewCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = shadowImage_;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = shadowFormat_;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    vi.subresourceRange.levelCount = 1;
    vi.subresourceRange.layerCount = 1;
    if (vkCreateImageView(device_, &vi, nullptr, &shadowView_) != VK_SUCCESS) return false;

    // Render pass profondeur seule ; l'image finit en lecture pour le shader PBR
    VkAttachmentDescription depth{};
    depth.format = shadowFormat_;
    depth.samples = VK_SAMPLE_COUNT_1_BIT;
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    depth.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    depth.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    depth.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    VkAttachmentReference depthRef{0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.pDepthStencilAttachment = &depthRef;
    VkSubpassDependency deps[2]{};
    deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    deps[0].dstSubpass = 0;
    deps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[0].dstStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    deps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    deps[0].dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    deps[1].srcSubpass = 0;
    deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    deps[1].srcStageMask = VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[1].srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    VkRenderPassCreateInfo rp{};
    rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rp.attachmentCount = 1;
    rp.pAttachments = &depth;
    rp.subpassCount = 1;
    rp.pSubpasses = &sub;
    rp.dependencyCount = 2;
    rp.pDependencies = deps;
    if (vkCreateRenderPass(device_, &rp, nullptr, &shadowRenderPass_) != VK_SUCCESS) return false;

    VkFramebufferCreateInfo fb{};
    fb.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fb.renderPass = shadowRenderPass_;
    fb.attachmentCount = 1;
    fb.pAttachments = &shadowView_;
    fb.width = shadowSize_;
    fb.height = shadowSize_;
    fb.layers = 1;
    if (vkCreateFramebuffer(device_, &fb, nullptr, &shadowFramebuffer_) != VK_SUCCESS) return false;

    // Echantillonneur a comparaison (sampler2DShadow), bord blanc = hors zone eclairee
    VkSamplerCreateInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    si.magFilter = linearCompare ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    si.minFilter = si.magFilter;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    si.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    si.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    si.compareEnable = VK_TRUE;
    si.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    si.maxLod = 0.0f;
    return vkCreateSampler(device_, &si, nullptr, &shadowSampler_) == VK_SUCCESS;
}

VkPipeline VulkanEngine::createShadowPipeline(bool skinned, bool alphaTest) {
    VkShaderModule vert = skinned ? createShaderModule(kShadowSkinnedVertSpv, sizeof(kShadowSkinnedVertSpv))
                                  : createShaderModule(kShadowVertSpv, sizeof(kShadowVertSpv));
    VkShaderModule frag = alphaTest ? createShaderModule(kShadowFragSpv, sizeof(kShadowFragSpv)) : VK_NULL_HANDLE;
    if (!vert || (alphaTest && !frag)) return VK_NULL_HANDLE;

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vert;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = frag;
    stages[1].pName = "main";

    VkVertexInputBindingDescription bindingDesc{};
    std::vector<VkVertexInputAttributeDescription> attrs;
    if (skinned) {
        bindingDesc = {0, sizeof(SkinnedVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        attrs = {
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, static_cast<uint32_t>(offsetof(SkinnedVertex, pos))},
            {2, 0, VK_FORMAT_R32G32_SFLOAT, static_cast<uint32_t>(offsetof(SkinnedVertex, uv0))},
            {3, 0, VK_FORMAT_R16G16B16A16_UINT, static_cast<uint32_t>(offsetof(SkinnedVertex, joints))},
            {4, 0, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<uint32_t>(offsetof(SkinnedVertex, weights))},
        };
    } else {
        bindingDesc = {0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
        attrs = {
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, static_cast<uint32_t>(offsetof(Vertex, pos))},
            {2, 0, VK_FORMAT_R32G32_SFLOAT, static_cast<uint32_t>(offsetof(Vertex, uv0))},
        };
    }
    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInput.vertexBindingDescriptionCount = 1;
    vertexInput.pVertexBindingDescriptions = &bindingDesc;
    vertexInput.vertexAttributeDescriptionCount = static_cast<uint32_t>(attrs.size());
    vertexInput.pVertexAttributeDescriptions = attrs.data();

    VkPipelineInputAssemblyStateCreateInfo ia{};
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vs{};
    vs.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vs.viewportCount = 1;
    vs.scissorCount = 1;
    VkDynamicState dynStates[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dyn{};
    dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dyn.dynamicStateCount = 2;
    dyn.pDynamicStates = dynStates;
    VkPipelineRasterizationStateCreateInfo rs{};
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.lineWidth = 1.0f;
    rs.cullMode = VK_CULL_MODE_NONE;  // geometries fines (panneaux, feuillages) : les deux faces projettent une ombre
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.depthBiasEnable = VK_TRUE;
    rs.depthBiasConstantFactor = 1.25f;
    rs.depthBiasSlopeFactor = 1.75f;
    VkPipelineMultisampleStateCreateInfo ms{};
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{};
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    ds.depthTestEnable = VK_TRUE;
    ds.depthWriteEnable = VK_TRUE;
    ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    VkPipelineColorBlendStateCreateInfo cb{};
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 0;

    VkGraphicsPipelineCreateInfo pi{};
    pi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pi.stageCount = alphaTest ? 2 : 1;
    pi.pStages = stages;
    pi.pVertexInputState = &vertexInput;
    pi.pInputAssemblyState = &ia;
    pi.pViewportState = &vs;
    pi.pRasterizationState = &rs;
    pi.pMultisampleState = &ms;
    pi.pDepthStencilState = &ds;
    pi.pColorBlendState = &cb;
    pi.pDynamicState = &dyn;
    pi.layout = pipelineLayout_;
    pi.renderPass = shadowRenderPass_;
    pi.subpass = 0;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkResult res = vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pi, nullptr, &pipeline);
    vkDestroyShaderModule(device_, vert, nullptr);
    if (frag) vkDestroyShaderModule(device_, frag, nullptr);
    return res == VK_SUCCESS ? pipeline : VK_NULL_HANDLE;
}

// Matrice de la shadow map : projection orthographique alignee sur la lumiere, centree devant la camera,
// avec un centre arrondi au texel pour eviter le scintillement des bords d'ombre quand on bouge.
Mat4 VulkanEngine::computeShadowMatrix(Vec3& center) const {
    Vec3 fwd = cameraTarget_ - cameraPos_;
    fwd.y = 0.0f;
    float R = config_.shadowDistance;
    center = cameraTarget_ + normalize(fwd) * (R * 0.4f);
    Vec3 L = normalize(config_.sunDirection);
    Vec3 up = std::fabs(L.y) > 0.99f ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{0.0f, 1.0f, 0.0f};
    Mat4 lightRot = Mat4::lookAt({0.0f, 0.0f, 0.0f}, L, up);
    Vec3 c = lightRot.transformPoint(center);
    float texel = (2.0f * R) / static_cast<float>(shadowSize_);
    c.x = std::floor(c.x / texel) * texel;
    c.y = std::floor(c.y / texel) * texel;
    float d = -c.z;  // distance le long de la direction de la lumiere
    Mat4 proj = Mat4::orthoVulkan(c.x - R, c.x + R, c.y - R, c.y + R, d - 250.0f, d + 250.0f);
    return Mat4::multiply(proj, lightRot);
}

VkPipeline VulkanEngine::createPipeline(bool skinned, bool blend, bool doubleSided) {
    VkShaderModule vert = skinned ? createShaderModule(kSkinnedVertSpv, sizeof(kSkinnedVertSpv))
                                  : createShaderModule(kStaticVertSpv, sizeof(kStaticVertSpv));
    VkShaderModule frag = createShaderModule(kPbrFragSpv, sizeof(kPbrFragSpv));
    if (!vert || !frag) return VK_NULL_HANDLE;

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vert;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = frag;
    stages[1].pName = "main";

    VkVertexInputBindingDescription bindingDesc{};
    std::vector<VkVertexInputAttributeDescription> attrs;
    if (skinned) {
        bindingDesc = {0, sizeof(SkinnedVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        attrs = {
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, static_cast<uint32_t>(offsetof(SkinnedVertex, pos))},
            {1, 0, VK_FORMAT_R32G32B32_SFLOAT, static_cast<uint32_t>(offsetof(SkinnedVertex, normal))},
            {2, 0, VK_FORMAT_R32G32_SFLOAT, static_cast<uint32_t>(offsetof(SkinnedVertex, uv0))},
            {3, 0, VK_FORMAT_R16G16B16A16_UINT, static_cast<uint32_t>(offsetof(SkinnedVertex, joints))},
            {4, 0, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<uint32_t>(offsetof(SkinnedVertex, weights))},
        };
    } else {
        bindingDesc = {0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
        attrs = {
            {0, 0, VK_FORMAT_R32G32B32_SFLOAT, static_cast<uint32_t>(offsetof(Vertex, pos))},
            {1, 0, VK_FORMAT_R32G32B32_SFLOAT, static_cast<uint32_t>(offsetof(Vertex, normal))},
            {2, 0, VK_FORMAT_R32G32_SFLOAT, static_cast<uint32_t>(offsetof(Vertex, uv0))},
            {3, 0, VK_FORMAT_R32G32_SFLOAT, static_cast<uint32_t>(offsetof(Vertex, uv1))},
        };
    }

    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInput.vertexBindingDescriptionCount = 1;
    vertexInput.pVertexBindingDescriptions = &bindingDesc;
    vertexInput.vertexAttributeDescriptionCount = static_cast<uint32_t>(attrs.size());
    vertexInput.pVertexAttributeDescriptions = attrs.data();

    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo viewportState{};
    viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.scissorCount = 1;

    VkDynamicState dynStates[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynStates;

    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.lineWidth = 1.0f;
    rasterizer.cullMode = doubleSided ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT;
    // La projection inverse Y (m[5] = -f) : les faces CCW du glTF apparaissent CW a l'ecran
    rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;

    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.rasterizationSamples = msaaSamples_;
    // Alpha-to-coverage sur les opaques : bords doux pour les cheveux, grillages et feuillages en alpha test
    multisampling.alphaToCoverageEnable = (!blend && msaaSamples_ != VK_SAMPLE_COUNT_1_BIT) ? VK_TRUE : VK_FALSE;

    VkPipelineDepthStencilStateCreateInfo depthStencil{};
    depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencil.depthTestEnable = VK_TRUE;
    depthStencil.depthWriteEnable = blend ? VK_FALSE : VK_TRUE;
    depthStencil.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;

    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    cba.blendEnable = blend ? VK_TRUE : VK_FALSE;
    cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.colorBlendOp = VK_BLEND_OP_ADD;
    cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.alphaBlendOp = VK_BLEND_OP_ADD;

    VkPipelineColorBlendStateCreateInfo colorBlending{};
    colorBlending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlending.attachmentCount = 1;
    colorBlending.pAttachments = &cba;

    VkGraphicsPipelineCreateInfo pipelineInfo{};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipelineInfo.stageCount = 2;
    pipelineInfo.pStages = stages;
    pipelineInfo.pVertexInputState = &vertexInput;
    pipelineInfo.pInputAssemblyState = &inputAssembly;
    pipelineInfo.pViewportState = &viewportState;
    pipelineInfo.pRasterizationState = &rasterizer;
    pipelineInfo.pMultisampleState = &multisampling;
    pipelineInfo.pDepthStencilState = &depthStencil;
    pipelineInfo.pColorBlendState = &colorBlending;
    pipelineInfo.pDynamicState = &dynamic;
    pipelineInfo.layout = pipelineLayout_;
    pipelineInfo.renderPass = renderPass_;
    pipelineInfo.subpass = 0;

    VkPipeline pipeline = VK_NULL_HANDLE;
    VkResult res = vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &pipeline);
    vkDestroyShaderModule(device_, vert, nullptr);
    vkDestroyShaderModule(device_, frag, nullptr);
    return res == VK_SUCCESS ? pipeline : VK_NULL_HANDLE;
}

bool VulkanEngine::createUIPipeline() {
    VkPipelineLayoutCreateInfo pli{};
    pli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    if (vkCreatePipelineLayout(device_, &pli, nullptr, &uiPipelineLayout_) != VK_SUCCESS) return false;

    VkShaderModule vert = createShaderModule(kUiVertSpv, sizeof(kUiVertSpv));
    VkShaderModule frag = createShaderModule(kUiFragSpv, sizeof(kUiFragSpv));
    if (!vert || !frag) return false;

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vert;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = frag;
    stages[1].pName = "main";

    VkVertexInputBindingDescription binding{0, sizeof(UIVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attrs[3] = {
        {0, 0, VK_FORMAT_R32G32_SFLOAT, static_cast<uint32_t>(offsetof(UIVertex, x))},
        {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<uint32_t>(offsetof(UIVertex, sx))},
        {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<uint32_t>(offsetof(UIVertex, r))},
    };
    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInput.vertexBindingDescriptionCount = 1;
    vertexInput.pVertexBindingDescriptions = &binding;
    vertexInput.vertexAttributeDescriptionCount = 3;
    vertexInput.pVertexAttributeDescriptions = attrs;

    VkPipelineInputAssemblyStateCreateInfo ia{};
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vs{};
    vs.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vs.viewportCount = 1;
    vs.scissorCount = 1;
    VkDynamicState dynStates[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dyn{};
    dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dyn.dynamicStateCount = 2;
    dyn.pDynamicStates = dynStates;
    VkPipelineRasterizationStateCreateInfo rs{};
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.lineWidth = 1.0f;
    rs.cullMode = VK_CULL_MODE_NONE;
    VkPipelineMultisampleStateCreateInfo ms{};
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = msaaSamples_;
    VkPipelineDepthStencilStateCreateInfo ds{};
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = 0xF;
    cba.blendEnable = VK_TRUE;
    cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.colorBlendOp = VK_BLEND_OP_ADD;
    cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.alphaBlendOp = VK_BLEND_OP_ADD;
    VkPipelineColorBlendStateCreateInfo cb{};
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;

    VkGraphicsPipelineCreateInfo pi{};
    pi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pi.stageCount = 2;
    pi.pStages = stages;
    pi.pVertexInputState = &vertexInput;
    pi.pInputAssemblyState = &ia;
    pi.pViewportState = &vs;
    pi.pRasterizationState = &rs;
    pi.pMultisampleState = &ms;
    pi.pDepthStencilState = &ds;
    pi.pColorBlendState = &cb;
    pi.pDynamicState = &dyn;
    pi.layout = uiPipelineLayout_;
    pi.renderPass = renderPass_;
    VkResult res = vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pi, nullptr, &uiPipeline_);
    vkDestroyShaderModule(device_, vert, nullptr);
    vkDestroyShaderModule(device_, frag, nullptr);
    return res == VK_SUCCESS;
}

bool VulkanEngine::createCommandPoolAndBuffers() {
    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.queueFamilyIndex = graphicsQueueFamily_;
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    if (vkCreateCommandPool(device_, &poolInfo, nullptr, &commandPool_) != VK_SUCCESS) return false;

    commandBuffers_.resize(config_.maxFramesInFlight);
    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.commandPool = commandPool_;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = static_cast<uint32_t>(commandBuffers_.size());
    return vkAllocateCommandBuffers(device_, &allocInfo, commandBuffers_.data()) == VK_SUCCESS;
}

bool VulkanEngine::createSyncObjects() {
    imageAvailableSemaphores_.resize(config_.maxFramesInFlight);
    renderFinishedSemaphores_.resize(config_.maxFramesInFlight);
    inFlightFences_.resize(config_.maxFramesInFlight);
    VkSemaphoreCreateInfo semInfo{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};
    for (uint32_t i = 0; i < config_.maxFramesInFlight; ++i) {
        if (vkCreateSemaphore(device_, &semInfo, nullptr, &imageAvailableSemaphores_[i]) != VK_SUCCESS ||
            vkCreateSemaphore(device_, &semInfo, nullptr, &renderFinishedSemaphores_[i]) != VK_SUCCESS ||
            vkCreateFence(device_, &fenceInfo, nullptr, &inFlightFences_[i]) != VK_SUCCESS) {
            return false;
        }
    }
    return true;
}

bool VulkanEngine::createFrameResources() {
    VkDeviceSize align = std::max<VkDeviceSize>(deviceProps_.limits.minUniformBufferOffsetAlignment, 16);
    skinStride_ = (sizeof(float) * 16 * kMaxJoints + align - 1) / align * align;
    const VkMemoryPropertyFlags hostFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

    frames_.resize(config_.maxFramesInFlight);
    for (auto& f : frames_) {
        if (!createBuffer(sizeof(FrameUniforms), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, hostFlags, f.uniformBuffer, f.uniformMemory)) return false;
        vkMapMemory(device_, f.uniformMemory, 0, sizeof(FrameUniforms), 0, &f.uniformMapped);

        VkDeviceSize skinSize = skinStride_ * kMaxSkinnedDrawsPerFrame;
        if (!createBuffer(skinSize, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, hostFlags, f.skinBuffer, f.skinMemory)) return false;
        vkMapMemory(device_, f.skinMemory, 0, skinSize, 0, &f.skinMapped);

        VkDeviceSize uiSize = sizeof(UIVertex) * kMaxUIVerticesPerFrame;
        if (!createBuffer(uiSize, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, hostFlags, f.uiBuffer, f.uiMemory)) return false;
        vkMapMemory(device_, f.uiMemory, 0, uiSize, 0, &f.uiMapped);

        VkDescriptorSetLayout layouts[2] = {frameSetLayout_, skinSetLayout_};
        VkDescriptorSet sets[2];
        VkDescriptorSetAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        ai.descriptorPool = descriptorPool_;
        ai.descriptorSetCount = 2;
        ai.pSetLayouts = layouts;
        if (vkAllocateDescriptorSets(device_, &ai, sets) != VK_SUCCESS) return false;
        f.frameSet = sets[0];
        f.skinSet = sets[1];

        VkDescriptorBufferInfo frameInfo{f.uniformBuffer, 0, sizeof(FrameUniforms)};
        VkDescriptorBufferInfo skinInfo{f.skinBuffer, 0, sizeof(float) * 16 * kMaxJoints};
        VkDescriptorImageInfo shadowInfo{shadowSampler_, shadowView_, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet writes[3]{};
        writes[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[2].dstSet = f.frameSet;
        writes[2].dstBinding = 1;
        writes[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[2].descriptorCount = 1;
        writes[2].pImageInfo = &shadowInfo;
        writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[0].dstSet = f.frameSet;
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writes[0].descriptorCount = 1;
        writes[0].pBufferInfo = &frameInfo;
        writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[1].dstSet = f.skinSet;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
        writes[1].descriptorCount = 1;
        writes[1].pBufferInfo = &skinInfo;
        vkUpdateDescriptorSets(device_, 3, writes, 0, nullptr);
    }
    return true;
}

bool VulkanEngine::createDefaultTextures() {
    return createGpuTexture(tex::solid(255, 255, 255), VK_FORMAT_R8G8B8A8_UNORM, whiteTex_) &&
           createGpuTexture(tex::solid(128, 128, 255), VK_FORMAT_R8G8B8A8_UNORM, flatNormalTex_) &&
           createGpuTexture(tex::solid(128, 128, 128), VK_FORMAT_R8G8B8A8_UNORM, neutralLightmapTex_);
}

// ---------------------------------------------------------------------------
// Ressources
// ---------------------------------------------------------------------------
uint32_t VulkanEngine::findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags props) {
    VkPhysicalDeviceMemoryProperties memProps;
    vkGetPhysicalDeviceMemoryProperties(physicalDevice_, &memProps);
    for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
        if ((typeFilter & (1u << i)) && (memProps.memoryTypes[i].propertyFlags & props) == props) return i;
    }
    return UINT32_MAX;
}

bool VulkanEngine::createBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                                VkMemoryPropertyFlags props, VkBuffer& buf, VkDeviceMemory& mem) {
    VkBufferCreateInfo bufInfo{};
    bufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufInfo.size = size;
    bufInfo.usage = usage;
    bufInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(device_, &bufInfo, nullptr, &buf) != VK_SUCCESS) return false;

    VkMemoryRequirements memReq;
    vkGetBufferMemoryRequirements(device_, buf, &memReq);
    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memReq.size;
    allocInfo.memoryTypeIndex = findMemoryType(memReq.memoryTypeBits, props);
    if (allocInfo.memoryTypeIndex == UINT32_MAX) {
        vkDestroyBuffer(device_, buf, nullptr);
        buf = VK_NULL_HANDLE;
        return false;
    }
    if (vkAllocateMemory(device_, &allocInfo, nullptr, &mem) != VK_SUCCESS) {
        vkDestroyBuffer(device_, buf, nullptr);
        buf = VK_NULL_HANDLE;
        return false;
    }
    if (vkBindBufferMemory(device_, buf, mem, 0) != VK_SUCCESS) {
        vkFreeMemory(device_, mem, nullptr);
        mem = VK_NULL_HANDLE;
        vkDestroyBuffer(device_, buf, nullptr);
        buf = VK_NULL_HANDLE;
        return false;
    }
    return true;
}

// Envoie les donnees en memoire GPU locale via un buffer de transfert
bool VulkanEngine::uploadBuffer(const void* data, VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer& buf, VkDeviceMemory& mem) {
    VkBuffer staging;
    VkDeviceMemory stagingMem;
    if (!createBuffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, staging, stagingMem)) return false;
    void* mapped = nullptr;
    vkMapMemory(device_, stagingMem, 0, size, 0, &mapped);
    std::memcpy(mapped, data, size);
    vkUnmapMemory(device_, stagingMem);

    if (!createBuffer(size, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, buf, mem)) {
        vkDestroyBuffer(device_, staging, nullptr);
        vkFreeMemory(device_, stagingMem, nullptr);
        return false;
    }
    VkCommandBuffer cmd = beginSingleTimeCommands();
    VkBufferCopy region{0, 0, size};
    vkCmdCopyBuffer(cmd, staging, buf, 1, &region);
    endSingleTimeCommands(cmd);
    vkDestroyBuffer(device_, staging, nullptr);
    vkFreeMemory(device_, stagingMem, nullptr);
    return true;
}

VkCommandBuffer VulkanEngine::beginSingleTimeCommands() {
    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandPool = commandPool_;
    allocInfo.commandBufferCount = 1;
    VkCommandBuffer cmd;
    vkAllocateCommandBuffers(device_, &allocInfo, &cmd);
    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &beginInfo);
    return cmd;
}

void VulkanEngine::endSingleTimeCommands(VkCommandBuffer cmd) {
    vkEndCommandBuffer(cmd);
    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &cmd;
    vkQueueSubmit(graphicsQueue_, 1, &submitInfo, VK_NULL_HANDLE);
    vkQueueWaitIdle(graphicsQueue_);
    vkFreeCommandBuffers(device_, commandPool_, 1, &cmd);
}

bool VulkanEngine::createGpuTexture(const TextureData& texData, VkFormat format, GpuTexture& outTex) {
    if (texData.width == 0 || texData.height == 0 || texData.rgbaPixels.empty()) return false;
    uint32_t mips = std::max(1u, texData.mipCount);
    VkDeviceSize totalSize = tex::mipOffset(texData, mips);
    if (totalSize > texData.rgbaPixels.size()) return false;

    VkBuffer stagingBuf;
    VkDeviceMemory stagingMem;
    if (!createBuffer(totalSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                      stagingBuf, stagingMem)) return false;
    void* data = nullptr;
    vkMapMemory(device_, stagingMem, 0, totalSize, 0, &data);
    std::memcpy(data, texData.rgbaPixels.data(), totalSize);
    vkUnmapMemory(device_, stagingMem);

    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.extent = {texData.width, texData.height, 1};
    imageInfo.mipLevels = mips;
    imageInfo.arrayLayers = 1;
    imageInfo.format = format;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imageInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    if (vkCreateImage(device_, &imageInfo, nullptr, &outTex.image) != VK_SUCCESS) return false;

    VkMemoryRequirements memReq;
    vkGetImageMemoryRequirements(device_, outTex.image, &memReq);
    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memReq.size;
    allocInfo.memoryTypeIndex = findMemoryType(memReq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (allocInfo.memoryTypeIndex == UINT32_MAX) {
        destroyTexture(device_, outTex);
        return false;
    }
    if (vkAllocateMemory(device_, &allocInfo, nullptr, &outTex.memory) != VK_SUCCESS) {
        destroyTexture(device_, outTex);
        return false;
    }
    if (vkBindImageMemory(device_, outTex.image, outTex.memory, 0) != VK_SUCCESS) {
        destroyTexture(device_, outTex);
        return false;
    }

    VkCommandBuffer cmd = beginSingleTimeCommands();
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = outTex.image;
    barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    barrier.subresourceRange.levelCount = mips;
    barrier.subresourceRange.layerCount = 1;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);

    std::vector<VkBufferImageCopy> regions(mips);
    for (uint32_t l = 0; l < mips; ++l) {
        VkBufferImageCopy& r = regions[l];
        r = {};
        r.bufferOffset = tex::mipOffset(texData, l);
        r.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        r.imageSubresource.mipLevel = l;
        r.imageSubresource.layerCount = 1;
        r.imageExtent = {std::max(1u, texData.width >> l), std::max(1u, texData.height >> l), 1};
    }
    vkCmdCopyBufferToImage(cmd, stagingBuf, outTex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, mips, regions.data());

    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
    endSingleTimeCommands(cmd);

    vkDestroyBuffer(device_, stagingBuf, nullptr);
    vkFreeMemory(device_, stagingMem, nullptr);

    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = outTex.image;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = format;
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.levelCount = mips;
    viewInfo.subresourceRange.layerCount = 1;
    return vkCreateImageView(device_, &viewInfo, nullptr, &outTex.view) == VK_SUCCESS;
}

bool VulkanEngine::registerMesh(const std::string& meshId, const MeshData& data) {
    if (data.vertices.empty() || data.indices.empty()) return false;
    GpuMesh m{};
    m.indexCount = static_cast<uint32_t>(data.indices.size());
    if (!uploadBuffer(data.vertices.data(), sizeof(Vertex) * data.vertices.size(), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, m.vertexBuffer, m.vertexMemory)) return false;
    if (!uploadBuffer(data.indices.data(), sizeof(uint32_t) * data.indices.size(), VK_BUFFER_USAGE_INDEX_BUFFER_BIT, m.indexBuffer, m.indexMemory)) return false;
    meshes_[meshId] = m;
    return true;
}

bool VulkanEngine::registerSkinnedMesh(const std::string& meshId, const SkinnedMeshData& data) {
    if (data.vertices.empty() || data.indices.empty()) return false;
    GpuMesh m{};
    m.skinned = true;
    m.indexCount = static_cast<uint32_t>(data.indices.size());
    if (!uploadBuffer(data.vertices.data(), sizeof(SkinnedVertex) * data.vertices.size(), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, m.vertexBuffer, m.vertexMemory)) return false;
    if (!uploadBuffer(data.indices.data(), sizeof(uint32_t) * data.indices.size(), VK_BUFFER_USAGE_INDEX_BUFFER_BIT, m.indexBuffer, m.indexMemory)) return false;
    meshes_[meshId] = m;
    return true;
}

bool VulkanEngine::registerTexture(const std::string& textureId, const TextureData& data, bool srgb) {
    if (textures_.count(textureId)) return true;
    GpuTexture t;
    if (!createGpuTexture(data, srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM, t)) return false;
    textures_[textureId] = t;
    return true;
}

const GpuTexture& VulkanEngine::textureOr(const std::string& id, const GpuTexture& fallback) const {
    if (id.empty()) return fallback;
    auto it = textures_.find(id);
    return it == textures_.end() ? fallback : it->second;
}

bool VulkanEngine::registerPbrMaterial(const std::string& materialId, const PbrMaterialDesc& desc) {
    GpuMaterial mat{};
    mat.desc = desc;
    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = descriptorPool_;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &materialSetLayout_;
    if (vkAllocateDescriptorSets(device_, &allocInfo, &mat.descriptorSet) != VK_SUCCESS) {
        LOGE("Plus de descripteurs disponibles pour %s", materialId.c_str());
        return false;
    }
    const GpuTexture* texs[4] = {
        &textureOr(desc.albedoTex, whiteTex_), &textureOr(desc.normalTex, flatNormalTex_),
        &textureOr(desc.ormTex, whiteTex_), &textureOr(desc.lightmapTex, neutralLightmapTex_)};
    if (desc.normalTex.empty() || !textures_.count(desc.normalTex)) mat.desc.normalScale = 0.0f;
    if (desc.lightmapTex.empty() || !textures_.count(desc.lightmapTex)) mat.desc.lightmapStrength = 0.0f;

    VkDescriptorImageInfo infos[4];
    VkWriteDescriptorSet writes[4]{};
    for (int i = 0; i < 4; ++i) {
        infos[i] = {textureSampler_, texs[i]->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = mat.descriptorSet;
        writes[i].dstBinding = static_cast<uint32_t>(i);
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[i].descriptorCount = 1;
        writes[i].pImageInfo = &infos[i];
    }
    vkUpdateDescriptorSets(device_, 4, writes, 0, nullptr);
    materials_[materialId] = mat;
    return true;
}

bool VulkanEngine::registerMaterial(const std::string& materialId, const TextureData& albedoAtlas, const TextureData& lightmap) {
    if (!registerTexture(materialId + "/albedo", albedoAtlas, true)) return false;
    if (!registerTexture(materialId + "/lightmap", lightmap, false)) return false;
    PbrMaterialDesc d;
    d.albedoTex = materialId + "/albedo";
    d.lightmapTex = materialId + "/lightmap";
    d.lightmapStrength = 1.0f;
    return registerPbrMaterial(materialId, d);
}

// ---------------------------------------------------------------------------
// Soumission
// ---------------------------------------------------------------------------
void VulkanEngine::drawMesh(const std::string& meshId, const std::string& materialId, const Mat4& world) {
    auto mi = meshes_.find(meshId);
    auto ma = materials_.find(materialId);
    if (mi == meshes_.end() || ma == materials_.end() || mi->second.skinned) return;
    Vec3 p = world.getTranslation() - cameraPos_;
    drawQueue_.push_back({&mi->second, &ma->second, world, -1, dot(p, p), world.getTranslation(), 1e6f});
}

void VulkanEngine::queueModel(const Model& model, const Mat4& world, const std::vector<Mat4>* nodeGlobals, int skinBase) {
    std::vector<Mat4> bind;
    if (!nodeGlobals) { model.computeBindGlobals(bind); nodeGlobals = &bind; }
    for (size_t n = 0; n < model.nodes.size(); ++n) {
        const NodeDesc& node = model.nodes[n];
        if (node.mesh < 0) continue;
        for (const PrimitiveDesc& prim : model.meshes[node.mesh]) {
            auto mi = meshes_.find(prim.meshId);
            auto ma = materials_.find(prim.materialId);
            if (mi == meshes_.end() || ma == materials_.end()) continue;
            int skin = -1;
            Mat4 m;
            if (prim.skinned) {
                if (skinBase < 0 || node.skin < 0) continue;
                skin = skinBase + node.skin;
                m = world;  // la palette contient deja les transformations des os (espace modele)
            } else {
                m = world * (*nodeGlobals)[n];
            }
            Vec3 wc = m.transformPoint((prim.boundsMin + prim.boundsMax) * 0.5f);
            Vec3 c = wc - cameraPos_;
            float sx = length(Vec3{m.m[0], m.m[1], m.m[2]}), sy = length(Vec3{m.m[4], m.m[5], m.m[6]}), sz = length(Vec3{m.m[8], m.m[9], m.m[10]});
            float radius = length(prim.boundsMax - prim.boundsMin) * 0.5f * std::max(sx, std::max(sy, sz));
            if (prim.skinned) radius = std::max(radius, 2.5f);  // la pose animee peut sortir des bornes de repos
            drawQueue_.push_back({&mi->second, &ma->second, m, skin, dot(c, c), wc, radius});
        }
    }
}

void VulkanEngine::drawModel(const Model& model, const Mat4& world, const std::vector<Mat4>* nodeGlobals,
                             const std::vector<std::vector<Mat4>>* skinPalettes) {
    int skinBase = -1;
    if (skinPalettes && !skinPalettes->empty()) {
        skinBase = static_cast<int>(skinPalettes_.size());
        for (const auto& p : *skinPalettes) skinPalettes_.push_back(p);
    }
    queueModel(model, world, nodeGlobals, skinBase);
}

void VulkanEngine::drawUI(const UIShape& shape) { uiQueue_.push_back(shape); }

// ---------------------------------------------------------------------------
// Rendu
// ---------------------------------------------------------------------------
bool VulkanEngine::recreateSwapchain() {
    vkDeviceWaitIdle(device_);
    cleanupSwapchain();
    int32_t w = window_ ? ANativeWindow_getWidth(window_) : 0;
    int32_t h = window_ ? ANativeWindow_getHeight(window_) : 0;
    if (!createSwapchain(static_cast<uint32_t>(std::max(w, 1)), static_cast<uint32_t>(std::max(h, 1)))) return false;
    if (!createDepthResources()) return false;
    if (!createFramebuffers()) return false;
    setCamera(cameraPos_, cameraTarget_, fovDegrees_);
    return true;
}

void VulkanEngine::renderFrame(double /*deltaTime*/) {
    if (!initialized_) return;

    // Entites statiques des chunks visibles
    auto activeChunks = culler_.getActiveChunks(cameraPos_.x, cameraPos_.z);
    for (const ChunkDef* ch : activeChunks) {
        float minX = ch->cx * config_.chunkSize, minZ = ch->cz * config_.chunkSize;
        float maxX = (ch->cx + 1) * config_.chunkSize, maxZ = (ch->cz + 1) * config_.chunkSize;
        if (!culler_.isBoxVisible(minX, ch->minY, minZ, maxX, ch->maxY, maxZ)) continue;
        for (const EntitySpawn& ent : ch->entities) {
            Mat4 world = Mat4::fromTRS(ent.position, ent.rotationEuler, ent.scale);
            if (!ent.modelId.empty()) {
                auto it = models_.find(ent.modelId);
                if (it != models_.end()) queueModel(*it->second, world, nullptr, -1);
            } else {
                drawMesh(ent.meshId, ent.materialId, world);
            }
        }
    }

    uint32_t frameIdx = static_cast<uint32_t>(currentFrame_ % config_.maxFramesInFlight);
    vkWaitForFences(device_, 1, &inFlightFences_[frameIdx], VK_TRUE, UINT64_MAX);
    flushPendingDeletes(false);

    uint32_t imageIndex = 0;
    VkResult acq = vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX, imageAvailableSemaphores_[frameIdx], VK_NULL_HANDLE, &imageIndex);
    if (acq == VK_ERROR_OUT_OF_DATE_KHR) {
        recreateSwapchain();
        drawQueue_.clear(); skinPalettes_.clear(); uiQueue_.clear(); lightQueue_.clear();
        return;
    }
    if (acq != VK_SUCCESS && acq != VK_SUBOPTIMAL_KHR) {
        drawQueue_.clear(); skinPalettes_.clear(); uiQueue_.clear(); lightQueue_.clear();
        return;
    }
    vkResetFences(device_, 1, &inFlightFences_[frameIdx]);

    FrameResources& fr = frames_[frameIdx];

    // Uniforms de frame
    FrameUniforms fu{};
    std::memcpy(fu.viewProj, viewProj_.m, sizeof(fu.viewProj));
    fu.camPos[0] = cameraPos_.x; fu.camPos[1] = cameraPos_.y; fu.camPos[2] = cameraPos_.z;
    fu.camPos[3] = swapchainIsSrgb_ ? 0.0f : 1.0f;
    Vec3 sd = normalize(config_.sunDirection);
    fu.sunDir[0] = sd.x; fu.sunDir[1] = sd.y; fu.sunDir[2] = sd.z;
    fu.sunColor[0] = config_.sunColor.x; fu.sunColor[1] = config_.sunColor.y; fu.sunColor[2] = config_.sunColor.z;
    fu.skyAmbient[0] = config_.skyAmbient.x; fu.skyAmbient[1] = config_.skyAmbient.y; fu.skyAmbient[2] = config_.skyAmbient.z;
    fu.groundAmbient[0] = config_.groundAmbient.x; fu.groundAmbient[1] = config_.groundAmbient.y; fu.groundAmbient[2] = config_.groundAmbient.z;
    fu.fog[0] = config_.skyFogColor.x; fu.fog[1] = config_.skyFogColor.y; fu.fog[2] = config_.skyFogColor.z; fu.fog[3] = config_.skyFogColor.w;

    // Ombres
    Vec3 shadowCenter;
    Mat4 lightViewProj = computeShadowMatrix(shadowCenter);
    std::memcpy(fu.lightViewProj, lightViewProj.m, sizeof(fu.lightViewProj));
    const bool shadowsOn = config_.shadowStrength > 0.01f;
    fu.shadowParams[0] = shadowsOn ? clampf(config_.shadowStrength, 0.0f, 1.0f) : 0.0f;
    fu.shadowParams[1] = 1.0f / static_cast<float>(shadowSize_);
    fu.shadowParams[2] = 0.0015f;

    // Lumieres dynamiques : on garde les plus proches de la camera (portee comprise)
    std::sort(lightQueue_.begin(), lightQueue_.end(), [&](const PointLight& a, const PointLight& b) {
        return length(a.position - cameraPos_) - a.radius < length(b.position - cameraPos_) - b.radius;
    });
    uint32_t lightCount = 0;
    for (const PointLight& l : lightQueue_) {
        if (lightCount >= kMaxLights) break;
        if (l.intensity <= 0.0f || length(l.position - cameraPos_) - l.radius > 150.0f) continue;
        GpuLight& g = fu.lights[lightCount++];
        g.posRadius[0] = l.position.x; g.posRadius[1] = l.position.y; g.posRadius[2] = l.position.z; g.posRadius[3] = l.radius;
        g.colorIntensity[0] = l.color.x * l.intensity; g.colorIntensity[1] = l.color.y * l.intensity; g.colorIntensity[2] = l.color.z * l.intensity;
        Vec3 dir = normalize(l.direction);
        g.dirCos[0] = dir.x; g.dirCos[1] = dir.y; g.dirCos[2] = dir.z; g.dirCos[3] = l.cosOuter;
        g.params[0] = std::max(l.cosInner, l.cosOuter + 1e-3f);
    }
    fu.shadowParams[3] = static_cast<float>(lightCount);
    std::memcpy(fr.uniformMapped, &fu, sizeof(fu));

    // Palettes d'os
    uint32_t skinCount = std::min<uint32_t>(static_cast<uint32_t>(skinPalettes_.size()), kMaxSkinnedDrawsPerFrame);
    for (uint32_t i = 0; i < skinCount; ++i) {
        uint8_t* dst = static_cast<uint8_t*>(fr.skinMapped) + skinStride_ * i;
        size_t count = std::min<size_t>(skinPalettes_[i].size(), kMaxJoints);
        std::memcpy(dst, skinPalettes_[i].data(), count * sizeof(Mat4));
    }

    // Tri : opaques par pipeline/materiau, transparents de l'arriere vers l'avant
    auto pipelineKey = [](const DrawItem& d) {
        return (d.mesh->skinned ? 1 : 0) | (d.material->desc.alphaBlend ? 2 : 0) | (d.material->desc.doubleSided ? 4 : 0);
    };
    std::sort(drawQueue_.begin(), drawQueue_.end(), [&](const DrawItem& a, const DrawItem& b) {
        bool ba = a.material->desc.alphaBlend, bb = b.material->desc.alphaBlend;
        if (ba != bb) return !ba;
        if (ba) return a.sortKey > b.sortKey;
        int ka = pipelineKey(a), kb = pipelineKey(b);
        if (ka != kb) return ka < kb;
        if (a.material != b.material) return a.material < b.material;
        return a.sortKey < b.sortKey;
    });

    VkCommandBuffer cmd = commandBuffers_[frameIdx];
    vkResetCommandBuffer(cmd, 0);
    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    vkBeginCommandBuffer(cmd, &beginInfo);

    // Passe d'ombre (avant la passe principale) : profondeur vue depuis le soleil/lune
    {
        VkClearValue shadowClear{};
        shadowClear.depthStencil = {1.0f, 0};
        VkRenderPassBeginInfo sb{};
        sb.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        sb.renderPass = shadowRenderPass_;
        sb.framebuffer = shadowFramebuffer_;
        sb.renderArea = {{0, 0}, {shadowSize_, shadowSize_}};
        sb.clearValueCount = 1;
        sb.pClearValues = &shadowClear;
        vkCmdBeginRenderPass(cmd, &sb, VK_SUBPASS_CONTENTS_INLINE);
        if (shadowsOn) {
            VkViewport sv{0.0f, 0.0f, static_cast<float>(shadowSize_), static_cast<float>(shadowSize_), 0.0f, 1.0f};
            VkRect2D ss{{0, 0}, {shadowSize_, shadowSize_}};
            vkCmdSetViewport(cmd, 0, 1, &sv);
            vkCmdSetScissor(cmd, 0, 1, &ss);
            const float reach = config_.shadowDistance * 1.5f;
            int boundKey = -1;
            const GpuMaterial* boundMat = nullptr;
            const GpuMesh* boundM = nullptr;
            for (const DrawItem& d : drawQueue_) {
                if (d.material->desc.alphaBlend) continue;  // le verre et les transparents ne projettent pas d'ombre
                if (d.skinIndex >= static_cast<int>(skinCount)) continue;
                if (length(d.boundCenter - shadowCenter) > reach + d.boundRadius) continue;
                const bool alphaTest = d.material->desc.alphaCutoff > 0.0f;
                int key = (d.mesh->skinned ? 1 : 0) | (alphaTest ? 2 : 0);
                if (key != boundKey) {
                    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadowPipelines_[key]);
                    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &fr.frameSet, 0, nullptr);
                    boundKey = key;
                    boundMat = nullptr;
                }
                if (alphaTest && d.material != boundMat) {
                    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 1, 1, &d.material->descriptorSet, 0, nullptr);
                    boundMat = d.material;
                }
                if (d.skinIndex >= 0) {
                    uint32_t offset = static_cast<uint32_t>(skinStride_ * d.skinIndex);
                    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 2, 1, &fr.skinSet, 1, &offset);
                }
                const PbrMaterialDesc& md = d.material->desc;
                PushConstantData pc{};
                std::memcpy(pc.model, d.world.m, sizeof(pc.model));
                pc.baseColor[0] = md.baseColor.x; pc.baseColor[1] = md.baseColor.y; pc.baseColor[2] = md.baseColor.z; pc.baseColor[3] = md.baseColor.w;
                pc.emissive[3] = md.alphaCutoff;
                vkCmdPushConstants(cmd, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
                if (d.mesh != boundM) {
                    VkDeviceSize offset = 0;
                    vkCmdBindVertexBuffers(cmd, 0, 1, &d.mesh->vertexBuffer, &offset);
                    vkCmdBindIndexBuffer(cmd, d.mesh->indexBuffer, 0, VK_INDEX_TYPE_UINT32);
                    boundM = d.mesh;
                }
                vkCmdDrawIndexed(cmd, d.mesh->indexCount, 1, 0, 0, 0);
            }
        }
        vkCmdEndRenderPass(cmd);
    }

    VkClearValue clearValues[2]{};
    clearValues[0].color = {{config_.skyFogColor.x, config_.skyFogColor.y, config_.skyFogColor.z, 1.0f}};
    clearValues[1].depthStencil = {1.0f, 0};
    VkRenderPassBeginInfo rpBegin{};
    rpBegin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpBegin.renderPass = renderPass_;
    rpBegin.framebuffer = framebuffers_[imageIndex];
    rpBegin.renderArea = {{0, 0}, swapchainExtent_};
    rpBegin.clearValueCount = 2;
    rpBegin.pClearValues = clearValues;
    vkCmdBeginRenderPass(cmd, &rpBegin, VK_SUBPASS_CONTENTS_INLINE);

    VkViewport viewport{0.0f, 0.0f, static_cast<float>(swapchainExtent_.width), static_cast<float>(swapchainExtent_.height), 0.0f, 1.0f};
    VkRect2D scissor{{0, 0}, swapchainExtent_};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);

    int boundPipeline = -1;
    const GpuMaterial* boundMaterial = nullptr;
    const GpuMesh* boundMesh = nullptr;
    for (const DrawItem& d : drawQueue_) {
        if (d.skinIndex >= static_cast<int>(skinCount)) continue;
        int key = pipelineKey(d);
        if (key != boundPipeline) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_[key]);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &fr.frameSet, 0, nullptr);
            boundPipeline = key;
            boundMaterial = nullptr;
        }
        if (d.material != boundMaterial) {
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 1, 1, &d.material->descriptorSet, 0, nullptr);
            boundMaterial = d.material;
        }
        if (d.skinIndex >= 0) {
            uint32_t offset = static_cast<uint32_t>(skinStride_ * d.skinIndex);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 2, 1, &fr.skinSet, 1, &offset);
        }

        const PbrMaterialDesc& md = d.material->desc;
        PushConstantData pc{};
        std::memcpy(pc.model, d.world.m, sizeof(pc.model));
        pc.baseColor[0] = md.baseColor.x; pc.baseColor[1] = md.baseColor.y; pc.baseColor[2] = md.baseColor.z; pc.baseColor[3] = md.baseColor.w;
        pc.params[0] = md.ormTex.empty() ? md.metallic : md.metallic;
        pc.params[1] = md.roughness;
        pc.params[2] = md.normalScale;
        pc.params[3] = md.lightmapStrength;
        pc.emissive[0] = md.emissive.x; pc.emissive[1] = md.emissive.y; pc.emissive[2] = md.emissive.z;
        // -1 = transparent (alpha conserve pour le melange), 0 = opaque (alpha force a 1), > 0 = seuil d'alpha test
        pc.emissive[3] = md.alphaBlend ? -1.0f : md.alphaCutoff;
        vkCmdPushConstants(cmd, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);

        if (d.mesh != boundMesh) {
            VkDeviceSize offset = 0;
            vkCmdBindVertexBuffers(cmd, 0, 1, &d.mesh->vertexBuffer, &offset);
            vkCmdBindIndexBuffer(cmd, d.mesh->indexBuffer, 0, VK_INDEX_TYPE_UINT32);
            boundMesh = d.mesh;
        }
        vkCmdDrawIndexed(cmd, d.mesh->indexCount, 1, 0, 0, 0);
    }

    // Interface tactile
    if (!uiQueue_.empty()) {
        UIVertex* v = static_cast<UIVertex*>(fr.uiMapped);
        uint32_t count = 0;
        float sw = static_cast<float>(swapchainExtent_.width), sh = static_cast<float>(swapchainExtent_.height);
        for (const UIShape& s : uiQueue_) {
            if (count + 6 > kMaxUIVerticesPerFrame) break;
            float hw = s.radius, hh = s.rect ? s.ring : s.radius;
            float x0 = (s.cx - hw) / sw * 2.0f - 1.0f, x1 = (s.cx + hw) / sw * 2.0f - 1.0f;
            float y0 = (s.cy - hh) / sh * 2.0f - 1.0f, y1 = (s.cy + hh) / sh * 2.0f - 1.0f;
            float ring = s.rect ? 0.0f : s.ring, rect = s.rect ? 1.0f : 0.0f;
            UIVertex corners[4] = {
                {x0, y0, -1, -1, ring, rect, s.color.x, s.color.y, s.color.z, s.color.w},
                {x1, y0, 1, -1, ring, rect, s.color.x, s.color.y, s.color.z, s.color.w},
                {x1, y1, 1, 1, ring, rect, s.color.x, s.color.y, s.color.z, s.color.w},
                {x0, y1, -1, 1, ring, rect, s.color.x, s.color.y, s.color.z, s.color.w}};
            const int order[6] = {0, 1, 2, 0, 2, 3};
            for (int k : order) v[count++] = corners[k];
        }
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, uiPipeline_);
        VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(cmd, 0, 1, &fr.uiBuffer, &offset);
        vkCmdDraw(cmd, count, 1, 0, 0);
    }

    vkCmdEndRenderPass(cmd);
    vkEndCommandBuffer(cmd);

    VkPipelineStageFlags waitStages[] = {VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT};
    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.waitSemaphoreCount = 1;
    submitInfo.pWaitSemaphores = &imageAvailableSemaphores_[frameIdx];
    submitInfo.pWaitDstStageMask = waitStages;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &cmd;
    submitInfo.signalSemaphoreCount = 1;
    submitInfo.pSignalSemaphores = &renderFinishedSemaphores_[frameIdx];
    vkQueueSubmit(graphicsQueue_, 1, &submitInfo, inFlightFences_[frameIdx]);

    VkPresentInfoKHR presentInfo{};
    presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores = &renderFinishedSemaphores_[frameIdx];
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = &swapchain_;
    presentInfo.pImageIndices = &imageIndex;
    VkResult pres = vkQueuePresentKHR(graphicsQueue_, &presentInfo);
    if (pres == VK_ERROR_OUT_OF_DATE_KHR || pres == VK_SUBOPTIMAL_KHR) recreateSwapchain();

    drawQueue_.clear();
    skinPalettes_.clear();
    uiQueue_.clear();
    lightQueue_.clear();
    ++currentFrame_;
}

void VulkanEngine::cleanupSwapchain() {
    for (auto fb : framebuffers_) if (fb != VK_NULL_HANDLE) vkDestroyFramebuffer(device_, fb, nullptr);
    framebuffers_.clear();
    if (depthImageView_ != VK_NULL_HANDLE) vkDestroyImageView(device_, depthImageView_, nullptr);
    if (depthImage_ != VK_NULL_HANDLE) vkDestroyImage(device_, depthImage_, nullptr);
    if (depthMemory_ != VK_NULL_HANDLE) vkFreeMemory(device_, depthMemory_, nullptr);
    depthImageView_ = VK_NULL_HANDLE;
    depthImage_ = VK_NULL_HANDLE;
    depthMemory_ = VK_NULL_HANDLE;
    if (msaaColorView_ != VK_NULL_HANDLE) vkDestroyImageView(device_, msaaColorView_, nullptr);
    if (msaaColorImage_ != VK_NULL_HANDLE) vkDestroyImage(device_, msaaColorImage_, nullptr);
    if (msaaColorMemory_ != VK_NULL_HANDLE) vkFreeMemory(device_, msaaColorMemory_, nullptr);
    msaaColorView_ = VK_NULL_HANDLE;
    msaaColorImage_ = VK_NULL_HANDLE;
    msaaColorMemory_ = VK_NULL_HANDLE;
    for (auto view : swapchainImageViews_) if (view != VK_NULL_HANDLE) vkDestroyImageView(device_, view, nullptr);
    swapchainImageViews_.clear();
    swapchainImages_.clear();
    if (swapchain_ != VK_NULL_HANDLE) {
        vkDestroySwapchainKHR(device_, swapchain_, nullptr);
        swapchain_ = VK_NULL_HANDLE;
    }
}


void VulkanEngine::shutdown() {
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
        flushPendingDeletes(true);
        for (auto& [id, m] : meshes_) {
            vkDestroyBuffer(device_, m.vertexBuffer, nullptr);
            vkFreeMemory(device_, m.vertexMemory, nullptr);
            vkDestroyBuffer(device_, m.indexBuffer, nullptr);
            vkFreeMemory(device_, m.indexMemory, nullptr);
        }
        meshes_.clear();
        for (auto& [id, t] : textures_) destroyTexture(device_, t);
        textures_.clear();
        destroyTexture(device_, whiteTex_);
        destroyTexture(device_, flatNormalTex_);
        destroyTexture(device_, neutralLightmapTex_);
        materials_.clear();
        models_.clear();

        for (auto& f : frames_) {
            if (f.uniformBuffer) { vkDestroyBuffer(device_, f.uniformBuffer, nullptr); vkFreeMemory(device_, f.uniformMemory, nullptr); }
            if (f.skinBuffer) { vkDestroyBuffer(device_, f.skinBuffer, nullptr); vkFreeMemory(device_, f.skinMemory, nullptr); }
            if (f.uiBuffer) { vkDestroyBuffer(device_, f.uiBuffer, nullptr); vkFreeMemory(device_, f.uiMemory, nullptr); }
        }
        frames_.clear();

        for (auto& p : pipelines_) if (p) { vkDestroyPipeline(device_, p, nullptr); p = VK_NULL_HANDLE; }
        for (auto& p : shadowPipelines_) if (p) { vkDestroyPipeline(device_, p, nullptr); p = VK_NULL_HANDLE; }
        if (shadowSampler_) { vkDestroySampler(device_, shadowSampler_, nullptr); shadowSampler_ = VK_NULL_HANDLE; }
        if (shadowFramebuffer_) { vkDestroyFramebuffer(device_, shadowFramebuffer_, nullptr); shadowFramebuffer_ = VK_NULL_HANDLE; }
        if (shadowRenderPass_) { vkDestroyRenderPass(device_, shadowRenderPass_, nullptr); shadowRenderPass_ = VK_NULL_HANDLE; }
        if (shadowView_) { vkDestroyImageView(device_, shadowView_, nullptr); shadowView_ = VK_NULL_HANDLE; }
        if (shadowImage_) { vkDestroyImage(device_, shadowImage_, nullptr); shadowImage_ = VK_NULL_HANDLE; }
        if (shadowMemory_) { vkFreeMemory(device_, shadowMemory_, nullptr); shadowMemory_ = VK_NULL_HANDLE; }
        if (uiPipeline_) vkDestroyPipeline(device_, uiPipeline_, nullptr);
        if (uiPipelineLayout_) vkDestroyPipelineLayout(device_, uiPipelineLayout_, nullptr);
        if (pipelineLayout_) vkDestroyPipelineLayout(device_, pipelineLayout_, nullptr);
        if (textureSampler_) vkDestroySampler(device_, textureSampler_, nullptr);
        if (descriptorPool_) vkDestroyDescriptorPool(device_, descriptorPool_, nullptr);
        if (frameSetLayout_) vkDestroyDescriptorSetLayout(device_, frameSetLayout_, nullptr);
        if (materialSetLayout_) vkDestroyDescriptorSetLayout(device_, materialSetLayout_, nullptr);
        if (skinSetLayout_) vkDestroyDescriptorSetLayout(device_, skinSetLayout_, nullptr);
        if (renderPass_) vkDestroyRenderPass(device_, renderPass_, nullptr);

        for (auto sem : imageAvailableSemaphores_) vkDestroySemaphore(device_, sem, nullptr);
        for (auto sem : renderFinishedSemaphores_) vkDestroySemaphore(device_, sem, nullptr);
        for (auto fence : inFlightFences_) vkDestroyFence(device_, fence, nullptr);
        imageAvailableSemaphores_.clear();
        renderFinishedSemaphores_.clear();
        inFlightFences_.clear();

        if (commandPool_) vkDestroyCommandPool(device_, commandPool_, nullptr);
        cleanupSwapchain();
        vkDestroyDevice(device_, nullptr);
        device_ = VK_NULL_HANDLE;
    }
    if (surface_ != VK_NULL_HANDLE) { vkDestroySurfaceKHR(instance_, surface_, nullptr); surface_ = VK_NULL_HANDLE; }
    if (instance_ != VK_NULL_HANDLE) { vkDestroyInstance(instance_, nullptr); instance_ = VK_NULL_HANDLE; }
    initialized_ = false;
}
