// Donnees partagees par tous les shaders 3D
struct Light {
    vec4 posRadius;       // xyz = position, w = portee
    vec4 colorIntensity;  // rgb = couleur * intensite
    vec4 dirCos;          // xyz = direction du spot, w = cos angle exterieur (< -1 = ponctuelle)
    vec4 params;          // x = cos angle interieur
};

layout(set = 0, binding = 0) uniform FrameData {
    mat4 viewProj;
    vec4 camPos;        // xyz = camera, w = 1 si la conversion gamma doit etre faite dans le shader
    vec4 sunDir;        // direction de la lumiere (vers le sol)
    vec4 sunColor;
    vec4 skyAmbient;
    vec4 groundAmbient;
    vec4 fog;           // rgb = couleur ciel/horizon, a = densite
    mat4 lightViewProj; // matrice de la shadow map du soleil/lune
    vec4 shadowParams;  // x = force de l'ombre, y = taille d'un texel, z = biais, w = nombre de lumieres
    Light lights[16];
} frame;

layout(push_constant) uniform PushConstants {
    mat4 model;
    vec4 baseColor;
    vec4 params;        // x = metallic, y = roughness, z = intensite normal map, w = intensite lightmap
    vec4 emissive;      // rgb = emissif, w = seuil alpha (0 = desactive)
    vec4 extra;         // x = fondu de LOD (0 = aucun, t > 0 = apparition, -t = disparition), yzw = libres
} pc;

// Fondu entre niveaux de detail en "trame" (dithering ordonne 4x4 sur les pixels ecran) :
// l'ancien LOD garde les pixels dont le seuil est >= t, le nouveau ceux dont le seuil est < t.
// Les deux motifs sont exactement complementaires : ni trou ni double dessin, pas de tri ni de melange.
float lodDitherThreshold(vec2 fragCoord) {
    ivec2 p = ivec2(fragCoord) & 3;
    int i = p.x + p.y * 4;
    // Matrice de Bayer 4x4
    const float bayer[16] = float[16](0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0,
                                      3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0);
    return (bayer[i] + 0.5) / 16.0;
}

bool lodDitherDiscard(float fade, vec2 fragCoord) {
    if (fade == 0.0) return false;
    float th = lodDitherThreshold(fragCoord);
    return fade > 0.0 ? (th >= fade) : (th < -fade);
}
