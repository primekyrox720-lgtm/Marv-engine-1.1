#pragma once
// Scene de jeu : route + garage + berline + personnage anime, charges depuis les vrais assets GLB/KTX2.
#include "../engine/Animator.h"
#include "../engine/Model.h"
#include "../engine/VulkanEngine.h"
#include <memory>

class Game {
public:
    bool init(ANativeWindow* window, uint32_t width, uint32_t height);
    void update(float dt);
    void render(float dt);
    void shutdown();
    bool ready() const { return engine_ != nullptr; }

    // Entrees tactiles (coordonnees ecran en pixels)
    void onTouchDown(int id, float x, float y);
    void onTouchMove(int id, float x, float y);
    void onTouchUp(int id, float x, float y);

private:
    void buildWorld();

    std::unique_ptr<VulkanEngine> engine_;
    Model car_, garage_, avatar_;
    std::vector<AnimClip> walkClips_;
    Animator avatarAnim_;
    std::vector<Mat4> avatarGlobals_;
    std::vector<std::vector<Mat4>> avatarPalettes_;
    float time_ = 0.0f;
    float camYaw_ = 0.6f, camPitch_ = 0.25f, camDist_ = 7.0f;
    int dragId_ = -1;
    float lastX_ = 0, lastY_ = 0;
};
