#version 450
#include "common.glsl"

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
layout(set = 1, binding = 1) uniform sampler2D uNormalMap;
layout(set = 1, binding = 2) uniform sampler2D uORM;       // R = occlusion, G = rugosite, B = metal
layout(set = 1, binding = 3) uniform sampler2D uLightmap;

layout(location = 0) in vec3 inWorldPos;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUV0;
layout(location = 3) in vec2 inUV1;
layout(location = 4) in float inFog;

layout(location = 0) out vec4 outColor;

const float PI = 3.14159265;

// Repere tangent calcule a partir des derivees ecran (pas besoin de tangentes dans les meshes)
vec3 perturbNormal(vec3 N, vec3 p, vec2 uv, vec3 mapN) {
    vec3 dp1 = dFdx(p);
    vec3 dp2 = dFdy(p);
    vec2 duv1 = dFdx(uv);
    vec2 duv2 = dFdy(uv);
    vec3 dp2perp = cross(dp2, N);
    vec3 dp1perp = cross(N, dp1);
    vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    float invmax = inversesqrt(max(dot(T, T), dot(B, B)) + 1e-12);
    return normalize(mat3(T * invmax, B * invmax, N) * mapN);
}

vec3 aces(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

void main() {
    vec4 albedo = texture(uAlbedo, inUV0) * pc.baseColor;
    if (pc.emissive.w > 0.0 && albedo.a < pc.emissive.w) discard;

    vec3 N = normalize(inNormal);
    if (!gl_FrontFacing) N = -N;
    if (pc.params.z > 0.0) {
        vec3 mapN = texture(uNormalMap, inUV0).xyz * 2.0 - 1.0;
        mapN.xy *= pc.params.z;
        N = perturbNormal(N, inWorldPos, inUV0, normalize(mapN));
    }

    vec3 orm = texture(uORM, inUV0).rgb;
    float ao = orm.r;
    float rough = clamp(orm.g * pc.params.y, 0.05, 1.0);
    float metal = clamp(orm.b * pc.params.x, 0.0, 1.0);

    vec3 V = normalize(frame.camPos.xyz - inWorldPos);
    vec3 L = normalize(-frame.sunDir.xyz);
    vec3 H = normalize(V + L);
    float NdL = max(dot(N, L), 0.0);
    float NdV = max(dot(N, V), 1e-3);
    float NdH = max(dot(N, H), 0.0);
    float VdH = max(dot(V, H), 0.0);

    vec3 F0 = mix(vec3(0.04), albedo.rgb, metal);
    float a = rough * rough;
    float a2 = a * a;
    float d = NdH * NdH * (a2 - 1.0) + 1.0;
    float D = a2 / (PI * d * d);
    float k = (rough + 1.0) * (rough + 1.0) / 8.0;
    float G = (NdL / (NdL * (1.0 - k) + k)) * (NdV / (NdV * (1.0 - k) + k));
    vec3 F = F0 + (1.0 - F0) * pow(1.0 - VdH, 5.0);
    vec3 spec = (D * G) * F / max(4.0 * NdL * NdV, 1e-3);
    vec3 diffuse = (1.0 - F) * (1.0 - metal) * albedo.rgb / PI;

    vec3 direct = (diffuse + spec) * frame.sunColor.rgb * NdL;
    vec3 hemi = mix(frame.groundAmbient.rgb, frame.skyAmbient.rgb, N.y * 0.5 + 0.5);
    vec3 ambient = hemi * (albedo.rgb * (1.0 - metal) + F0 * (1.0 - rough) * 0.5) * ao;
    vec3 color = direct + ambient;

    if (pc.params.w > 0.0) {
        // Lightmap precalculee (valeur 0.5 = neutre)
        vec3 baked = texture(uLightmap, inUV1).rgb * 2.0;
        vec3 bakedColor = albedo.rgb * baked * ao + spec * frame.sunColor.rgb * NdL;
        color = mix(color, bakedColor, pc.params.w);
    }
    color += pc.emissive.rgb;
    color = aces(color);
    color = mix(frame.fog.rgb, color, inFog);
    if (frame.camPos.w > 0.5) color = pow(color, vec3(1.0 / 2.2));
    outColor = vec4(color, albedo.a);
}
