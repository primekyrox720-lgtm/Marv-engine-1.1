#include "Game.h"
#include "../engine/GltfLoader.h"
#include "../engine/TextureLoader.h"
#include <android/log.h>
#include <cmath>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "MarvGame", __VA_ARGS__)

static MeshData makeGroundTile(float size, float uvRepeat) {
    MeshData m;
    float h = size * 0.5f;
    Vec3 n{0, 1, 0};
    m.vertices = {
        {{-h, 0, -h}, n, {0, 0}, {0, 0}},
        {{h, 0, -h}, n, {uvRepeat, 0}, {1, 0}},
        {{h, 0, h}, n, {uvRepeat, uvRepeat}, {1, 1}},
        {{-h, 0, h}, n, {0, uvRepeat}, {0, 1}},
    };
    m.indices = {0, 2, 1, 0, 3, 2};
    return m;
}

bool Game::init(ANativeWindow* window, uint32_t width, uint32_t height) {
    WorldConfig cfg;
    cfg.chunkSize = 128.0f;
    cfg.viewRadiusChunks = 2;
    engine_ = std::make_unique<VulkanEngine>(cfg);
    if (!engine_->init(window, width, height)) {
        engine_.reset();
        return false;
    }
    buildWorld();
    return true;
}

void Game::buildWorld() {
    VulkanEngine& e = *engine_;

    // Sol en asphalte : textures KTX2 (Basis) de assets/materials/asphalt
    TextureData tex;
    PbrMaterialDesc asphalt;
    asphalt.roughness = 1.0f;
    if (tex::loadTexture("materials/asphalt/color-1k.ktx2", tex) && e.registerTexture("asphalt/color", tex, true))
        asphalt.albedoTex = "asphalt/color";
    else
        asphalt.baseColor = {0.25f, 0.25f, 0.27f, 1.0f};
    if (tex::loadTexture("materials/asphalt/normal-1k.ktx2", tex) && e.registerTexture("asphalt/normal", tex, false))
        asphalt.normalTex = "asphalt/normal";
    if (tex::loadTexture("materials/asphalt/orm-1k.ktx2", tex) && e.registerTexture("asphalt/orm", tex, false))
        asphalt.ormTex = "asphalt/orm";
    e.registerPbrMaterial("mat_asphalt", asphalt);
    e.registerMesh("ground_tile", makeGroundTile(128.0f, 24.0f));

    // Modeles glTF
    GltfLoadOptions collide;
    collide.keepCollisionMesh = true;
    if (loadGltfModel(&e, "models/vehicles/family-sedan_lod2.glb", "sedan", car_, collide)) e.registerModel(&car_);
    if (loadGltfModel(&e, "models/buildings/garage_lod0.glb", "garage", garage_, collide)) e.registerModel(&garage_);
    if (loadGltfModel(&e, "characters/rocketbox/avatars/Male_Adult_04.glb", "male04", avatar_)) {
        avatarAnim_.bind(&avatar_);
        if (loadGltfAnimations("characters/rocketbox/animations/m_walk_neutral.glb", walkClips_) && !walkClips_.empty()) {
            int c = avatarAnim_.addClip(&walkClips_[0], true, true);
            avatarAnim_.play(c, 0.0f);
        }
    }

    std::vector<ChunkDef> chunks;
    for (int cz = -2; cz <= 1; ++cz) {
        for (int cx = -1; cx <= 1; ++cx) {
            ChunkDef ch;
            ch.cx = cx;
            ch.cz = cz;
            EntitySpawn ground;
            ground.meshId = "ground_tile";
            ground.materialId = "mat_asphalt";
            ground.position = {cx * 128.0f + 64.0f, 0.0f, cz * 128.0f + 64.0f};
            ch.entities.push_back(ground);
            chunks.push_back(ch);
        }
    }
    // Garage dans le chunk (0,0)
    for (auto& ch : chunks) {
        if (ch.cx == 0 && ch.cz == 0 && !garage_.nodes.empty()) {
            EntitySpawn g;
            g.modelId = "garage";
            g.position = {6.0f, 0.0f, 4.0f};
            g.rotationEuler = {0.0f, -1.57f, 0.0f};
            ch.entities.push_back(g);
        }
    }
    e.registerWorldChunks(chunks);
    LOGI("Monde construit");
}

void Game::update(float dt) {
    time_ += dt;
    if (!avatar_.nodes.empty()) {
        avatarAnim_.update(dt);
        avatarAnim_.computeGlobals(avatarAnim_.pose(), avatarGlobals_);
        avatarPalettes_.resize(avatar_.skins.size());
        for (size_t s = 0; s < avatar_.skins.size(); ++s)
            avatarAnim_.computeSkinPalette(avatarGlobals_, static_cast<int>(s), avatarPalettes_[s]);
    }
}

void Game::render(float dt) {
    if (!engine_) return;
    Vec3 target{0.0f, 0.9f, 0.0f};
    Vec3 cam{target.x + std::sin(camYaw_) * std::cos(camPitch_) * camDist_,
             target.y + std::sin(camPitch_) * camDist_,
             target.z + std::cos(camYaw_) * std::cos(camPitch_) * camDist_};
    engine_->setCamera(cam, target, 60.0f);

    if (!car_.nodes.empty()) engine_->drawModel(car_, Mat4::fromTRS(Vec3{0, 0, 0}, Vec3{0, 0.3f, 0}, Vec3{1, 1, 1}));
    if (!avatar_.nodes.empty()) {
        // Le personnage marche en cercle autour de la voiture
        float a = time_ * 0.35f;
        Vec3 p{std::cos(a) * 3.5f, 0.0f, std::sin(a) * 3.5f};
        engine_->drawModel(avatar_, Mat4::fromTRS(p, Vec3{0, -a, 0}, Vec3{1, 1, 1}), &avatarGlobals_, &avatarPalettes_);
    }
    engine_->renderFrame(dt);
}

void Game::onTouchDown(int id, float x, float y) {
    if (dragId_ < 0) { dragId_ = id; lastX_ = x; lastY_ = y; }
}
void Game::onTouchMove(int id, float x, float y) {
    if (id != dragId_) return;
    camYaw_ -= (x - lastX_) * 0.005f;
    camPitch_ = clampf(camPitch_ + (y - lastY_) * 0.004f, 0.05f, 1.3f);
    lastX_ = x; lastY_ = y;
}
void Game::onTouchUp(int id, float, float) { if (id == dragId_) dragId_ = -1; }

void Game::shutdown() {
    if (engine_) engine_->shutdown();
    engine_.reset();
}
