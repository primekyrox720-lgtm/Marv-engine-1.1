#version 450
#include "common.glsl"

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
layout(set = 1, binding = 1) uniform sampler2D uNormalMap;
layout(set = 1, binding = 2) uniform sampler2D uORM;       // R = occlusion, G = rugosite, B = metal
layout(set = 1, binding = 3) uniform sampler2D uLightmap;
layout(set = 0, binding = 1) uniform sampler2DShadow uShadowMap;

layout(location = 0) in vec3 inWorldPos;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUV0;
layout(location = 3) in vec2 inUV1;
layout(location = 4) in float inFog;

layout(location = 0) out vec4 outColor;

const float PI = 3.14159265;

// Repere tangent calcule a partir des derivees ecran (pas besoin de tangentes dans les meshes)
vec3 perturbNormal(vec3 N, vec3 p, vec2 uv, vec3 mapN) {
    vec3 dp1 = dFdx(p);
    vec3 dp2 = dFdy(p);
    vec2 duv1 = dFdx(uv);
    vec2 duv2 = dFdy(uv);
    vec3 dp2perp = cross(dp2, N);
    vec3 dp1perp = cross(N, dp1);
    vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    float invmax = inversesqrt(max(dot(T, T), dot(B, B)) + 1e-12);
    return normalize(mat3(T * invmax, B * invmax, N) * mapN);
}

// Ombre du soleil/lune : PCF 3x3 sur la shadow map (comparaison materielle), fondu en bord de zone.
float shadowFactor(vec3 wp, vec3 N, float NdL) {
    if (frame.shadowParams.x <= 0.0) return 1.0;
    vec3 p = wp + N * (0.04 + 0.08 * (1.0 - NdL));  // decalage selon la normale (anti acne)
    vec4 lp = frame.lightViewProj * vec4(p, 1.0);
    vec3 c = lp.xyz / lp.w;
    vec2 uv = c.xy * 0.5 + 0.5;
    if (uv.x <= 0.0 || uv.x >= 1.0 || uv.y <= 0.0 || uv.y >= 1.0 || c.z >= 1.0) return 1.0;
    float t = frame.shadowParams.y;
    float z = c.z - frame.shadowParams.z;
    float s = 0.0;
    for (int x = -1; x <= 1; ++x)
        for (int y = -1; y <= 1; ++y)
            s += texture(uShadowMap, vec3(uv + vec2(x, y) * t, z));
    s /= 9.0;
    vec2 e = abs(uv - 0.5) * 2.0;
    float fade = smoothstep(0.8, 1.0, max(e.x, e.y));
    return mix(mix(1.0, s, frame.shadowParams.x), 1.0, fade);
}

// BRDF Cook-Torrance (GGX) pour une lumiere de direction L, deja multipliee par N.L
vec3 brdf(vec3 N, vec3 V, vec3 L, vec3 albedo, float rough, float metal, vec3 F0) {
    vec3 H = normalize(V + L);
    float NdL = max(dot(N, L), 0.0);
    float NdV = max(dot(N, V), 1e-3);
    float NdH = max(dot(N, H), 0.0);
    float VdH = max(dot(V, H), 0.0);
    float a = rough * rough;
    float a2 = a * a;
    float d = NdH * NdH * (a2 - 1.0) + 1.0;
    float D = a2 / (PI * d * d);
    float k = (rough + 1.0) * (rough + 1.0) / 8.0;
    float G = (NdL / (NdL * (1.0 - k) + k)) * (NdV / (NdV * (1.0 - k) + k));
    vec3 F = F0 + (1.0 - F0) * pow(1.0 - VdH, 5.0);
    vec3 spec = (D * G) * F / max(4.0 * NdL * NdV, 1e-3);
    vec3 diffuse = (1.0 - F) * (1.0 - metal) * albedo / PI;
    return (diffuse + spec) * NdL;
}

vec3 aces(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

void main() {
    if (lodDitherDiscard(pc.extra.x, gl_FragCoord.xy)) discard;
    vec4 albedo = texture(uAlbedo, inUV0) * pc.baseColor;
    // Alpha : -1 = transparent (verre), 0 = opaque, > 0 = alpha test (cheveux, grillages, feuillages).
    // Avec le MSAA + alpha-to-coverage, on "aiguise" l'alpha autour du seuil : bords lisses sans tri.
    float outAlpha = 1.0;
    if (pc.emissive.w > 0.0) {
        outAlpha = clamp((albedo.a - pc.emissive.w) / max(fwidth(albedo.a), 1e-4) + 0.5, 0.0, 1.0);
        if (outAlpha <= 0.0) discard;
    } else if (pc.emissive.w < 0.0) {
        outAlpha = albedo.a;
    }

    vec3 N = normalize(inNormal);
    if (!gl_FrontFacing) N = -N;
    float normalVariance = 0.0;
    if (pc.params.z > 0.0) {
        vec3 mapN = texture(uNormalMap, inUV0).xyz * 2.0 - 1.0;
        mapN.xy *= pc.params.z;
        // Toksvig : une normale filtree (mipmap) plus courte = relief trop fin pour le pixel -> plus rugueux
        float len = clamp(length(mapN), 0.05, 1.0);
        normalVariance = (1.0 - len) / len;
        N = perturbNormal(N, inWorldPos, inUV0, normalize(mapN));
    }

    vec3 orm = texture(uORM, inUV0).rgb;
    float ao = orm.r;
    float rough = clamp(orm.g * pc.params.y, 0.05, 1.0);
    // Anti-aliasing speculaire (Kaplanyan / Filament) : les reflets ne scintillent plus sur l'asphalte et les
    // sols quand on roule vite. On elargit le lobe selon la variation de la normale entre pixels voisins.
    {
        vec3 dndu = dFdx(N), dndv = dFdy(N);
        float kernel = min(2.0 * (dot(dndu, dndu) + dot(dndv, dndv)) * 0.25 + normalVariance, 0.25);
        float a2s = clamp(rough * rough * rough * rough + kernel, 0.0, 1.0);
        rough = clamp(sqrt(sqrt(a2s)), 0.05, 1.0);
    }
    float metal = clamp(orm.b * pc.params.x, 0.0, 1.0);

    vec3 V = normalize(frame.camPos.xyz - inWorldPos);
    vec3 L = normalize(-frame.sunDir.xyz);
    vec3 H = normalize(V + L);
    float NdL = max(dot(N, L), 0.0);
    float NdV = max(dot(N, V), 1e-3);
    float NdH = max(dot(N, H), 0.0);
    float VdH = max(dot(V, H), 0.0);

    vec3 F0 = mix(vec3(0.04), albedo.rgb, metal);
    float a = rough * rough;
    float a2 = a * a;
    float d = NdH * NdH * (a2 - 1.0) + 1.0;
    float D = a2 / (PI * d * d);
    float k = (rough + 1.0) * (rough + 1.0) / 8.0;
    float G = (NdL / (NdL * (1.0 - k) + k)) * (NdV / (NdV * (1.0 - k) + k));
    vec3 F = F0 + (1.0 - F0) * pow(1.0 - VdH, 5.0);
    vec3 spec = (D * G) * F / max(4.0 * NdL * NdV, 1e-3);
    vec3 diffuse = (1.0 - F) * (1.0 - metal) * albedo.rgb / PI;

    float shadow = shadowFactor(inWorldPos, N, NdL);
    vec3 direct = (diffuse + spec) * frame.sunColor.rgb * NdL * shadow;
    vec3 hemi = mix(frame.groundAmbient.rgb, frame.skyAmbient.rgb, N.y * 0.5 + 0.5);
    // Reflet du ciel (approximation d'environnement) : carrosseries, vitres et sol lisse captent l'horizon.
    // Fresnel dependant de la rugosite : fort en incidence rasante, quasi nul sur les surfaces mates.
    vec3 R = reflect(-V, N);
    vec3 envSky = mix(frame.groundAmbient.rgb, frame.skyAmbient.rgb * 1.25, smoothstep(-0.25, 0.45, R.y));
    vec3 Fr = F0 + (max(vec3(1.0 - rough), F0) - F0) * pow(1.0 - NdV, 5.0);
    float specOcc = clamp(ao * (1.0 - rough * 0.6), 0.0, 1.0);
    // Le soleil masque par l'ombre portee assombrit aussi un peu le reflet (evite les carrosseries "fluo" a l'ombre)
    float envShadow = mix(0.55, 1.0, shadow);
    vec3 ambient = hemi * albedo.rgb * (1.0 - metal) * ao + envSky * Fr * specOcc * envShadow;
    vec3 color = direct + ambient;

    // Lumieres dynamiques : lampadaires, phares (spots), gyrophares...
    vec3 local = vec3(0.0);
    int lightCount = int(frame.shadowParams.w);
    for (int i = 0; i < lightCount; ++i) {
        vec3 Lv = frame.lights[i].posRadius.xyz - inWorldPos;
        float r = frame.lights[i].posRadius.w;
        float d2 = dot(Lv, Lv);
        if (d2 > r * r) continue;
        float dist = sqrt(d2);
        vec3 Ld = Lv / max(dist, 1e-4);
        float win = clamp(1.0 - pow(dist / r, 4.0), 0.0, 1.0);
        float att = win * win / (d2 + 1.0);
        float cosOuter = frame.lights[i].dirCos.w;
        if (cosOuter > -1.5) att *= smoothstep(cosOuter, frame.lights[i].params.x, dot(-Ld, frame.lights[i].dirCos.xyz));
        if (att <= 0.0) continue;
        local += brdf(N, V, Ld, albedo.rgb, rough, metal, F0) * frame.lights[i].colorIntensity.rgb * att;
    }
    color += local * ao;

    if (pc.params.w > 0.0) {
        // Lightmap precalculee (valeur 0.5 = neutre)
        vec3 baked = texture(uLightmap, inUV1).rgb * 2.0;
        vec3 bakedColor = albedo.rgb * baked * ao + spec * frame.sunColor.rgb * NdL * shadow + local * ao;
        color = mix(color, bakedColor, pc.params.w);
    }
    color += pc.emissive.rgb;
    color = aces(color);
    color = mix(frame.fog.rgb, color, inFog);
    if (frame.camPos.w > 0.5) color = pow(color, vec3(1.0 / 2.2));
    outColor = vec4(color, outAlpha);
}
