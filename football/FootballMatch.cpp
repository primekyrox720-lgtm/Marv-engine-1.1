#include "FootballMatch.h"

#include <algorithm>
#include <cmath>

namespace football {
namespace {
constexpr float kPi = 3.14159265358979323846f;

float clamp(float v, float lo, float hi) {
    return std::max(lo, std::min(hi, v));
}
float lengthXZ(Vec3 v) {
    return std::sqrt(v.x * v.x + v.z * v.z);
}
Vec3 normalizedXZ(Vec3 v) {
    const float len = lengthXZ(v);
    return len > 0.0001f ? Vec3{v.x / len, 0.0f, v.z / len} : Vec3{};
}
float approachAngle(float current, float target, float maxStep) {
    float delta = std::fmod(target - current + 3.0f * kPi, 2.0f * kPi) - kPi;
    return current + clamp(delta, -maxStep, maxStep);
}
float yawFromDirection(Vec3 d) {
    return std::atan2(d.x, d.z);
}
} // namespace

void FootballMatch::reset() {
    state_ = MatchState{};
}

void FootballMatch::update(float dt, const MatchInput& input) {
    dt = clamp(dt, 0.0f, 1.0f / 20.0f);
    if (dt <= 0.0f) return;

    state_.kickCooldown = std::max(0.0f, state_.kickCooldown - dt);
    state_.interceptionCooldown = std::max(0.0f, state_.interceptionCooldown - dt);

    updatePlayer(dt, input);
    updateDefender(dt);
    updateBall(dt, input);
    tryIntercept();
}

void FootballMatch::updatePlayer(float dt, const MatchInput& input) {
    Vec3 move = normalizedXZ(input.move);
    const float speed = input.sprint ? tuning_.sprintSpeed : tuning_.playerSpeed;
    const Vec3 desired = move * speed;
    const float response = 1.0f - std::exp(-9.0f * dt);
    state_.playerVelocity.x += (desired.x - state_.playerVelocity.x) * response;
    state_.playerVelocity.z += (desired.z - state_.playerVelocity.z) * response;
    state_.playerPosition += state_.playerVelocity * dt;

    // Limites du terrain : 105 x 68 metres.
    state_.playerPosition.x = clamp(state_.playerPosition.x, -32.5f, 32.5f);
    state_.playerPosition.z = clamp(state_.playerPosition.z, -51.5f, 51.5f);

    if (lengthXZ(move) > 0.05f)
        state_.playerYaw = approachAngle(state_.playerYaw, yawFromDirection(move), 9.0f * dt);
}

void FootballMatch::updateDefender(float dt) {
    // Le defenseur cherche a rester entre le porteur et son but (situe en +Z),
    // tout en reduisant progressivement la distance pour provoquer l'interception.
    Vec3 toPlayer = state_.playerPosition - state_.defenderPosition;
    Vec3 towardPlayer = normalizedXZ(toPlayer);
    Vec3 goalSide{0.0f, 0.0f, 1.0f};
    Vec3 target = state_.playerPosition + goalSide * 2.2f;

    // Si le ballon est libre, le defenseur priorise le ballon plutot que le joueur.
    if (!state_.ballControlled) {
        Vec3 toBall = state_.ballPosition - state_.defenderPosition;
        if (lengthXZ(toBall) < 7.0f) target = state_.ballPosition;
    }

    Vec3 chase = normalizedXZ(target - state_.defenderPosition);
    const float distance = lengthXZ(toPlayer);
    float desiredSpeed = tuning_.defenderSpeed;
    if (distance < 1.35f) desiredSpeed *= 0.35f; // temporise pour ne pas traverser le porteur
    Vec3 desired = chase * desiredSpeed;

    const float response = 1.0f - std::exp(-5.5f * dt);
    state_.defenderVelocity.x += (desired.x - state_.defenderVelocity.x) * response;
    state_.defenderVelocity.z += (desired.z - state_.defenderVelocity.z) * response;
    state_.defenderPosition += state_.defenderVelocity * dt;
    state_.defenderPosition.x = clamp(state_.defenderPosition.x, -32.5f, 32.5f);
    state_.defenderPosition.z = clamp(state_.defenderPosition.z, -51.5f, 51.5f);

    Vec3 facing = normalizedXZ(state_.playerPosition - state_.defenderPosition);
    if (lengthXZ(facing) > 0.05f)
        state_.defenderYaw = approachAngle(state_.defenderYaw, yawFromDirection(facing), 7.0f * dt);
}

void FootballMatch::updateBall(float dt, const MatchInput& input) {
    Vec3 forward{std::sin(state_.playerYaw), 0.0f, std::cos(state_.playerYaw)};

    if (state_.ballControlled) {
        const float speed = lengthXZ(state_.playerVelocity);
        const float lead = tuning_.ballFollowDistance + std::min(0.28f, speed * 0.035f);
        Vec3 target = state_.playerPosition + forward * lead;
        target.y = tuning_.ballFollowHeight;
        const float response = 1.0f - std::exp(-16.0f * dt);
        state_.ballPosition += (target - state_.ballPosition) * response;

        if (input.kick && state_.kickCooldown <= 0.0f) {
            state_.ballControlled = false;
            state_.ballVelocity = forward * tuning_.kickImpulse + state_.playerVelocity * 0.25f;
            state_.ballVelocity.y = 2.1f;
            state_.kickCooldown = 0.45f;
        }
        return;
    }

    state_.ballPosition += state_.ballVelocity * dt;
    state_.ballVelocity.y -= 9.81f * dt;
    if (state_.ballPosition.y < 0.12f) {
        state_.ballPosition.y = 0.12f;
        if (state_.ballVelocity.y < 0.0f) state_.ballVelocity.y *= -0.34f;
        state_.ballVelocity.x *= std::exp(-tuning_.ballFriction * dt);
        state_.ballVelocity.z *= std::exp(-tuning_.ballFriction * dt);
        if (std::abs(state_.ballVelocity.y) < 0.35f) state_.ballVelocity.y = 0.0f;
    }

    // Recuperation simple si le ballon revient a portee du joueur.
    if (lengthXZ(state_.ballPosition - state_.playerPosition) < 1.0f &&
        lengthXZ(state_.ballVelocity) < 2.2f) {
        state_.ballControlled = true;
        state_.ballVelocity = {};
    }
}

void FootballMatch::tryIntercept() {
    if (state_.interceptionCooldown > 0.0f) return;
    const float distance = lengthXZ(state_.ballPosition - state_.defenderPosition);
    if (distance <= tuning_.interceptionRadius) {
        state_.ballControlled = false;
        Vec3 clear = normalizedXZ(state_.ballPosition - state_.playerPosition);
        state_.ballVelocity = clear * 3.8f;
        state_.ballVelocity.y = 0.6f;
        state_.interceptionCooldown = 1.0f;
    }
}

} // namespace football
