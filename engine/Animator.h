#pragma once
// Lecture et melange d'animations squelettiques, avec reciblage par nom d'os
// (les animations Rocketbox sont dans des fichiers separes des avatars).
#include "Model.h"
#include <vector>

struct Pose {
    std::vector<Vec3> t;
    std::vector<Quat> r;
    std::vector<Vec3> s;
    void resize(size_t n) { t.resize(n); r.resize(n); s.resize(n, Vec3{1, 1, 1}); }
};

class Animator {
public:
    void bind(const Model* model);

    // inPlace : supprime le deplacement horizontal de la racine (le gameplay deplace le perso)
    int addClip(const AnimClip* clip, bool loop, bool inPlace = true);
    void play(int clipIndex, float fadeSeconds = 0.25f, float speed = 1.0f, bool restart = false);
    void update(float dt);
    // Fondu depuis une pose figee (ex: sortie de ragdoll vers une animation de relevage)
    void blendFromPose(const Pose& pose, float fadeSeconds);
    // Convertit des matrices globales (espace modele) en pose locale
    void poseFromGlobals(const std::vector<Mat4>& globals, Pose& out) const;

    int currentClip() const { return current_.clip; }
    float currentTime() const { return current_.time; }
    float normalizedTime() const;
    bool finished() const;  // clip non bouclant arrive au bout

    const Pose& pose() const { return pose_; }
    Pose& pose() { return pose_; }
    void samplePose(int clipIndex, float time, Pose& out) const;

    // Matrices globales (espace modele) a partir d'une pose
    void computeGlobals(const Pose& pose, std::vector<Mat4>& globals) const;
    // Palette de skinning pour un skin (matrices joint * inverseBind)
    void computeSkinPalette(const std::vector<Mat4>& globals, int skin, std::vector<Mat4>& palette) const;

    const Model* model() const { return model_; }

private:
    struct BoundChannel { int node; const AnimChannel* ch; };
    struct BoundClip {
        const AnimClip* clip = nullptr;
        bool loop = true;
        bool inPlace = true;
        int rootNode = -1;
        Vec3 rootStart;
        std::vector<BoundChannel> channels;
    };
    struct Layer { int clip = -1; float time = 0.0f; float speed = 1.0f; };

    void sampleInto(const BoundClip& bc, float time, Pose& out) const;
    void resetToBind(Pose& out) const;

    const Model* model_ = nullptr;
    std::vector<BoundClip> clips_;
    Layer current_, previous_;
    float fade_ = 0.0f, fadeDuration_ = 0.0f;
    Pose pose_, scratch_, frozen_;
    float frozenTime_ = 0.0f, frozenFade_ = 0.0f;
};
