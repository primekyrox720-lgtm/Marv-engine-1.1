#pragma once
// Representation CPU d'un modele glTF charge : hierarchie de noeuds, primitives GPU, skins, animations.
#include "WorldData.h"
#include <string>
#include <unordered_map>
#include <vector>

struct PrimitiveDesc {
    std::string meshId;      // Identifiant GPU (VulkanEngine::registerMesh / registerSkinnedMesh)
    std::string materialId;  // Identifiant GPU du materiau
    bool skinned = false;
    Vec3 boundsMin, boundsMax;
};

struct NodeDesc {
    std::string name;
    int parent = -1;
    std::vector<int> children;
    Vec3 translation;
    Quat rotation;
    Vec3 scale{1.0f, 1.0f, 1.0f};
    int mesh = -1;  // index dans Model::meshes
    int skin = -1;  // index dans Model::skins
};

struct SkinDesc {
    std::vector<int> joints;          // index de noeuds
    std::vector<Mat4> inverseBind;
};

enum class AnimPath { Translation, Rotation, Scale };

struct AnimChannel {
    std::string nodeName;  // utilise pour le reciblage entre fichiers (animations Rocketbox separees)
    int node = -1;
    AnimPath path = AnimPath::Rotation;
    bool step = false;
    std::vector<float> times;
    std::vector<float> values;  // 3 ou 4 composantes par cle
};

struct AnimClip {
    std::string name;
    float duration = 0.0f;
    std::vector<AnimChannel> channels;
};

struct Model {
    std::string id;
    std::vector<NodeDesc> nodes;
    std::vector<int> roots;
    std::vector<std::vector<PrimitiveDesc>> meshes;
    std::vector<SkinDesc> skins;
    std::vector<AnimClip> animations;
    std::unordered_map<std::string, int> nodeByName;
    Vec3 boundsMin{1e30f, 1e30f, 1e30f};
    Vec3 boundsMax{-1e30f, -1e30f, -1e30f};

    // Geometrie de collision (espace modele) pour la physique, optionnelle.
    std::vector<Vec3> collisionVertices;
    std::vector<uint32_t> collisionIndices;

    // Ressources GPU creees pour ce modele (remplies par uploadGltfModel), pour VulkanEngine::releaseModel.
    std::vector<std::string> gpuMeshIds;
    std::vector<std::string> gpuTextureIds;
    std::vector<std::string> gpuMaterialIds;

    int findNode(const std::string& name) const {
        auto it = nodeByName.find(name);
        return it == nodeByName.end() ? -1 : it->second;
    }
    Mat4 localMatrix(int n) const { return Mat4::fromTRS(nodes[n].translation, nodes[n].rotation, nodes[n].scale); }
    // Matrices globales (espace modele) de la pose de repos.
    void computeBindGlobals(std::vector<Mat4>& out) const;
};
