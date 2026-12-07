#include "Animator.h"

void Animator::bind(const Model* model) {
    model_ = model;
    clips_.clear();
    current_ = previous_ = Layer{};
    pose_.resize(model->nodes.size());
    scratch_.resize(model->nodes.size());
    resetToBind(pose_);
}

void Animator::resetToBind(Pose& out) const {
    for (size_t i = 0; i < model_->nodes.size(); ++i) {
        out.t[i] = model_->nodes[i].translation;
        out.r[i] = model_->nodes[i].rotation;
        out.s[i] = model_->nodes[i].scale;
    }
}

int Animator::addClip(const AnimClip* clip, bool loop, bool inPlace) {
    BoundClip bc;
    bc.clip = clip;
    bc.loop = loop;
    bc.inPlace = inPlace;
    for (const auto& ch : clip->channels) {
        int node = model_->findNode(ch.nodeName);
        if (node < 0) continue;
        // Reciblage : on applique les rotations a tous les os, mais les translations
        // seulement a la racine du bassin pour ne pas deformer les proportions de l'avatar.
        if (ch.path == AnimPath::Translation &&
            ch.nodeName.find("Pelvis") == std::string::npos && ch.nodeName != "Bip01") continue;
        if (ch.path == AnimPath::Scale) continue;
        bc.channels.push_back({node, &ch});
        if (ch.path == AnimPath::Translation && bc.rootNode < 0 &&
            (ch.nodeName == "Bip01" || ch.nodeName.find("Pelvis") != std::string::npos)) {
            bc.rootNode = node;
            if (ch.values.size() >= 3) bc.rootStart = {ch.values[0], ch.values[1], ch.values[2]};
        }
    }
    clips_.push_back(std::move(bc));
    return static_cast<int>(clips_.size()) - 1;
}

void Animator::play(int clipIndex, float fadeSeconds, float speed, bool restart) {
    if (clipIndex < 0 || clipIndex >= static_cast<int>(clips_.size())) return;
    if (clipIndex == current_.clip && !restart) { current_.speed = speed; return; }
    previous_ = current_;
    current_ = Layer{clipIndex, 0.0f, speed};
    fadeDuration_ = previous_.clip >= 0 ? fadeSeconds : 0.0f;
    fade_ = 0.0f;
}

float Animator::normalizedTime() const {
    if (current_.clip < 0) return 0.0f;
    float d = clips_[current_.clip].clip->duration;
    return d > 0 ? clampf(current_.time / d, 0.0f, 1.0f) : 1.0f;
}

bool Animator::finished() const {
    if (current_.clip < 0) return true;
    const BoundClip& bc = clips_[current_.clip];
    return !bc.loop && current_.time >= bc.clip->duration;
}

static void advance(float& time, float dt, float duration, bool loop) {
    time += dt;
    if (duration <= 0.0f) { time = 0.0f; return; }
    if (loop) time = std::fmod(time, duration);
    else time = std::min(time, duration);
}

static size_t findKey(const std::vector<float>& times, float t) {
    if (times.size() < 2 || t <= times.front()) return 0;
    if (t >= times.back()) return times.size() - 2;
    size_t lo = 0, hi = times.size() - 1;
    while (hi - lo > 1) {
        size_t mid = (lo + hi) / 2;
        if (times[mid] <= t) lo = mid; else hi = mid;
    }
    return lo;
}

void Animator::sampleInto(const BoundClip& bc, float time, Pose& out) const {
    for (const auto& b : bc.channels) {
        const AnimChannel& ch = *b.ch;
        if (ch.times.empty()) continue;
        size_t k = findKey(ch.times, time);
        size_t k1 = std::min(k + 1, ch.times.size() - 1);
        float t0 = ch.times[k], t1 = ch.times[k1];
        float f = (t1 > t0 && !ch.step) ? clampf((time - t0) / (t1 - t0), 0.0f, 1.0f) : 0.0f;
        if (ch.path == AnimPath::Rotation) {
            const float* a = &ch.values[k * 4];
            const float* c = &ch.values[k1 * 4];
            out.r[b.node] = slerp(normalize(Quat{a[0], a[1], a[2], a[3]}), normalize(Quat{c[0], c[1], c[2], c[3]}), f);
        } else if (ch.path == AnimPath::Translation) {
            const float* a = &ch.values[k * 3];
            const float* c = &ch.values[k1 * 3];
            Vec3 v = lerp(Vec3{a[0], a[1], a[2]}, Vec3{c[0], c[1], c[2]}, f);
            if (bc.inPlace && b.node == bc.rootNode) {
                // Supprime le deplacement au sol (axes horizontaux du rig 3ds Max : X et Y ou X et Z)
                Vec3 bind = model_->nodes[b.node].translation;
                v.x = bind.x;
                // Le vertical est l'axe dont la valeur de repos est la plus grande
                if (std::fabs(bind.y) >= std::fabs(bind.z)) v.z = bind.z; else v.y = bind.y;
            }
            out.t[b.node] = v;
        }
    }
}

void Animator::samplePose(int clipIndex, float time, Pose& out) const {
    out.resize(model_->nodes.size());
    resetToBind(out);
    if (clipIndex >= 0 && clipIndex < static_cast<int>(clips_.size())) sampleInto(clips_[clipIndex], time, out);
}

void Animator::update(float dt) {
    if (!model_) return;
    if (current_.clip >= 0) {
        const BoundClip& bc = clips_[current_.clip];
        advance(current_.time, dt * current_.speed, bc.clip->duration, bc.loop);
    }
    if (previous_.clip >= 0) {
        const BoundClip& bp = clips_[previous_.clip];
        advance(previous_.time, dt * previous_.speed, bp.clip->duration, bp.loop);
    }
    fade_ += dt;

    resetToBind(pose_);
    if (current_.clip >= 0) sampleInto(clips_[current_.clip], current_.time, pose_);

    if (previous_.clip >= 0 && fade_ < fadeDuration_) {
        resetToBind(scratch_);
        sampleInto(clips_[previous_.clip], previous_.time, scratch_);
        float w = clampf(fade_ / fadeDuration_, 0.0f, 1.0f);
        w = w * w * (3.0f - 2.0f * w);
        for (size_t i = 0; i < pose_.r.size(); ++i) {
            pose_.r[i] = slerp(scratch_.r[i], pose_.r[i], w);
            pose_.t[i] = lerp(scratch_.t[i], pose_.t[i], w);
        }
    } else {
        previous_.clip = -1;
    }

    if (frozenFade_ > 0.0f) {
        frozenTime_ += dt;
        float w = clampf(frozenTime_ / frozenFade_, 0.0f, 1.0f);
        w = w * w * (3.0f - 2.0f * w);
        for (size_t i = 0; i < pose_.r.size() && i < frozen_.r.size(); ++i) {
            pose_.r[i] = slerp(frozen_.r[i], pose_.r[i], w);
            pose_.t[i] = lerp(frozen_.t[i], pose_.t[i], w);
        }
        if (frozenTime_ >= frozenFade_) frozenFade_ = 0.0f;
    }
}

void Animator::blendFromPose(const Pose& pose, float fadeSeconds) {
    frozen_ = pose;
    frozenTime_ = 0.0f;
    frozenFade_ = std::max(0.001f, fadeSeconds);
}

void Animator::poseFromGlobals(const std::vector<Mat4>& globals, Pose& out) const {
    out.resize(model_->nodes.size());
    for (size_t n = 0; n < model_->nodes.size(); ++n) {
        int p = model_->nodes[n].parent;
        Mat4 local = p >= 0 ? Mat4::inverse(globals[p]) * globals[n] : globals[n];
        local.decompose(out.t[n], out.r[n], out.s[n]);
    }
}

void Animator::computeGlobals(const Pose& pose, std::vector<Mat4>& globals) const {
    globals.assign(model_->nodes.size(), Mat4::identity());
    std::vector<std::pair<int, Mat4>> work;
    for (int r : model_->roots) work.push_back({r, Mat4::identity()});
    while (!work.empty()) {
        auto [n, parent] = work.back();
        work.pop_back();
        globals[n] = parent * Mat4::fromTRS(pose.t[n], pose.r[n], pose.s[n]);
        for (int c : model_->nodes[n].children) work.push_back({c, globals[n]});
    }
}

void Animator::computeSkinPalette(const std::vector<Mat4>& globals, int skin, std::vector<Mat4>& palette) const {
    const SkinDesc& sd = model_->skins[skin];
    palette.resize(sd.joints.size());
    for (size_t j = 0; j < sd.joints.size(); ++j) palette[j] = globals[sd.joints[j]] * sd.inverseBind[j];
}
