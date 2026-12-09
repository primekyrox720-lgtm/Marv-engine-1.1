#include "ParkingMission.h"
#include <algorithm>
#include <cmath>

namespace {
const float kAlignTolerance = 0.21f;   // ~12 degres
const float kStopKmh = 1.5f;
const float kHoldSeconds = 1.5f;
const float kSuccessSeconds = 4.5f;
const float kFinishedSeconds = 7.0f;

Mat4 rigidYaw(Vec3 p, float yaw) { return Mat4::fromTRS(p, Quat::fromAxisAngle({0, 1, 0}, yaw), Vec3{1, 1, 1}); }
float wrapPi(float a) {
    while (a > kPi) a -= 2 * kPi;
    while (a < -kPi) a += 2 * kPi;
    return a;
}

MeshData flatQuad() {
    MeshData m;
    Vec3 n{0, 1, 0};
    m.vertices = {
        {{-0.5f, 0, -0.5f}, n, {0, 0}, {0, 0}},
        {{0.5f, 0, -0.5f}, n, {1, 0}, {1, 0}},
        {{0.5f, 0, 0.5f}, n, {1, 1}, {1, 1}},
        {{-0.5f, 0, 0.5f}, n, {0, 1}, {0, 1}},
    };
    m.indices = {0, 2, 1, 0, 3, 2};
    return m;
}

// Deux plans verticaux croises (colonne de lumiere), hauteur 0..1
MeshData crossedColumn() {
    MeshData m;
    const Vec3 dirs[2] = {{1, 0, 0}, {0, 0, 1}};
    for (int k = 0; k < 2; ++k) {
        Vec3 d = dirs[k] * 0.5f;
        Vec3 n = k == 0 ? Vec3{0, 0, 1} : Vec3{1, 0, 0};
        uint32_t b = static_cast<uint32_t>(m.vertices.size());
        m.vertices.push_back({Vec3{-d.x, 0, -d.z}, n, {0, 0}, {0, 0}});
        m.vertices.push_back({Vec3{d.x, 0, d.z}, n, {1, 0}, {1, 0}});
        m.vertices.push_back({Vec3{d.x, 1, d.z}, n, {1, 1}, {1, 1}});
        m.vertices.push_back({Vec3{-d.x, 1, -d.z}, n, {0, 1}, {0, 1}});
        m.indices.insert(m.indices.end(), {b, b + 1, b + 2, b, b + 2, b + 3});
    }
    return m;
}

void glowMaterial(VulkanEngine& e, const char* id, Vec3 color, float alpha, float glow) {
    PbrMaterialDesc d;
    d.baseColor = {color.x, color.y, color.z, alpha};
    d.emissive = color * glow;
    d.roughness = 0.6f;
    d.alphaBlend = true;
    d.doubleSided = true;
    e.registerPbrMaterial(id, d);
}

Vec4 rgba(float r, float g, float b, float a) { return Vec4{r, g, b, a}; }
}  // namespace

void ParkingMission::init(VulkanEngine& e) {
    e.registerMesh("mk_quad", flatQuad());
    e.registerMesh("mk_column", crossedColumn());
    glowMaterial(e, "mk_white", {1.0f, 1.0f, 1.0f}, 0.85f, 1.2f);
    glowMaterial(e, "mk_yellow", {1.0f, 0.78f, 0.1f}, 0.85f, 1.6f);
    glowMaterial(e, "mk_green", {0.15f, 1.0f, 0.35f}, 0.85f, 1.8f);
    glowMaterial(e, "mk_blue", {0.2f, 0.55f, 1.0f}, 0.85f, 1.8f);
    glowMaterial(e, "mk_fill_white", {1.0f, 1.0f, 1.0f}, 0.10f, 0.25f);
    glowMaterial(e, "mk_fill_yellow", {1.0f, 0.78f, 0.1f}, 0.16f, 0.4f);
    glowMaterial(e, "mk_fill_green", {0.15f, 1.0f, 0.35f}, 0.22f, 0.6f);
    glowMaterial(e, "mk_beam_green", {0.15f, 1.0f, 0.35f}, 0.22f, 2.2f);
    glowMaterial(e, "mk_beam_blue", {0.2f, 0.55f, 1.0f}, 0.22f, 2.2f);

    const float halfPi = 1.5708f;
    levels_.clear();
    // Les places sont sur le reseau de rues (world/city.txt) : ilots a hauteur de trottoir (y = 0,15),
    // chaussee a y = 0.
    // Niveau 1 : grande place libre dans le parking de l'ilot nord-est, pour prendre la voiture en main
    levels_.push_back({{24.0f, 0.15f, 34.0f}, 0.0f, 1.8f, 3.3f, 45.0f, true, {}});
    // Niveau 2 : bataille, entre deux voitures garees (parking de l'ilot nord-ouest)
    levels_.push_back({{-34.0f, 0.15f, 26.0f}, halfPi, 1.5f, 2.95f, 60.0f, true,
                       {{{-34.0f, 0.15f, 26.0f - 3.1f}, halfPi + 0.03f, false}, {{-34.0f, 0.15f, 26.0f + 3.1f}, halfPi - 0.02f, true}}});
    // Niveau 3 : vrai creneau le long du trottoir, dans la file de stationnement de la rue x = 64 (sens nord)
    levels_.push_back({{59.4f, 0.0f, -40.0f}, 0.0f, 1.35f, 3.4f, 75.0f, true,
                       {{{59.4f, 0.0f, -40.0f + 6.3f}, 0.02f, false}, {{59.4f, 0.0f, -40.0f - 6.3f}, -0.03f, true}}});
    phase_ = Phase::FindCar;
    level_ = 0;
    ready_ = true;
}

void ParkingMission::notifyImpact(float deltaV) {
    if (!ready_ || phase_ != Phase::Drive || impactCooldown_ > 0.0f || deltaV < 3.5f) return;
    ++impacts_;
    impactCooldown_ = 1.0f;
    impactFlash_ = 1.0f;
}

int ParkingMission::starsFor(float t, int impacts) const {
    float par = levels_[level_].parTime;
    int s = t <= par ? 3 : (t <= par * 1.6f ? 2 : 1);
    s -= impacts / 2;  // 1 etoile perdue tous les 2 chocs
    return std::max(1, s);
}

void ParkingMission::update(float dt, const Input& in) {
    if (!ready_ || levels_.empty()) return;
    impactCooldown_ = std::max(0.0f, impactCooldown_ - dt);
    impactFlash_ = std::max(0.0f, impactFlash_ - dt * 2.5f);
    carPos_ = in.carWorld.transformPoint(in.carCenterLocal);
    doorPos_ = in.carDoorWorld;
    const Level& L = levels_[level_];

    switch (phase_) {
    case Phase::FindCar:
    case Phase::Drive: {
        levelTime_ += dt;
        phase_ = in.playerDriving ? Phase::Drive : Phase::FindCar;
        Vec3 d = L.center - carPos_;
        d.y = 0;
        distance_ = length(d);
        if (phase_ == Phase::FindCar) { holdTime_ = 0; spotState_ = 0; break; }
        if (startDistance_ <= 1.0f) startDistance_ = std::max(distance_, 1.0f);

        // Les 4 coins de l'emprise de la voiture doivent etre dans la place
        Mat4 toSpot = Mat4::inverse(rigidYaw(L.center, L.yaw));
        const float sx[4] = {-1, 1, 1, -1}, sz[4] = {-1, -1, 1, 1};
        bool inside = true, touching = false;
        for (int i = 0; i < 4; ++i) {
            Vec3 c = in.carCenterLocal + Vec3{sx[i] * in.carHalfExtents.x * 0.92f, 0, sz[i] * in.carHalfExtents.z * 0.95f};
            Vec3 l = toSpot.transformPoint(in.carWorld.transformPoint(c));
            bool cin = std::fabs(l.x) <= L.halfWidth && std::fabs(l.z) <= L.halfLength;
            inside = inside && cin;
            touching = touching || (std::fabs(l.x) <= L.halfWidth + 1.0f && std::fabs(l.z) <= L.halfLength + 1.0f);
        }
        Vec3 f = in.carWorld.transformDir({0, 0, 1});
        float diff = std::fabs(wrapPi(std::atan2(f.x, f.z) - L.yaw));
        if (L.allowReverse) diff = std::min(diff, std::fabs(kPi - diff));
        bool aligned = diff < kAlignTolerance;

        spotState_ = (inside && aligned) ? 2 : (touching ? 1 : 0);
        if (spotState_ == 2 && in.carSpeedKmh < kStopKmh) holdTime_ += dt;
        else holdTime_ = std::max(0.0f, holdTime_ - dt * 2.0f);

        if (holdTime_ >= kHoldSeconds) {
            lastStars_ = starsFor(levelTime_, impacts_);
            totalStars_ += lastStars_;
            phase_ = Phase::Success;
            successTime_ = 0.0f;
        }
        break;
    }
    case Phase::Success:
        successTime_ += dt;
        if (successTime_ >= kSuccessSeconds) {
            if (level_ + 1 < static_cast<int>(levels_.size())) {
                ++level_;
                phase_ = in.playerDriving ? Phase::Drive : Phase::FindCar;
            } else {
                phase_ = Phase::Finished;
            }
            successTime_ = 0.0f;
            levelTime_ = 0.0f;
            holdTime_ = 0.0f;
            impacts_ = 0;
            spotState_ = 0;
            startDistance_ = 1.0f;
        }
        break;
    case Phase::Finished:
        successTime_ += dt;
        if (successTime_ >= kFinishedSeconds) {  // on recommence la serie
            level_ = 0;
            totalStars_ = 0;
            successTime_ = 0.0f;
            phase_ = in.playerDriving ? Phase::Drive : Phase::FindCar;
        }
        break;
    }
}

PointLight ParkingMission::beaconLight(float time) const {
    PointLight l;
    l.radius = 12.0f;
    l.intensity = 0.0f;
    if (!ready_ || phase_ == Phase::Finished) return l;
    float pulse = 0.75f + 0.25f * std::sin(time * 4.0f);
    if (phase_ == Phase::FindCar) {
        l.position = doorPos_ + Vec3{0, 1.6f, 0};
        l.color = {0.25f, 0.55f, 1.0f};
        l.intensity = 18.0f * pulse;
        l.radius = 6.0f;
    } else {
        l.position = levels_[level_].center + Vec3{0, 2.5f, 0};
        l.color = {0.2f, 1.0f, 0.4f};
        l.intensity = (phase_ == Phase::Success ? 60.0f : 30.0f) * pulse;
    }
    return l;
}

void ParkingMission::drawArrowTo(VulkanEngine& e, const Mat4& vp, Vec3 p, Vec4 color, float time) const {
    const float W = static_cast<float>(e.width()), H = static_cast<float>(e.height());
    const float* m = vp.m;
    float cx = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12];
    float cy = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13];
    float cw = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
    bool behind = cw <= 0.01f;
    float nx = cx / std::max(std::fabs(cw), 0.01f), ny = cy / std::max(std::fabs(cw), 0.01f);
    if (behind) { nx = -nx; ny = -ny; if (std::fabs(nx) < 1e-3f && std::fabs(ny) < 1e-3f) ny = 1.0f; }
    float pulse = 0.5f + 0.5f * std::sin(time * 6.0f);
    const float r = H * 0.028f;
    bool onScreen = !behind && std::fabs(nx) < 0.92f && std::fabs(ny) < 0.88f;
    if (onScreen) {
        // Repere au-dessus de la cible
        float sx = (nx * 0.5f + 0.5f) * W, sy = (ny * 0.5f + 0.5f) * H;
        UIShape ring; ring.cx = sx; ring.cy = sy; ring.radius = r * (1.2f + 0.3f * pulse); ring.ring = 0.18f; ring.color = color;
        e.drawUI(ring);
        UIShape dot; dot.cx = sx; dot.cy = sy; dot.radius = r * 0.45f; dot.color = color;
        e.drawUI(dot);
        return;
    }
    // Fleche au bord de l'ecran : 3 disques alignes vers la cible
    float len = std::sqrt(nx * nx + ny * ny);
    float dx = nx / len, dy = ny / len;
    float scale = std::min(0.88f / std::max(std::fabs(dx), 1e-3f), 0.82f / std::max(std::fabs(dy), 1e-3f));
    float ex = (dx * scale * 0.5f + 0.5f) * W, ey = (dy * scale * 0.5f + 0.5f) * H;
    for (int i = 0; i < 3; ++i) {
        UIShape s;
        s.cx = ex - dx * r * 1.6f * i;
        s.cy = ey - dy * r * 1.6f * i;
        s.radius = r * (1.0f - 0.25f * i) * (0.9f + 0.15f * pulse);
        s.color = color;
        s.color.w *= 1.0f - 0.25f * i;
        e.drawUI(s);
    }
}

void ParkingMission::render(VulkanEngine& e, Vec3 camPos, Vec3 camTarget, float fovDeg, float time) const {
    if (!ready_ || levels_.empty()) return;
    const float W = static_cast<float>(e.width()), H = static_cast<float>(e.height());
    const Level& L = levels_[level_];
    const float pulse = 0.5f + 0.5f * std::sin(time * 3.0f);

    // --- Marqueurs 3D ---
    if (phase_ != Phase::Finished) {
        const char* line = spotState_ == 2 || phase_ == Phase::Success ? "mk_green" : (spotState_ == 1 ? "mk_yellow" : "mk_white");
        const char* fill = spotState_ == 2 || phase_ == Phase::Success ? "mk_fill_green" : (spotState_ == 1 ? "mk_fill_yellow" : "mk_fill_white");
        Mat4 spot = rigidYaw(L.center, L.yaw);
        const float t = 0.14f;  // epaisseur des lignes
        auto quad = [&](const char* mat, Vec3 c, Vec3 s, float y) {
            e.drawMesh("mk_quad", mat, spot * Mat4::fromTRS(Vec3{c.x, y, c.z}, Quat::identity(), s));
        };
        quad(line, {-L.halfWidth, 0, 0}, {t, 1, L.halfLength * 2 + t}, 0.03f);
        quad(line, {L.halfWidth, 0, 0}, {t, 1, L.halfLength * 2 + t}, 0.03f);
        quad(line, {0, 0, -L.halfLength}, {L.halfWidth * 2 + t, 1, t}, 0.03f);
        quad(line, {0, 0, L.halfLength}, {L.halfWidth * 2 + t, 1, t}, 0.03f);
        quad(fill, {0, 0, 0}, {L.halfWidth * 2, 1, L.halfLength * 2}, 0.02f);
        if (phase_ != Phase::FindCar) {
            float h = phase_ == Phase::Success ? 40.0f : 28.0f;
            float w = (phase_ == Phase::Success ? 2.4f : 1.1f) * (0.85f + 0.3f * pulse);
            e.drawMesh("mk_column", "mk_beam_green", Mat4::fromTRS(L.center, Quat::fromAxisAngle({0, 1, 0}, time * 0.6f), Vec3{w, h, w}));
        }
    }
    if (phase_ == Phase::FindCar) {
        // Losange tournant devant la portiere conducteur + colonne bleue
        Vec3 p = doorPos_ + Vec3{0, 0.04f, 0};
        float s = 0.9f + 0.2f * pulse;
        e.drawMesh("mk_quad", "mk_blue", Mat4::fromTRS(p, Quat::fromAxisAngle({0, 1, 0}, time * 1.5f), Vec3{s, 1, s}));
        e.drawMesh("mk_column", "mk_beam_blue", Mat4::fromTRS(doorPos_, Quat::fromAxisAngle({0, 1, 0}, time), Vec3{0.5f, 3.5f, 0.5f}));
    }

    // --- Interface ---
    Mat4 vp = Mat4::perspectiveVulkan(fovDeg * kPi / 180.0f, W / H, 0.1f, 600.0f) * Mat4::lookAt(camPos, camTarget, {0, 1, 0});

    if (phase_ == Phase::FindCar) drawArrowTo(e, vp, doorPos_ + Vec3{0, 2.2f, 0}, rgba(0.3f, 0.6f, 1.0f, 0.9f), time);
    if (phase_ == Phase::Drive) drawArrowTo(e, vp, L.center + Vec3{0, 3.0f, 0}, rgba(0.2f, 1.0f, 0.4f, 0.9f), time);

    // Niveaux (haut gauche) : vert = reussi, blanc pulse = en cours, gris = a venir
    for (int i = 0; i < static_cast<int>(levels_.size()); ++i) {
        UIShape d; d.cx = W * 0.04f + i * H * 0.055f; d.cy = H * 0.06f; d.radius = H * 0.018f;
        bool done = i < level_ || (i == level_ && (phase_ == Phase::Success || phase_ == Phase::Finished));
        d.color = done ? rgba(0.2f, 1.0f, 0.4f, 0.9f) : (i == level_ ? rgba(1, 1, 1, 0.55f + 0.4f * pulse) : rgba(0.5f, 0.5f, 0.5f, 0.5f));
        e.drawUI(d);
    }

    if (phase_ == Phase::FindCar || phase_ == Phase::Drive) {
        // Chrono (haut droite) : la barre se vide jusqu'a 2x le temps de reference, vert -> jaune -> rouge
        float k = clampf(1.0f - levelTime_ / (L.parTime * 1.6f), 0.0f, 1.0f);
        float maxW = W * 0.16f, w = maxW * k;
        float x0 = W - W * 0.03f - maxW, y = H * 0.06f, hh = H * 0.011f;
        UIShape bg; bg.rect = true; bg.cx = x0 + maxW * 0.5f; bg.cy = y; bg.radius = maxW * 0.5f + 3; bg.ring = hh + 3; bg.color = rgba(0, 0, 0, 0.35f);
        e.drawUI(bg);
        if (w > 1.0f) {
            UIShape bar; bar.rect = true; bar.cx = x0 + w * 0.5f; bar.cy = y; bar.radius = w * 0.5f; bar.ring = hh;
            bar.color = levelTime_ <= L.parTime ? rgba(0.2f, 0.95f, 0.4f, 0.85f) : rgba(1.0f, 0.55f, 0.1f, 0.85f);
            e.drawUI(bar);
        }
        // Chocs : petits points rouges sous le chrono
        for (int i = 0; i < std::min(impacts_, 8); ++i) {
            UIShape c; c.cx = W - W * 0.03f - i * H * 0.03f; c.cy = H * 0.1f; c.radius = H * 0.009f; c.color = rgba(1.0f, 0.2f, 0.15f, 0.9f);
            e.drawUI(c);
        }
    }

    if (phase_ == Phase::Drive) {
        // Distance restante (sous le compteur de vitesse)
        float k = clampf(1.0f - distance_ / std::max(startDistance_, 1.0f), 0.0f, 1.0f);
        float maxW = W * 0.25f, hh = H * 0.006f, y = H * 0.095f;
        UIShape bg; bg.rect = true; bg.cx = W * 0.5f; bg.cy = y; bg.radius = maxW * 0.5f + 3; bg.ring = hh + 3; bg.color = rgba(0, 0, 0, 0.3f);
        e.drawUI(bg);
        if (k * maxW > 1.0f) {
            UIShape bar; bar.rect = true; bar.cx = W * 0.5f - maxW * 0.5f + k * maxW * 0.5f; bar.cy = y; bar.radius = k * maxW * 0.5f; bar.ring = hh;
            bar.color = rgba(0.3f, 0.8f, 1.0f, 0.8f);
            e.drawUI(bar);
        }
        // Jauge de stationnement (bien gare, a l'arret)
        if (holdTime_ > 0.0f) {
            float g = clampf(holdTime_ / kHoldSeconds, 0.0f, 1.0f);
            float gw = W * 0.2f;
            UIShape gb; gb.rect = true; gb.cx = W * 0.5f; gb.cy = H * 0.2f; gb.radius = gw * 0.5f + 4; gb.ring = H * 0.018f + 4; gb.color = rgba(0, 0, 0, 0.4f);
            e.drawUI(gb);
            UIShape gf; gf.rect = true; gf.cx = W * 0.5f - gw * 0.5f + g * gw * 0.5f; gf.cy = H * 0.2f; gf.radius = g * gw * 0.5f; gf.ring = H * 0.018f;
            gf.color = rgba(0.2f, 1.0f, 0.4f, 0.9f);
            e.drawUI(gf);
        }
    }

    if (impactFlash_ > 0.0f) {
        UIShape f; f.rect = true; f.cx = W * 0.5f; f.cy = H * 0.5f; f.radius = W * 0.5f; f.ring = H * 0.5f;
        f.color = rgba(1.0f, 0.1f, 0.05f, 0.22f * impactFlash_);
        e.drawUI(f);
    }

    // Victoire : etoiles qui apparaissent une par une
    if (phase_ == Phase::Success || phase_ == Phase::Finished) {
        int stars = phase_ == Phase::Success ? lastStars_ : totalStars_;
        int slots = phase_ == Phase::Success ? 3 : 3 * static_cast<int>(levels_.size());
        UIShape dim; dim.rect = true; dim.cx = W * 0.5f; dim.cy = H * 0.5f; dim.radius = W * 0.5f; dim.ring = H * 0.5f;
        dim.color = rgba(0, 0, 0, 0.3f * clampf(successTime_ * 3.0f, 0.0f, 1.0f));
        e.drawUI(dim);
        float r = phase_ == Phase::Success ? H * 0.06f : H * 0.03f;
        float gap = r * 2.6f;
        for (int i = 0; i < slots; ++i) {
            float appear = clampf((successTime_ - 0.3f - i * (phase_ == Phase::Success ? 0.35f : 0.12f)) * 4.0f, 0.0f, 1.0f);
            if (appear <= 0.0f) continue;
            float pop = appear < 1.0f ? appear * 1.25f : 1.0f;
            UIShape s;
            s.cx = W * 0.5f + (i - (slots - 1) * 0.5f) * gap;
            s.cy = H * 0.38f;
            s.radius = r * pop;
            s.color = i < stars ? rgba(1.0f, 0.8f, 0.15f, 0.95f) : rgba(0.4f, 0.4f, 0.4f, 0.7f);
            e.drawUI(s);
            UIShape ring = s; ring.ring = 0.14f; ring.color = rgba(1, 1, 1, 0.8f);
            e.drawUI(ring);
        }
    }
}
