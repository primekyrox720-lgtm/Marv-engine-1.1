#pragma once
#include "MathLib.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

// Sommet statique : position, normale (relief/eclairage), UV atlas/albedo, UV lightmap.
struct Vertex {
    Vec3 pos;
    Vec3 normal{0.0f, 1.0f, 0.0f};
    Vec2 uv0; // UV albedo / normal map / ORM
    Vec2 uv1; // UV lightmap
};

// Sommet anime (skinning GPU, 4 os max par sommet).
struct SkinnedVertex {
    Vec3 pos;
    Vec3 normal{0.0f, 1.0f, 0.0f};
    Vec2 uv0;
    uint16_t joints[4]{0, 0, 0, 0};
    float weights[4]{1.0f, 0.0f, 0.0f, 0.0f};
};

struct MeshData {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
};

struct SkinnedMeshData {
    std::vector<SkinnedVertex> vertices;
    std::vector<uint32_t> indices;
};

// Texture RGBA8. rgbaPixels contient tous les niveaux de mip concatenes (niveau 0 en premier).
struct TextureData {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t mipCount = 1;
    std::vector<uint8_t> rgbaPixels;
};

struct EntitySpawn {
    std::string meshId;      // Geometrie simple (ou vide si modelId est utilise)
    std::string materialId;  // Materiau de la geometrie simple
    Vec3 position;
    Vec3 rotationEuler;      // Radians (pitch, yaw, roll)
    Vec3 scale{1.0f, 1.0f, 1.0f};
    std::string modelId;     // Modele glTF complet (hierarchie + materiaux) - prioritaire si non vide
};

struct ChunkDef {
    int32_t cx = 0;
    int32_t cz = 0;
    float minY = -32.0f;
    float maxY = 128.0f;
    std::vector<EntitySpawn> entities;
};

// Lumiere dynamique (lampadaire, phare, gyrophare...). Soumise chaque frame via VulkanEngine::addLight.
struct PointLight {
    Vec3 position;
    float radius = 10.0f;          // portee en metres (attenuation nulle au-dela)
    Vec3 color{1.0f, 1.0f, 1.0f};
    float intensity = 10.0f;
    Vec3 direction{0.0f, -1.0f, 0.0f};  // utilise seulement pour un spot
    float cosOuter = -2.0f;        // < -1 = lumiere ponctuelle, sinon cone de spot (cos de l'angle exterieur)
    float cosInner = 1.0f;         // cos de l'angle interieur du spot (pleine intensite)
};

// Etat d'eclairage global (soleil/lune, ambiance, brouillard), calcule par le cycle jour/nuit.
struct LightingState {
    Vec3 sunDirection{-0.35f, -0.85f, -0.4f};
    Vec3 sunColor{3.2f, 3.0f, 2.7f};
    Vec3 skyAmbient{0.55f, 0.65f, 0.8f};
    Vec3 groundAmbient{0.35f, 0.3f, 0.25f};
    Vec4 skyFogColor{0.58f, 0.75f, 0.89f, 0.0042f};
    float shadowStrength = 1.0f;   // 0 = pas d'ombre portee, 1 = ombre pleine
    float night = 0.0f;            // 0 = jour, 1 = nuit noire (pour allumer phares et lampadaires)
};

struct WorldConfig {
    float chunkSize = 128.0f;
    int32_t viewRadiusChunks = 2;
    uint32_t maxFramesInFlight = 2;
    Vec4 skyFogColor{0.58f, 0.75f, 0.89f, 0.0042f};
    Vec3 sunDirection{-0.35f, -0.85f, -0.4f};  // Direction de la lumiere (vers le sol)
    Vec3 sunColor{3.2f, 3.0f, 2.7f};
    Vec3 skyAmbient{0.55f, 0.65f, 0.8f};
    Vec3 groundAmbient{0.35f, 0.3f, 0.25f};
    // Ombres portees du soleil (shadow map unique centree sur la camera)
    uint32_t shadowMapSize = 2048;
    float shadowDistance = 45.0f;  // demi-largeur de la zone ombree en metres
    float shadowStrength = 1.0f;
};
