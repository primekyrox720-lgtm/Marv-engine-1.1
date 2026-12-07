#version 450
layout(location = 0) in vec4 inShape;
layout(location = 1) in vec4 inColor;
layout(location = 0) out vec4 outColor;
void main() {
    float d = length(inShape.xy);
    float aa = fwidth(d) * 1.5;
    float alpha = 1.0 - smoothstep(1.0 - aa, 1.0, d);
    if (inShape.z > 0.0) alpha *= smoothstep(1.0 - inShape.z - aa, 1.0 - inShape.z, d);
    if (inShape.w > 0.5) alpha = 1.0;   // rectangle plein
    outColor = vec4(inColor.rgb, inColor.a * alpha);
}
