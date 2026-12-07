#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE
#include <miniaudio.h>

#include "Audio.h"
#include <android/log.h>
#include <array>
#include <cmath>
#include <cstdint>
#include <mutex>

namespace {
constexpr float kTwoPi = 6.28318530718f;
constexpr int kVoices = 16;

struct Rng {
    uint32_t s = 22222;
    float next() { s = s * 1664525u + 1013904223u; return ((s >> 9) * (1.0f / 8388608.0f)) * 2.0f - 1.0f; }
};

// Voix d'effet : bruit filtre + oscillateur avec enveloppe exponentielle
struct Voice {
    bool active = false;
    float t = 0, duration = 0;
    float freq = 0, freqEnd = 0, phase = 0;
    float toneAmp = 0, noiseAmp = 0, decay = 10;
    float lp = 0, lpCoef = 0.2f;
    float delay = 0;        // demarrage differe (s)
};
}  // namespace

struct Audio::State {
    ma_device device{};
    bool deviceReady = false;
    float sampleRate = 48000.0f;

    std::atomic<float> rpm{900.0f}, throttle{0.0f}, skid{0.0f};
    std::atomic<bool> engineOn{false};

    std::mutex mtx;
    std::array<Voice, kVoices> voices;
    Rng rng;
    // etat moteur
    float enginePhase = 0, smoothRpm = 900, smoothThrottle = 0, engineGain = 0;
    float engNoiseLp = 0, skidLp = 0, skidLp2 = 0, smoothSkid = 0;

    void trigger(const Voice& v) {
        std::lock_guard<std::mutex> lock(mtx);
        for (auto& slot : voices) {
            if (!slot.active) { slot = v; slot.active = true; return; }
        }
        voices[0] = v;
        voices[0].active = true;
    }

    void render(float* out, uint32_t frames) {
        const float dt = 1.0f / sampleRate;
        float targetRpm = rpm.load(), targetThr = throttle.load(), targetSkid = skid.load();
        float targetGain = engineOn.load() ? 1.0f : 0.0f;
        std::lock_guard<std::mutex> lock(mtx);
        for (uint32_t i = 0; i < frames; ++i) {
            smoothRpm += (targetRpm - smoothRpm) * 0.0008f;
            smoothThrottle += (targetThr - smoothThrottle) * 0.0015f;
            engineGain += (targetGain - engineGain) * 0.0004f;
            smoothSkid += (targetSkid - smoothSkid) * 0.002f;

            float s = 0.0f;
            // Moteur 4 cylindres : frequence d'allumage = rpm/60 * 2
            if (engineGain > 0.001f) {
                float fire = smoothRpm / 60.0f * 2.0f;
                enginePhase += fire * dt;
                if (enginePhase > 1.0f) enginePhase -= 1.0f;
                float p = enginePhase * kTwoPi;
                float pulse = std::sin(p) + 0.5f * std::sin(2 * p + 0.3f) + 0.3f * std::sin(3 * p + 1.1f) + 0.2f * std::sin(0.5f * p);
                float n = rng.next();
                engNoiseLp += (n - engNoiseLp) * 0.08f;
                float load = 0.35f + 0.65f * smoothThrottle;
                s += engineGain * (pulse * 0.16f * load + engNoiseLp * 0.12f * load * (0.5f + 0.5f * std::sin(p)));
            }
            // Crissement de pneus : bruit passe-bande
            if (smoothSkid > 0.01f) {
                float n = rng.next();
                skidLp += (n - skidLp) * 0.35f;
                skidLp2 += (skidLp - skidLp2) * 0.05f;
                s += (skidLp - skidLp2) * smoothSkid * 0.5f;
            }
            // Effets
            for (auto& v : voices) {
                if (!v.active) continue;
                if (v.delay > 0) { v.delay -= dt; continue; }
                float k = v.t / v.duration;
                float env = std::exp(-v.decay * v.t);
                float f = v.freq + (v.freqEnd - v.freq) * k;
                v.phase += f * dt;
                float tone = std::sin(v.phase * kTwoPi);
                float n = rng.next();
                v.lp += (n - v.lp) * v.lpCoef;
                s += env * (tone * v.toneAmp + v.lp * v.noiseAmp);
                v.t += dt;
                if (v.t >= v.duration) v.active = false;
            }
            s = std::tanh(s * 1.4f) * 0.8f;
            out[i * 2] = s;
            out[i * 2 + 1] = s;
        }
    }
};

static void dataCallback(ma_device* device, void* output, const void*, ma_uint32 frames) {
    static_cast<Audio::State*>(device->pUserData)->render(static_cast<float*>(output), frames);
}

Audio::Audio() : state_(std::make_unique<State>()) {}
Audio::~Audio() { shutdown(); }

bool Audio::init() {
    ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
    cfg.playback.format = ma_format_f32;
    cfg.playback.channels = 2;
    cfg.sampleRate = 48000;
    cfg.dataCallback = dataCallback;
    cfg.pUserData = state_.get();
    cfg.performanceProfile = ma_performance_profile_low_latency;
    if (ma_device_init(nullptr, &cfg, &state_->device) != MA_SUCCESS) {
        __android_log_print(ANDROID_LOG_ERROR, "Audio", "Impossible d'ouvrir la sortie audio");
        return false;
    }
    state_->sampleRate = static_cast<float>(state_->device.sampleRate);
    if (ma_device_start(&state_->device) != MA_SUCCESS) {
        ma_device_uninit(&state_->device);
        return false;
    }
    state_->deviceReady = true;
    return true;
}

void Audio::shutdown() {
    if (state_ && state_->deviceReady) {
        ma_device_uninit(&state_->device);
        state_->deviceReady = false;
    }
}

void Audio::setEngine(float rpm, float throttle, bool running) {
    state_->rpm = rpm;
    state_->throttle = throttle;
    state_->engineOn = running;
}
void Audio::setTireSkid(float amount) { state_->skid = amount; }

void Audio::doorOpen() {
    // declic de la serrure + leger grincement
    Voice click; click.duration = 0.06f; click.noiseAmp = 0.7f; click.lpCoef = 0.6f; click.decay = 60; click.freq = 1800; click.freqEnd = 900; click.toneAmp = 0.2f;
    state_->trigger(click);
    Voice creak; creak.duration = 0.45f; creak.toneAmp = 0.05f; creak.freq = 420; creak.freqEnd = 300; creak.noiseAmp = 0.05f; creak.lpCoef = 0.1f; creak.decay = 4; creak.delay = 0.05f;
    state_->trigger(creak);
}

void Audio::doorClose() {
    Voice thud; thud.duration = 0.35f; thud.toneAmp = 0.9f; thud.freq = 95; thud.freqEnd = 55; thud.noiseAmp = 0.5f; thud.lpCoef = 0.15f; thud.decay = 14;
    state_->trigger(thud);
    Voice latch; latch.duration = 0.05f; latch.noiseAmp = 0.5f; latch.lpCoef = 0.7f; latch.decay = 70; latch.delay = 0.015f;
    state_->trigger(latch);
}

void Audio::impact(float strength) {
    strength = std::fmin(1.0f, std::fmax(0.05f, strength));
    Voice crash; crash.duration = 0.6f; crash.noiseAmp = 0.9f * strength; crash.lpCoef = 0.4f; crash.decay = 7; crash.toneAmp = 0.6f * strength; crash.freq = 70; crash.freqEnd = 40;
    state_->trigger(crash);
}

void Audio::footstep() {
    Voice step; step.duration = 0.08f; step.noiseAmp = 0.12f; step.lpCoef = 0.25f; step.decay = 45; step.toneAmp = 0.06f; step.freq = 120; step.freqEnd = 80;
    state_->trigger(step);
}

void Audio::bodyHit(float strength) {
    strength = std::fmin(1.0f, std::fmax(0.1f, strength));
    Voice hit; hit.duration = 0.25f; hit.toneAmp = 0.8f * strength; hit.freq = 140; hit.freqEnd = 60; hit.noiseAmp = 0.3f * strength; hit.lpCoef = 0.1f; hit.decay = 18;
    state_->trigger(hit);
}
