#version 450

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec2 inUV0;      // Atlas Albedo UV
layout(location = 2) in vec2 inUV1;      // Lightmap UV (ombres et lumiere precalculees)

layout(push_constant) uniform PushConstants {
    mat4 mvp;
    vec4 fogColorAndDensity; // rgb = couleur ciel/horizon, a = densite brouillard
} pc;

layout(location = 0) out vec2 outUV0;
layout(location = 1) out vec2 outUV1;
layout(location = 2) out float outFogFactor;

void main() {
    vec4 clipPos = pc.mvp * vec4(inPosition, 1.0);
    gl_Position = clipPos;
    outUV0 = inUV0;
    outUV1 = inUV1;

    // Brouillard exponentiel calcule par sommet (tres rapide sur Adreno 506)
    float dist = max(clipPos.w, 0.0);
    outFogFactor = clamp(exp(-pow(dist * pc.fogColorAndDensity.a, 2.0)), 0.0, 1.0);
}
