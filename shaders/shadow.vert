#version 450
#include "common.glsl"

layout(location = 0) in vec3 inPosition;
layout(location = 2) in vec2 inUV0;
layout(location = 0) out vec2 outUV;

void main() {
    outUV = inUV0;
    gl_Position = frame.lightViewProj * (pc.model * vec4(inPosition, 1.0));
}
