#pragma once
#include "WorldData.h"
#include <array>
#include <cmath>
#include <string>
#include <unordered_map>
#include <vector>

struct Plane {
    float nx = 0.0f, ny = 0.0f, nz = 0.0f, d = 0.0f;
};

class SpatialCuller {
public:
    explicit SpatialCuller(float chunkSize, int32_t radius)
        : chunkSize_(chunkSize), radius_(radius) {}

    void registerChunks(const std::vector<ChunkDef>& defs) {
        definitions_.clear();
        for (const auto& d : defs) {
            definitions_[makeKey(d.cx, d.cz)] = d;
        }
    }
    static std::string makeKey(int32_t cx, int32_t cz) {
        return std::to_string(cx) + "_" + std::to_string(cz);
    }

    std::pair<int32_t, int32_t> worldToChunk(float x, float z) const {
        return {
            static_cast<int32_t>(std::floor(x / chunkSize_)),
            static_cast<int32_t>(std::floor(z / chunkSize_))
        };
    }

    void updateFrustum(const float m[16]) {
        planes_[0] = normPlane(m[12] + m[0],  m[13] + m[1],  m[14] + m[2],  m[15] + m[3]);
        planes_[1] = normPlane(m[12] - m[0],  m[13] - m[1],  m[14] - m[2],  m[15] - m[3]);
        planes_[2] = normPlane(m[12] + m[4],  m[13] + m[5],  m[14] + m[6],  m[15] + m[7]);
        planes_[3] = normPlane(m[12] - m[4],  m[13] - m[5],  m[14] - m[6],  m[15] - m[7]);
        planes_[4] = normPlane(m[12] + m[8],  m[13] + m[9],  m[14] + m[10], m[15] + m[11]);
        planes_[5] = normPlane(m[12] - m[8],  m[13] - m[9],  m[14] - m[10], m[15] - m[11]);
    }

    bool isBoxVisible(float minX, float minY, float minZ,
                      float maxX, float maxY, float maxZ) const {
        for (const auto& p : planes_) {
            float px = (p.nx >= 0.0f) ? maxX : minX;
            float py = (p.ny >= 0.0f) ? maxY : minY;
            float pz = (p.nz >= 0.0f) ? maxZ : minZ;
            if (p.nx * px + p.ny * py + p.nz * pz + p.d < 0.0f) {
                return false;
            }
        }
        return true;
    }

    bool isSphereVisible(float cx, float cy, float cz, float radius) const {
        for (const auto& p : planes_) {
            if (p.nx * cx + p.ny * cy + p.nz * cz + p.d < -radius) return false;
        }
        return true;
    }

    std::vector<const ChunkDef*> getActiveChunks(float camX, float camZ) const {
        std::vector<const ChunkDef*> active;
        auto [ccx, ccz] = worldToChunk(camX, camZ);
        for (int32_t dz = -radius_; dz <= radius_; ++dz) {
            for (int32_t dx = -radius_; dx <= radius_; ++dx) {
                auto it = definitions_.find(makeKey(ccx + dx, ccz + dz));
                if (it != definitions_.end()) {
                    active.push_back(&it->second);
                }
            }
        }
        return active;
    }

private:
    static Plane normPlane(float a, float b, float c, float d) {
        float len = std::sqrt(a * a + b * b + c * c);
        if (len > 1e-6f) {
            return {a / len, b / len, c / len, d / len};
        }
        return {a, b, c, d};
    }

    float chunkSize_;
    int32_t radius_;
    std::unordered_map<std::string, ChunkDef> definitions_;
    std::array<Plane, 6> planes_{};
};
