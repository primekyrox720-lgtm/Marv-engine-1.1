#pragma once
// Chargeur glTF 2.0 / GLB : meshes (EXT_meshopt_compression, KHR_mesh_quantization),
// materiaux PBR (KHR_texture_basisu -> KTX2), normal maps, skins et animations.
#include "Model.h"
#include <string>

class VulkanEngine;

struct GltfLoadOptions {
    bool keepCollisionMesh = false;  // conserver les triangles pour la physique
    bool uploadToGpu = true;         // false = animations seulement (fichiers Rocketbox)
};

bool loadGltfModel(VulkanEngine* engine, const std::string& path, const std::string& modelId,
                   Model& out, const GltfLoadOptions& options = {});

// Charge uniquement les clips d'animation d'un fichier (ex: rocketbox/animations/m_walk_neutral.glb).
bool loadGltfAnimations(const std::string& path, std::vector<AnimClip>& outClips);
