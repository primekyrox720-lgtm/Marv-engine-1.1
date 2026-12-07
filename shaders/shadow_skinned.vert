#version 450
#include "common.glsl"

layout(set = 2, binding = 0) uniform SkinData {
    mat4 joints[128];
} skin;

layout(location = 0) in vec3 inPosition;
layout(location = 2) in vec2 inUV0;
layout(location = 3) in uvec4 inJoints;
layout(location = 4) in vec4 inWeights;
layout(location = 0) out vec2 outUV;

void main() {
    mat4 skinMat = inWeights.x * skin.joints[inJoints.x] +
                   inWeights.y * skin.joints[inJoints.y] +
                   inWeights.z * skin.joints[inJoints.z] +
                   inWeights.w * skin.joints[inJoints.w];
    outUV = inUV0;
    gl_Position = frame.lightViewProj * (pc.model * skinMat * vec4(inPosition, 1.0));
}
