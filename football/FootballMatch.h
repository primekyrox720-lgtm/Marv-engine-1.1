#pragma once

#include "../engine/MathLib.h"

namespace football {

struct MatchInput {
    Vec3 move{0.0f, 0.0f, 0.0f}; // direction monde, x/z
    bool sprint = false;
    bool kick = false;
};

struct MatchTuning {
    float playerSpeed = 4.8f;
    float sprintSpeed = 6.8f;
    float defenderSpeed = 4.4f;
    float ballFollowDistance = 0.78f;
    float ballFollowHeight = 0.12f;
    float ballFriction = 1.7f;
    float kickImpulse = 8.5f;
    float interceptionRadius = 1.15f;
};

struct MatchState {
    Vec3 playerPosition{0.0f, 0.0f, -12.0f};
    Vec3 playerVelocity{};
    float playerYaw = 0.0f;

    Vec3 defenderPosition{0.0f, 0.0f, 8.0f};
    Vec3 defenderVelocity{};
    float defenderYaw = 3.14159265f;

    Vec3 ballPosition{0.0f, 0.12f, -11.2f};
    Vec3 ballVelocity{};
    bool ballControlled = true;
    float kickCooldown = 0.0f;
    float interceptionCooldown = 0.0f;
};

class FootballMatch {
public:
    void reset();
    void update(float dt, const MatchInput& input);
    const MatchState& state() const { return state_; }
    const MatchTuning& tuning() const { return tuning_; }

private:
    void updatePlayer(float dt, const MatchInput& input);
    void updateDefender(float dt);
    void updateBall(float dt, const MatchInput& input);
    void tryIntercept();

    MatchState state_;
    MatchTuning tuning_;
};

} // namespace football
