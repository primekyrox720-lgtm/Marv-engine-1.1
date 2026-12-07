#version 450
layout(location = 0) in vec2 inPos;     // NDC
layout(location = 1) in vec4 inShape;   // xy = coordonnees locales [-1,1], z = epaisseur d'anneau (0 = disque plein)
layout(location = 2) in vec4 inColor;
layout(location = 0) out vec4 outShape;
layout(location = 1) out vec4 outColor;
void main() {
    outShape = inShape;
    outColor = inColor;
    gl_Position = vec4(inPos, 0.0, 1.0);
}
