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

struct WorldConfig {
    float chunkSize = 128.0f;
    int32_t viewRadiusChunks = 2;
    uint32_t maxFramesInFlight = 2;
    Vec4 skyFogColor{0.58f, 0.75f, 0.89f, 0.0042f};
    Vec3 sunDirection{-0.35f, -0.85f, -0.4f};  // Direction de la lumiere (vers le sol)
    Vec3 sunColor{3.2f, 3.0f, 2.7f};
    Vec3 skyAmbient{0.55f, 0.65f, 0.8f};
    Vec3 groundAmbient{0.35f, 0.3f, 0.25f};
};
