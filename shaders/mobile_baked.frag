#version 450

layout(set = 0, binding = 0) uniform sampler2D uAlbedoAtlas;
layout(set = 0, binding = 1) uniform sampler2D uLightmap;

layout(push_constant) uniform PushConstants {
    mat4 mvp;
    vec4 fogColorAndDensity;
} pc;

layout(location = 0) in vec2 inUV0;
layout(location = 1) in vec2 inUV1;
layout(location = 2) in float inFogFactor;

layout(location = 0) out vec4 outColor;

void main() {
    vec4 albedo = texture(uAlbedoAtlas, inUV0);
    vec3 bakedLight = texture(uLightmap, inUV1).rgb * 2.0;
    vec3 litColor = albedo.rgb * bakedLight;
    vec3 finalColor = mix(pc.fogColorAndDensity.rgb, litColor, inFogFactor);
    outColor = vec4(finalColor, albedo.a);
}
