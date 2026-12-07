#version 450
#include "common.glsl"

layout(set = 2, binding = 0) uniform SkinData {
    mat4 joints[128];
} skin;

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUV0;
layout(location = 3) in uvec4 inJoints;
layout(location = 4) in vec4 inWeights;

layout(location = 0) out vec3 outWorldPos;
layout(location = 1) out vec3 outNormal;
layout(location = 2) out vec2 outUV0;
layout(location = 3) out vec2 outUV1;
layout(location = 4) out float outFog;

void main() {
    mat4 skinMat = inWeights.x * skin.joints[inJoints.x] +
                   inWeights.y * skin.joints[inJoints.y] +
                   inWeights.z * skin.joints[inJoints.z] +
                   inWeights.w * skin.joints[inJoints.w];
    mat4 m = pc.model * skinMat;
    vec4 wp = m * vec4(inPosition, 1.0);
    outWorldPos = wp.xyz;
    outNormal = mat3(m) * inNormal;
    outUV0 = inUV0;
    outUV1 = inUV0;
    gl_Position = frame.viewProj * wp;
    float dist = length(wp.xyz - frame.camPos.xyz);
    outFog = clamp(exp(-pow(dist * frame.fog.a, 2.0)), 0.0, 1.0);
}
