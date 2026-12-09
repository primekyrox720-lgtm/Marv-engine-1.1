#pragma once
#include "Model.h"
#include "SpatialCuller.h"
#include "WorldData.h"
#include <android/native_window.h>
#ifndef VK_USE_PLATFORM_ANDROID_KHR
#define VK_USE_PLATFORM_ANDROID_KHR
#endif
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
    bool skinned = false;
};

struct GpuTexture {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
};

// Materiau PBR (albedo + normal map + ORM + lightmap optionnelle)
struct PbrMaterialDesc {
    std::string albedoTex;    // id de texture (registerTexture), vide = blanc
    std::string normalTex;    // vide = normale plate
    std::string ormTex;       // vide = AO 1 / rugosite 1 / metal 1 (multiplies par les facteurs)
    std::string lightmapTex;  // vide = pas de lightmap
    Vec4 baseColor{1.0f, 1.0f, 1.0f, 1.0f};
    float metallic = 0.0f;
    float roughness = 1.0f;
    float normalScale = 1.0f;
    float lightmapStrength = 1.0f;  // utilise seulement si lightmapTex est defini
    float alphaCutoff = 0.0f;       // > 0 = alpha test (feuillages)
    Vec3 emissive;
    bool alphaBlend = false;
    bool doubleSided = false;
};

struct GpuMaterial {
    PbrMaterialDesc desc;
    VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
};

struct PushConstantData {
    float model[16];
    float baseColor[4];
    float params[4];
    float emissive[4];
    float extra[4];  // x = fondu de LOD (voir shaders/common.glsl). 128 octets : minimum garanti par Vulkan
};
static_assert(sizeof(PushConstantData) <= 128, "push constants > 128 octets (limite garantie Vulkan)");

struct GpuLight {
    float posRadius[4];
    float colorIntensity[4];
    float dirCos[4];
    float params[4];
};

struct FrameUniforms {
    float viewProj[16];
    float camPos[4];
    float sunDir[4];
    float sunColor[4];
    float skyAmbient[4];
    float groundAmbient[4];
    float fog[4];
    float lightViewProj[16];
    float shadowParams[4];  // x = force, y = taille texel, z = biais, w = nombre de lumieres
    GpuLight lights[16];
};

// Element d'interface tactile (en pixels ecran)
struct UIShape {
    float cx = 0, cy = 0, radius = 0;  // disque / anneau
    float ring = 0.0f;                 // 0 = disque plein, sinon epaisseur relative de l'anneau
    Vec4 color{1, 1, 1, 0.5f};
    bool rect = false;                 // rectangle plein (cx,cy = centre, radius = demi-largeur, ring = demi-hauteur)
};

class VulkanEngine {
public:
    static constexpr uint32_t kMaxJoints = 128;
    static constexpr uint32_t kMaxLights = 16;  // doit correspondre a shaders/common.glsl

    explicit VulkanEngine(const WorldConfig& config);
    ~VulkanEngine();

    // Les shaders SPIR-V sont integres au binaire (compiles par CMake).
    bool init(ANativeWindow* window, uint32_t width, uint32_t height);

    bool registerMesh(const std::string& meshId, const MeshData& data);
    bool registerSkinnedMesh(const std::string& meshId, const SkinnedMeshData& data);
    bool registerTexture(const std::string& textureId, const TextureData& data, bool srgb);
    bool registerPbrMaterial(const std::string& materialId, const PbrMaterialDesc& desc);
    // Compatibilite avec l'ancienne API (albedo + lightmap)
    bool registerMaterial(const std::string& materialId, const TextureData& albedoAtlas, const TextureData& lightmap);
    bool hasTexture(const std::string& id) const { return textures_.count(id) != 0; }

    void registerModel(const Model* model);               // utilisable ensuite via EntitySpawn::modelId
    void unregisterModel(const std::string& modelId) { models_.erase(modelId); }
    // Libere les meshes, textures et materiaux GPU d'un modele (streaming). La destruction Vulkan est
    // differee de quelques frames, le temps que le GPU ait fini les frames en vol qui les utilisent.
    void releaseModel(Model& model);
    // Test de visibilite d'une sphere (monde) contre le frustum de la camera courante (setCamera).
    bool isSphereVisible(Vec3 center, float radius) const { return culler_.isSphereVisible(center.x, center.y, center.z, radius); }
    Vec3 cameraPosition() const { return cameraPos_; }
    void registerWorldChunks(const std::vector<ChunkDef>& chunks);
    void setCamera(Vec3 pos, Vec3 target, float fovDegrees = 60.0f);
    void setConfig(const WorldConfig& cfg) { config_ = cfg; }
    // Eclairage global (soleil/lune, ambiance, brouillard, force des ombres) : voir engine/DayNight.h
    void setLighting(const LightingState& l);
    // Lumiere dynamique pour la frame en cours (videe apres renderFrame). Les plus proches de la camera sont gardees.
    void addLight(const PointLight& light) { lightQueue_.push_back(light); }

    // Soumission pour la frame en cours (videe apres renderFrame)
    void drawMesh(const std::string& meshId, const std::string& materialId, const Mat4& world);
    // nodeGlobals : matrices des noeuds (espace modele), nullptr = pose de repos
    // skinPalettes : une palette par skin du modele (pour les personnages animes)
    // lodFade : fondu en trame pendant un changement de LOD. 0 = opaque normal, t in ]0,1] = en train
    // d'apparaitre (t = part de pixels dessines), -t = en train de disparaitre (motif complementaire).
    void drawModel(const Model& model, const Mat4& world, const std::vector<Mat4>* nodeGlobals = nullptr,
                   const std::vector<std::vector<Mat4>>* skinPalettes = nullptr, float lodFade = 0.0f);
    void drawUI(const UIShape& shape);

    void renderFrame(double deltaTime);
    void shutdown();

    uint32_t width() const { return swapchainExtent_.width; }
    uint32_t height() const { return swapchainExtent_.height; }
    const Mat4& viewProj() const { return viewProj_; }

private:
    struct DrawItem {
        const GpuMesh* mesh;
        const GpuMaterial* material;
        Mat4 world;
        int skinIndex;  // index dans skinPalettes_ ou -1
        float sortKey;
        Vec3 boundCenter;   // sphere englobante (monde) pour le tri des ombres
        float boundRadius;
        float lodFade = 0.0f;  // 0 = pas de fondu (voir drawModel)
    };

    bool createInstance();
    bool createSurface(ANativeWindow* window);
    bool pickPhysicalDevice();
    bool createLogicalDevice();
    bool createSwapchain(uint32_t width, uint32_t height);
    bool createDepthResources();
    bool createRenderPass();
    bool createFramebuffers();
    bool createDescriptorLayoutsAndPool();
    bool createTextureSampler();
    bool createPipelines();
    VkPipeline createPipeline(bool skinned, bool blend, bool doubleSided);
    bool createMsaaColor();
    bool createUIPipeline();
    bool createShadowResources();
    VkPipeline createShadowPipeline(bool skinned, bool alphaTest);
    Mat4 computeShadowMatrix(Vec3& center) const;
    bool createCommandPoolAndBuffers();
    bool createSyncObjects();
    bool createFrameResources();
    bool createDefaultTextures();
    bool recreateSwapchain();

    uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags props);
    bool createBuffer(VkDeviceSize size, VkBufferUsageFlags usage,
                      VkMemoryPropertyFlags props, VkBuffer& buf, VkDeviceMemory& mem);
    bool uploadBuffer(const void* data, VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer& buf, VkDeviceMemory& mem);
    bool createGpuTexture(const TextureData& texData, VkFormat format, GpuTexture& outTex);
    VkCommandBuffer beginSingleTimeCommands();
    void endSingleTimeCommands(VkCommandBuffer cmd);
    VkShaderModule createShaderModule(const uint32_t* code, size_t sizeBytes);
    const GpuTexture& textureOr(const std::string& id, const GpuTexture& fallback) const;
    void queueModel(const Model& model, const Mat4& world, const std::vector<Mat4>* nodeGlobals, int skinBase, float lodFade = 0.0f);

    void cleanupSwapchain();
    void flushPendingDeletes(bool all);

    // Ressources liberees en attente de destruction (le GPU peut encore les lire)
    struct PendingDelete {
        uint64_t frame = 0;
        std::vector<GpuMesh> meshes;
        std::vector<GpuTexture> textures;
        std::vector<VkDescriptorSet> sets;
    };
    std::vector<PendingDelete> pendingDeletes_;

    WorldConfig config_;
    SpatialCuller culler_;
    ANativeWindow* window_ = nullptr;

    VkInstance instance_ = VK_NULL_HANDLE;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties deviceProps_{};
    bool anisotropySupported_ = false;
    uint32_t graphicsQueueFamily_ = 0;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue graphicsQueue_ = VK_NULL_HANDLE;

    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    VkFormat swapchainFormat_ = VK_FORMAT_B8G8R8A8_UNORM;
    bool swapchainIsSrgb_ = false;
    VkExtent2D swapchainExtent_{0, 0};
    std::vector<VkImage> swapchainImages_;
    std::vector<VkImageView> swapchainImageViews_;

    VkFormat depthFormat_ = VK_FORMAT_D16_UNORM;
    VkImage depthImage_ = VK_NULL_HANDLE;
    VkDeviceMemory depthMemory_ = VK_NULL_HANDLE;
    VkImageView depthImageView_ = VK_NULL_HANDLE;
    // Anticrenelage MSAA (4x si le GPU le permet) : image couleur multi-echantillons resolue dans la swapchain
    VkSampleCountFlagBits msaaSamples_ = VK_SAMPLE_COUNT_1_BIT;
    VkImage msaaColorImage_ = VK_NULL_HANDLE;
    VkDeviceMemory msaaColorMemory_ = VK_NULL_HANDLE;
    VkImageView msaaColorView_ = VK_NULL_HANDLE;

    VkRenderPass renderPass_ = VK_NULL_HANDLE;
    std::vector<VkFramebuffer> framebuffers_;

    VkDescriptorSetLayout frameSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout materialSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout skinSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;
    VkSampler textureSampler_ = VK_NULL_HANDLE;

    VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline pipelines_[8] = {};  // bit0 = skinned, bit1 = blend, bit2 = double face
    // Ombres : shadow map de profondeur, render pass dediee, pipelines (bit0 = skinned, bit1 = alpha test)
    VkFormat shadowFormat_ = VK_FORMAT_D16_UNORM;
    VkImage shadowImage_ = VK_NULL_HANDLE;
    VkDeviceMemory shadowMemory_ = VK_NULL_HANDLE;
    VkImageView shadowView_ = VK_NULL_HANDLE;
    VkRenderPass shadowRenderPass_ = VK_NULL_HANDLE;
    VkFramebuffer shadowFramebuffer_ = VK_NULL_HANDLE;
    VkSampler shadowSampler_ = VK_NULL_HANDLE;
    VkPipeline shadowPipelines_[4] = {};
    uint32_t shadowSize_ = 2048;
    VkPipelineLayout uiPipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline uiPipeline_ = VK_NULL_HANDLE;

    VkCommandPool commandPool_ = VK_NULL_HANDLE;
    std::vector<VkCommandBuffer> commandBuffers_;

    std::vector<VkSemaphore> imageAvailableSemaphores_;
    std::vector<VkSemaphore> renderFinishedSemaphores_;
    std::vector<VkFence> inFlightFences_;
    uint64_t currentFrame_ = 0;

    // Ressources par frame en vol
    struct FrameResources {
        VkBuffer uniformBuffer = VK_NULL_HANDLE;
        VkDeviceMemory uniformMemory = VK_NULL_HANDLE;
        void* uniformMapped = nullptr;
        VkDescriptorSet frameSet = VK_NULL_HANDLE;

        VkBuffer skinBuffer = VK_NULL_HANDLE;
        VkDeviceMemory skinMemory = VK_NULL_HANDLE;
        void* skinMapped = nullptr;
        VkDescriptorSet skinSet = VK_NULL_HANDLE;

        VkBuffer uiBuffer = VK_NULL_HANDLE;
        VkDeviceMemory uiMemory = VK_NULL_HANDLE;
        void* uiMapped = nullptr;
    };
    std::vector<FrameResources> frames_;
    VkDeviceSize skinStride_ = 0;
    static constexpr uint32_t kMaxSkinnedDrawsPerFrame = 96;
    static constexpr uint32_t kMaxUIVerticesPerFrame = 6 * 256;

    GpuTexture whiteTex_, flatNormalTex_, neutralLightmapTex_;
    std::unordered_map<std::string, GpuMesh> meshes_;
    std::unordered_map<std::string, GpuTexture> textures_;
    std::unordered_map<std::string, GpuMaterial> materials_;
    std::unordered_map<std::string, const Model*> models_;

    std::vector<DrawItem> drawQueue_;
    std::vector<std::vector<Mat4>> skinPalettes_;
    std::vector<UIShape> uiQueue_;
    std::vector<PointLight> lightQueue_;

    Vec3 cameraPos_{0.0f, 3.0f, 10.0f};
    Mat4 viewProj_ = Mat4::identity();
    float fovDegrees_ = 60.0f;
    Vec3 cameraTarget_{0, 0, 0};
    bool initialized_ = false;
};
