#pragma once
// Chargeur glTF 2.0 / GLB : meshes (EXT_meshopt_compression, KHR_mesh_quantization),
// materiaux PBR (KHR_texture_basisu -> KTX2), normal maps, skins et animations.
//
// Deux phases, pour le streaming :
//   1. parseGltfModel  : CPU uniquement (lecture, decodage, sommets). Utilisable depuis un thread de fond.
//   2. uploadGltfModel : envoi au GPU, sur le thread de rendu.
// loadGltfModel enchaine les deux (chargement synchrone classique).
#include "Model.h"
#include "VulkanEngine.h"  // PbrMaterialDesc
#include <string>
#include <vector>

struct GltfLoadOptions {
    bool keepCollisionMesh = false;  // conserver les triangles pour la physique
    bool uploadToGpu = true;         // false = animations seulement (fichiers Rocketbox), ou collision seule
    bool decodeTextures = true;      // false = pas de decodage d'images (collision seule, plus rapide)
    uint32_t maxTextureSize = 0;     // > 0 : les textures plus grandes sont reduites (memoire GPU mobile)
};

// Resultat de la phase CPU : tout ce qu'il faut pour creer les ressources GPU.
struct GltfCpuModel {
    struct Texture { std::string id; TextureData data; bool srgb = true; };
    struct Material { std::string id; PbrMaterialDesc desc; };
    struct StaticMesh { std::string id; MeshData data; };
    struct SkinnedMesh { std::string id; SkinnedMeshData data; };

    Model model;
    std::vector<Texture> textures;
    std::vector<Material> materials;
    std::vector<StaticMesh> meshes;
    std::vector<SkinnedMesh> skinnedMeshes;
    size_t gpuBytes = 0;  // estimation de la memoire GPU (textures RGBA + sommets + index)
};

bool parseGltfModel(const std::string& path, const std::string& modelId, GltfCpuModel& out,
                    const GltfLoadOptions& options = {});
bool uploadGltfModel(VulkanEngine* engine, GltfCpuModel& cpu, Model& out);

bool loadGltfModel(VulkanEngine* engine, const std::string& path, const std::string& modelId,
                   Model& out, const GltfLoadOptions& options = {});

// Charge uniquement les clips d'animation d'un fichier (ex: rocketbox/animations/m_walk_neutral.glb).
bool loadGltfAnimations(const std::string& path, std::vector<AnimClip>& outClips);
