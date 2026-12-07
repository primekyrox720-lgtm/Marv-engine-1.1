#pragma once
#include "SpatialCuller.h"
#include "WorldData.h"
#include <android/native_window.h>
#include <vulkan/vulkan.h>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

struct GpuMesh {
    VkBuffer vertexBuffer = VK_NULL_HANDLE;
    VkDeviceMemory vertexMemory = VK_NULL_HANDLE;
    VkBuffer indexBuffer = VK_NULL_HANDLE;
    VkDeviceMemory indexMemory = VK_NULL_HANDLE;
    uint32_t indexCount = 0;
};

struct GpuTexture {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
};

struct GpuMaterial {
    GpuTexture albedoAtlas;
    GpuTexture lightmap;
    VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
};

struct PushConstantData {
    float mvp[16];
    float fogColorAndDensity[4];
};

class VulkanEngine {
public:
    explicit VulkanEngine(const WorldConfig& config);
    ~VulkanEngine();

    bool init(ANativeWindow* window, uint32_t width, uint32_t height,
              const std::string& vertSpvPath, const std::string& fragSpvPath);

    bool registerMesh(const std::string& meshId, const MeshData& data);
    bool registerMaterial(const std::string& materialId,
                          const TextureData& albedoAtlas,
                          const TextureData& lightmap);

    void registerWorldChunks(const std::vector<ChunkDef>& chunks);
    void setCamera(Vec3 pos, Vec3 target, float fovDegrees = 60.0f);
    void renderFrame(double deltaTime);
    void shutdown();

private:
    bool createInstance();
    bool createSurface(ANativeWindow* window);
    bool pickPhysicalDevice();
    bool createLogicalDevice();
    bool createSwapchain(uint32_t width, uint32_t height);
    bool createDepthResources();
    bool createRenderPass();
    bool createFramebuffers();
    bool createDescriptorSetLayoutAndPool();
    bool createTextureSampler();
    bool createGraphicsPipeline(const std::string& vertPath, const std::string& fragPath);
    bool createCommandPoolAndBuffers();
    bool createSyncObjects();

    uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags props);
    bool createBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                      VkMemoryPropertyFlags props, VkBuffer& buf, VkDeviceMemory& mem);
    bool createGpuTexture(const TextureData& texData, VkFormat format, GpuTexture& outTex);
    VkCommandBuffer beginSingleTimeCommands();
    void endSingleTimeCommands(VkCommandBuffer cmd);
    void transitionImageLayout(VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout);
    void copyBufferToImage(VkBuffer buffer, VkImage image, uint32_t width, uint32_t height);
    VkShaderModule loadShaderModule(const std::string& filePath);

    void cleanupSwapchain();

    WorldConfig config_;
    SpatialCuller culler_;

    VkInstance instance_ = VK_NULL_HANDLE;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    uint32_t graphicsQueueFamily_ = 0;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue graphicsQueue_ = VK_NULL_HANDLE;

    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    VkFormat swapchainFormat_ = VK_FORMAT_B8G8R8A8_UNORM;
    VkExtent2D swapchainExtent_{0, 0};
    std::vector<VkImage> swapchainImages_;
    std::vector<VkImageView> swapchainImageViews_;

    VkImage depthImage_ = VK_NULL_HANDLE;
    VkDeviceMemory depthMemory_ = VK_NULL_HANDLE;
    VkImageView depthImageView_ = VK_NULL_HANDLE;

    VkRenderPass renderPass_ = VK_NULL_HANDLE;
    std::vector<VkFramebuffer> framebuffers_;

    VkDescriptorSetLayout descriptorSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;
    VkSampler textureSampler_ = VK_NULL_HANDLE;

    VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline graphicsPipeline_ = VK_NULL_HANDLE;

    VkCommandPool commandPool_ = VK_NULL_HANDLE;
    std::vector<VkCommandBuffer> commandBuffers_;

    std::vector<VkSemaphore> imageAvailableSemaphores_;
    std::vector<VkSemaphore> renderFinishedSemaphores_;
    std::vector<VkFence> inFlightFences_;
    uint32_t currentFrame_ = 0;

    std::unordered_map<std::string, GpuMesh> meshes_;
    std::unordered_map<std::string, GpuMaterial> materials_;

    Vec3 cameraPos_{0.0f, 3.0f, 10.0f};
    Mat4 viewProj_ = Mat4::identity();
    bool initialized_ = false;
};
