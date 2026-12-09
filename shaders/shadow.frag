#version 450
#include "common.glsl"

// Seulement pour les materiaux a alpha test (feuillages, grillages) et les modeles en fondu de LOD :
// les autres n'ont pas de fragment shader.
layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
layout(location = 0) in vec2 inUV;

void main() {
    if (lodDitherDiscard(pc.extra.x, gl_FragCoord.xy)) discard;
    float a = texture(uAlbedo, inUV).a * pc.baseColor.a;
    if (a < pc.emissive.w) discard;
}
