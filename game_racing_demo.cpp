#include "engine/VulkanEngine.h"
#include <cmath>

// Exemple minimaliste de generation procedurale de geometrie de test
// (Dans ton vrai jeu, remplace ces fonctions par un chargeur .obj / .gltf et stb_image.h)
MeshData createTestQuad(float width, float length, float uvRepeat) {
    MeshData m;
    float hw = width * 0.5f;
    float hl = length * 0.5f;
    m.vertices = {
        {{-hw, 0.0f, -hl}, {0.0f, 0.0f},         {0.0f, 0.0f}},
        {{ hw, 0.0f, -hl}, {uvRepeat, 0.0f},     {1.0f, 0.0f}},
        {{ hw, 0.0f,  hl}, {uvRepeat, uvRepeat}, {1.0f, 1.0f}},
        {{-hw, 0.0f,  hl}, {0.0f, uvRepeat},     {0.0f, 1.0f}}
    };
    m.indices = {0, 2, 1, 0, 3, 2};
    return m;
}

MeshData createTestBox(float sx, float sy, float sz) {
    MeshData m;
    float hx = sx * 0.5f, hy = sy * 0.5f, hz = sz * 0.5f;
    m.vertices = {
        {{-hx, -hy,  hz}, {0, 1}, {0, 1}}, {{ hx, -hy,  hz}, {1, 1}, {1, 1}},
        {{ hx,  hy,  hz}, {1, 0}, {1, 0}}, {{-hx,  hy,  hz}, {0, 0}, {0, 0}},
        {{-hx, -hy, -hz}, {1, 1}, {1, 1}}, {{ hx, -hy, -hz}, {0, 1}, {0, 1}},
        {{ hx,  hy, -hz}, {0, 0}, {0, 0}}, {{-hx,  hy, -hz}, {1, 0}, {1, 0}}
    };
    m.indices = {
        0,1,2, 0,2,3, // Avant
        1,5,6, 1,6,2, // Droite
        5,4,7, 5,7,6, // Arriere
        4,0,3, 4,3,7, // Gauche
        3,2,6, 3,6,7, // Haut
        4,5,1, 4,1,0  // Bas
    };
    return m;
}

TextureData createSolidTexture(uint8_t r, uint8_t g, uint8_t b) {
    TextureData t;
    t.width = 4; t.height = 4;
    t.rgbaPixels.resize(4 * 4 * 4);
    for (size_t i = 0; i < 16; ++i) {
        t.rgbaPixels[i*4 + 0] = r;
        t.rgbaPixels[i*4 + 1] = g;
        t.rgbaPixels[i*4 + 2] = b;
        t.rgbaPixels[i*4 + 3] = 255;
    }
    return t;
}

void runRacingDemo(ANativeWindow* window, uint32_t width, uint32_t height) {
    WorldConfig cfg;
    cfg.chunkSize = 128.0f;
    cfg.viewRadiusChunks = 2;
    cfg.skyFogColor = {0.58f, 0.75f, 0.89f, 0.0042f};

    VulkanEngine engine(cfg);
    if (!engine.init(window, width, height,
                     "shaders/mobile_baked.vert.spv",
                     "shaders/mobile_baked.frag.spv")) {
        return;
    }

    // 1. Enregistrement des assets generiques (remplacables par tes modeles 3D)
    engine.registerMesh("road_segment", createTestQuad(14.0f, 128.0f, 8.0f));
    engine.registerMesh("cliff_block",  createTestBox(12.0f, 18.0f, 24.0f));
    engine.registerMesh("car_body",     createTestBox(1.9f, 1.1f, 4.3f));

    // Materiaux avec lightmap precalculee (valeur 128 = 0.5 * 2.0 = neutre dans le shader)
    TextureData neutralLight = createSolidTexture(135, 130, 120);
    engine.registerMaterial("mat_asphalt", createSolidTexture(65, 65, 70),   neutralLight);
    engine.registerMaterial("mat_cliff",   createSolidTexture(195, 145, 95), neutralLight);
    engine.registerMaterial("mat_car_red", createSolidTexture(175, 45, 40),  neutralLight);

    // 2. Assemblage de la piste sur 3 chunks consecutifs
    std::vector<ChunkDef> worldChunks;
    for (int cz = -2; cz <= 0; ++cz) {
        ChunkDef ch;
        ch.cx = 0;
        ch.cz = cz;
        float zCenter = cz * 128.0f + 64.0f;

        ch.entities.push_back({"road_segment", "mat_asphalt", {0.0f, 0.0f, zCenter}, {0,0,0}, {1,1,1}});
        ch.entities.push_back({"cliff_block",  "mat_cliff",   {-13.0f, 9.0f, zCenter}, {0, 0.1f, 0}, {1,1,1}});
        ch.entities.push_back({"cliff_block",  "mat_cliff",   { 15.0f, 7.0f, zCenter}, {0,-0.15f,0}, {1,1,1}});
        worldChunks.push_back(ch);
    }

    // Ajout de la voiture dans le chunk 0
    worldChunks.back().entities.push_back({
        "car_body", "mat_car_red", {2.0f, 0.65f, 10.0f}, {0.0f, -0.15f, 0.0f}, {1,1,1}
    });

    engine.registerWorldChunks(worldChunks);

    // 3. Boucle de rendu 60 FPS
    Vec3 carPos{2.0f, 0.65f, 10.0f};
    for (int frame = 0; frame < 600; ++frame) {
        carPos.z -= 0.45f;
        Vec3 camPos{carPos.x + 1.6f, carPos.y + 1.5f, carPos.z + 5.2f};
        Vec3 camTarget{carPos.x - 0.8f, carPos.y + 0.5f, carPos.z - 8.0f};

        engine.setCamera(camPos, camTarget, 62.0f);
        engine.renderFrame(1.0 / 60.0);
    }

    engine.shutdown();
}
