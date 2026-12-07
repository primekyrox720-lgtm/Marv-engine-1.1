#version 450
#include "common.glsl"

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUV0;   // albedo / normal / ORM
layout(location = 3) in vec2 inUV1;   // lightmap

layout(location = 0) out vec3 outWorldPos;
layout(location = 1) out vec3 outNormal;
layout(location = 2) out vec2 outUV0;
layout(location = 3) out vec2 outUV1;
layout(location = 4) out float outFog;

void main() {
    vec4 wp = pc.model * vec4(inPosition, 1.0);
    outWorldPos = wp.xyz;
    outNormal = mat3(pc.model) * inNormal;
    outUV0 = inUV0;
    outUV1 = inUV1;
    gl_Position = frame.viewProj * wp;
    float dist = length(wp.xyz - frame.camPos.xyz);
    outFog = clamp(exp(-pow(dist * frame.fog.a, 2.0)), 0.0, 1.0);
}
