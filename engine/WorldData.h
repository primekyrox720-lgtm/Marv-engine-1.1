#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
struct Vec2 { float x = 0.0f, y = 0.0f; };
struct Vec3 { float x = 0.0f, y = 0.0f, z = 0.0f; };
struct Vec4 { float x = 0.0f, y = 0.0f, z = 0.0f, w = 1.0f; };

struct Vertex {
    Vec3 pos;
    Vec2 uv0; // Atlas UV
    Vec2 uv1; // Lightmap UV
};

struct MeshData {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
};

struct TextureData {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> rgbaPixels; // Format RGBA8
};

struct EntitySpawn {
    std::string meshId;      // Identifiant generique de geometrie
    std::string materialId;  // Identifiant generique de materiau (Atlas + Lightmap)
    Vec3 position;
    Vec3 rotationEuler;      // Radians (pitch, yaw, roll)
    Vec3 scale{1.0f, 1.0f, 1.0f};
};

struct ChunkDef {
    int32_t cx = 0;
    int32_t cz = 0;
    float minY = -32.0f;
    float maxY = 128.0f;
    std::vector<EntitySpawn> entities;
};

struct WorldConfig {
    float chunkSize = 128.0f;
    int32_t viewRadiusChunks = 2;
    uint32_t maxFramesInFlight = 2;
    Vec4 skyFogColor{0.58f, 0.75f, 0.89f, 0.0042f};
};

struct Mat4 {
    float m[16]{};

    static Mat4 identity() {
        Mat4 r{};
        r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
        return r;
    }

    static Mat4 multiply(const Mat4& a, const Mat4& b) {
        Mat4 r{};
        for (int col = 0; col < 4; ++col) {
            for (int row = 0; row < 4; ++row) {
                r.m[col * 4 + row] =
                    a.m[0 * 4 + row] * b.m[col * 4 + 0] +
                    a.m[1 * 4 + row] * b.m[col * 4 + 1] +
                    a.m[2 * 4 + row] * b.m[col * 4 + 2] +
                    a.m[3 * 4 + row] * b.m[col * 4 + 3];
            }
        }
        return r;
    }

    static Mat4 fromTRS(Vec3 t, Vec3 rot, Vec3 s) {
        float cx = std::cos(rot.x), sx = std::sin(rot.x);
        float cy = std::cos(rot.y), sy = std::sin(rot.y);
        float cz = std::cos(rot.z), sz = std::sin(rot.z);

        Mat4 r = identity();
        r.m[0] = s.x * (cy * cz);
        r.m[1] = s.x * (cy * sz);
        r.m[2] = s.x * (-sy);

        r.m[4] = s.y * (sx * sy * cz - cx * sz);
        r.m[5] = s.y * (sx * sy * sz + cx * cz);
        r.m[6] = s.y * (sx * cy);

        r.m[8]  = s.z * (cx * sy * cz + sx * sz);
        r.m[9]  = s.z * (cx * sy * sz - sx * cz);
        r.m[10] = s.z * (cx * cy);

        r.m[12] = t.x;
        r.m[13] = t.y;
        r.m[14] = t.z;
        return r;
    }

    static Mat4 perspectiveVulkan(float fovYRad, float aspect, float zNear, float zFar) {
        float f = 1.0f / std::tan(fovYRad * 0.5f);
        Mat4 r{};
        r.m[0]  = f / aspect;
        r.m[5]  = -f;
        r.m[10] = zFar / (zNear - zFar);
        r.m[11] = -1.0f;
        r.m[14] = (zNear * zFar) / (zNear - zFar);
        return r;
    }

    static Mat4 lookAt(Vec3 eye, Vec3 center, Vec3 up) {
        Vec3 f{center.x - eye.x, center.y - eye.y, center.z - eye.z};
        float fl = std::sqrt(f.x*f.x + f.y*f.y + f.z*f.z);
        if (fl > 1e-6f) f = {f.x/fl, f.y/fl, f.z/fl};

        Vec3 s{f.y*up.z - f.z*up.y, f.z*up.x - f.x*up.z, f.x*up.y - f.y*up.x};
        float sl = std::sqrt(s.x*s.x + s.y*s.y + s.z*s.z);
        if (sl > 1e-6f) s = {s.x/sl, s.y/sl, s.z/sl};

        Vec3 u{s.y*f.z - s.z*f.y, s.z*f.x - s.x*f.z, s.x*f.y - s.y*f.x};

        Mat4 r = identity();
        r.m[0] = s.x; r.m[4] = s.y; r.m[8]  = s.z;
        r.m[1] = u.x; r.m[5] = u.y; r.m[9]  = u.z;
        r.m[2] = -f.x; r.m[6] = -f.y; r.m[10] = -f.z;
        r.m[12] = -(s.x*eye.x + s.y*eye.y + s.z*eye.z);
        r.m[13] = -(u.x*eye.x + u.y*eye.y + u.z*eye.z);
        r.m[14] =  (f.x*eye.x + f.y*eye.y + f.z*eye.z);
        return r;
    }
};
