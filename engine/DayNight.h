#pragma once
// Cycle jour/nuit : position du soleil et de la lune, couleurs du ciel, de l'ambiance et du brouillard.
// heures : 0..24 (6h = lever, 12h = zenith, 18h = coucher). Par defaut le jeu avance comme GTA 4 :
// 2 secondes reelles = 1 minute de jeu, soit une journee complete en 48 minutes.
#include "WorldData.h"
#include <cmath>

namespace daynight {

inline float smooth01(float e0, float e1, float x) {
    float t = clampf((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline LightingState compute(float hours) {
    const float a = (hours - 6.0f) / 12.0f * kPi;
    const float e = std::sin(a);  // elevation du soleil (-1..1)
    const Vec3 toSun = normalize(Vec3{std::cos(a), e, 0.35f});
    const Vec3 toMoon = normalize(Vec3{-std::cos(a), -e, 0.35f});

    const float day = smooth01(-0.3f, 0.25f, e);
    const float golden = smooth01(-0.25f, 0.03f, e) * (1.0f - smooth01(0.1f, 0.35f, e));
    const float night = 1.0f - smooth01(-0.3f, 0.0f, e);

    LightingState s;
    s.night = night;
    const Vec3 sunNoon{3.2f, 3.0f, 2.7f}, sunLow{3.0f, 1.5f, 0.7f};
    const Vec3 sunCol = lerp(sunLow, sunNoon, smooth01(0.05f, 0.4f, e)) * smooth01(-0.03f, 0.1f, e);
    if (e > -0.03f) {
        s.sunDirection = -toSun;
        s.sunColor = sunCol;
        s.shadowStrength = smooth01(-0.03f, 0.12f, e);
    } else {
        s.sunDirection = -toMoon;  // la lune prend le relais
        s.sunColor = Vec3{0.18f, 0.24f, 0.38f} * night;
        s.shadowStrength = 0.55f * night;
    }

    Vec3 sky = lerp(Vec3{0.04f, 0.06f, 0.11f}, Vec3{0.55f, 0.65f, 0.8f}, day);
    sky = lerp(sky, Vec3{0.6f, 0.45f, 0.45f}, golden * 0.5f);
    s.skyAmbient = sky;
    s.groundAmbient = lerp(Vec3{0.02f, 0.02f, 0.03f}, Vec3{0.35f, 0.3f, 0.25f}, day);

    Vec3 fog = lerp(Vec3{0.02f, 0.03f, 0.07f}, Vec3{0.58f, 0.75f, 0.89f}, day);
    fog = lerp(fog, Vec3{0.95f, 0.55f, 0.35f}, golden * 0.7f);
    s.skyFogColor = {fog.x, fog.y, fog.z, 0.0042f + night * 0.002f};
    return s;
}

}  // namespace daynight
