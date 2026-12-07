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
} pc;
