#version 460
#include "vsm_sample.glsl"

layout(location = 0) in vec3 inWorldNormal;
layout(location = 1) in vec3 inColor;
layout(location = 2) in float inHeight01;
layout(location = 3) in float inRootAo;
layout(location = 4) in vec3 inWorldPos;
layout(location = 5) in float inGust;
layout(location = 6) in float inMidrib;
layout(location = 7) in vec3 inBladeTangent;
layout(location = 8) in vec3 inShadingParams; // x = dewWetness, y = bladeTranslucency, z = sssStrength

layout(location = 0) out vec4 outColor;

struct Transform {
    mat4 model;
    mat4 normal;
    vec4 scale;
    vec4 rotation;
    vec4 position;
};

struct Light {
    vec4 color;
    vec4 params;
    uint type;
    uint transformId;
    uint vsmId;
    uint shadowFlags;
};

layout(set = 0, binding = 0) uniform CameraBuffer {
    vec4 frustumPlanes[6];
    mat4 projection;
    mat4 view;
    mat4 viewProjection;
    mat4 inverseProjection;
    vec4 camPos;
    vec4 camDir;
    vec2 screenSize;
    float nearClip;
    float farClip;
    float deltaTime;
    float time;
} camera;

layout(set = 0, binding = 1, std430) readonly buffer TransformBuffer {
    Transform transforms[];
} transforms;

layout(set = 0, binding = 4) uniform LightCountBuffer {
    uint count;
} lightCountBuffer;

layout(set = 0, binding = 5, std430) readonly buffer LightBuffer {
    Light lights[];
} lightBuffer;

layout(set = 0, binding = 6, std430) readonly buffer LightIndicesBuffer {
    uint lightIndices[];
} tileLightIndices;

layout(set = 0, binding = 11) uniform VsmConfigBuffer {
    VsmConfigGpu vsmConfig;
};

layout(set = 0, binding = 12) readonly buffer VsmProjectionBuffer {
    VsmProjectionData vsmProjections[];
};

layout(set = 0, binding = 13) readonly buffer VsmPageTableBuffer {
    uvec2 vsmPageTable[];
};

layout(set = 0, binding = 14) uniform sampler2D vsmStaticAtlas;
layout(set = 0, binding = 15) uniform sampler2D vsmDynamicAtlas;

#define TILE_WIDTH 16u
#define TILE_HEIGHT 16u
#define MAX_LIGHTS_PER_TILE 60u

vec3 shadeFoliageLight(vec3 L, vec3 lightColor, float intensity,
                       vec3 N, vec3 T, vec3 V, vec3 albedo, vec3 sssColor) {
    vec3 H = normalize(L + V);
    float ndl = clamp((dot(N, L) + 0.35) / 1.35, 0.0, 1.0);

    // Phase 5.4: Anisotropic specular sheen along blade midrib (Kajiya-Kay strand lobe)
    // + optional morning dew/wetness sparkle
    float dew = inShadingParams.x;
    float translucency = inShadingParams.y;
    float sssStrength = inShadingParams.z;

    float tDotH = dot(T, H);
    float sinTH = sqrt(max(1.0 - tDotH * tDotH, 0.0));
    float anisoSheen = pow(sinTH, mix(24.0, 48.0, dew)) * (0.16 + 0.30 * inMidrib);
    float dewSparkle = pow(max(dot(N, H), 0.0), 64.0) * dew * (0.35 + 0.65 * inMidrib);
    float specMask = smoothstep(0.12, 0.88, inHeight01);
    float spec = (anisoSheen + dewSparkle) * specMask;

    // Phase 5.4: View-dependent backlit Subsurface Scattering (SSS) weighted by blade thickness
    float backLit = pow(max(dot(V, -L), 0.0), 3.2);
    float wrapBack = clamp(dot(-N, L) * 0.5 + 0.5, 0.0, 1.0);
    float sss = (backLit * 0.78 + wrapBack * 0.22 * backLit)
              * smoothstep(0.10, 0.95, inHeight01) * translucency * sssStrength;

    return (albedo * ndl * 0.95 + vec3(spec) + sssColor * sss) * lightColor * intensity;
}

void main() {
    vec3 N = normalize(inWorldNormal);
    if (!gl_FrontFacing) N = -N;
    vec3 T = normalize(inBladeTangent);

    vec3 V = normalize(camera.camPos.xyz - inWorldPos);

    float ao = mix(inRootAo, 1.0, smoothstep(0.0, 0.72, inHeight01));
    ao *= mix(1.0, 0.88, inGust * (1.0 - inHeight01));

    // Phase 5.4: Macro ground color inheritance near blade roots for seamless terrain blending
    float macroPatch = 0.5 + 0.5 * sin(inWorldPos.x * 0.14 + cos(inWorldPos.z * 0.13) * 1.4);
    vec3 macroGround = mix(vec3(0.16, 0.22, 0.09), vec3(0.24, 0.28, 0.11), macroPatch);
    vec3 rootTint = mix(macroGround, inColor * vec3(0.46, 0.58, 0.30), 0.55);
    vec3 tipTint  = inColor * vec3(1.16, 1.22, 0.72);
    vec3 albedo = mix(rootTint, tipTint, smoothstep(0.0, 0.92, inHeight01));
    albedo *= mix(0.92, 1.08, inMidrib);

    vec3 skyAmbient = mix(vec3(0.08, 0.11, 0.06), vec3(0.18, 0.26, 0.30), N.y * 0.5 + 0.5);
    vec3 sssColor = mix(vec3(0.40, 0.64, 0.14), albedo * vec3(1.15, 1.25, 0.55), 0.45);
    vec3 lit = albedo * skyAmbient;

    if (lightCountBuffer.count == 0u) {
        // Fallback warm sun when scene has no Light entities.
        lit += shadeFoliageLight(
            normalize(vec3(0.55, 0.72, 0.42)),
            vec3(1.05, 0.98, 0.84), 1.0, N, T, V, albedo, sssColor);
    } else {
        uint px = uint(gl_FragCoord.x);
        uint py = uint(gl_FragCoord.y);
        uint tilesX = (uint(camera.screenSize.x) + TILE_WIDTH - 1u) / TILE_WIDTH;
        uint tileIndex = (py / TILE_HEIGHT) * tilesX + (px / TILE_WIDTH);
        uint base = tileIndex * (MAX_LIGHTS_PER_TILE + 1u);
        uint count = min(tileLightIndices.lightIndices[base], MAX_LIGHTS_PER_TILE);

        for (uint index = 0u; index < count; ++index) {
            uint lightIndex = tileLightIndices.lightIndices[base + 1u + index];
            if (lightIndex >= lightCountBuffer.count ||
                lightBuffer.lights[lightIndex].transformId >= transforms.transforms.length()) {
                continue;
            }
            Light light = lightBuffer.lights[lightIndex];
            Transform lightTransform = transforms.transforms[light.transformId];
            vec3 lightPos = lightTransform.position.xyz;
            vec3 lightDir = normalize((lightTransform.model * vec4(0.0, 0.0, -1.0, 0.0)).xyz);

            vec3 toLight;
            float attenuation = 1.0;
            if (light.type == 2u) {
                toLight = normalize(-lightDir);
            } else {
                vec3 fromLight = inWorldPos - lightPos;
                float dist = length(fromLight);
                if (dist >= light.params.x) continue;
                toLight = -normalize(fromLight);
                float rangeFalloff = 1.0 - smoothstep(0.0, light.params.x, dist);
                attenuation = rangeFalloff * rangeFalloff /
                    (1.0 + 0.09 * dist + 0.032 * dist * dist);
                if (light.type == 1u) {
                    float coneCos = dot(normalize(fromLight), lightDir);
                    attenuation *= smoothstep(light.params.z, light.params.y, coneCos);
                }
            }
            float shadow = 1.0;
            if (vsmConfig.enabled != 0u && light.vsmId != 0xFFFFFFFFu && light.vsmId < vsmConfig.activeVsmCount) {
                uint mapCount = (light.shadowFlags >> 8) & 0xFFu;
                uint selectedVsmId = 0xFFFFFFFFu;
                vec2 vsmUv = vec2(0.0);
                float vsmNdcZ = 1.0;
                if (light.type == 2u) {
                    // Offset directional shadow sample slightly sunward/upward to prevent grass blades from
                    // self-shadowing into a dark block while still receiving full shadows from trees, rocks, and hero.
                    vec3 grassShadowPos = inWorldPos + toLight * 0.45 + vec3(0.0, 0.22, 0.0);
                    for (uint level = 0u; level < mapCount; ++level) {
                        uint candId = light.vsmId + level;
                        if (candId >= vsmConfig.activeVsmCount) break;
                        VsmProjectionData candProj = vsmProjections[candId];
                        vec2 candUv; float candZ;
                        if (projectToVsm(grassShadowPos, N, toLight, candProj, candUv, candZ) &&
                            candUv.x >= 0.02 && candUv.x <= 0.98 && candUv.y >= 0.02 && candUv.y <= 0.98) {
                            uint dim = vsmConfig.virtualPagesDim;
                            uvec2 vPage = min(uvec2(candUv * float(dim)), uvec2(dim - 1u));
                            uvec2 tPage = vsmToroidalPage(vPage, candProj.pageOffsetFlags.xy, dim);
                            uvec2 pt = vsmPageTable[candProj.meta.z + tPage.y * dim + tPage.x];
                            bool hasPhys = ((pt.x & 0xFFFFu) != VSM_INVALID_PHYS_PAGE) ||
                                           (((pt.x & VSM_FLAG_HAS_DYNAMIC) != 0u) && ((pt.y & 0xFFFFu) != VSM_INVALID_PHYS_PAGE));
                            if (hasPhys) {
                                selectedVsmId = candId; vsmUv = candUv; vsmNdcZ = candZ; break;
                            }
                        }
                    }
                } else if (light.type == 1u) {
                    if (projectToVsm(inWorldPos, N, toLight, vsmProjections[light.vsmId], vsmUv, vsmNdcZ)) {
                        selectedVsmId = light.vsmId;
                    }
                } else if (light.type == 0u && mapCount == 6u) {
                    uint faceVsmId = light.vsmId + vsmSelectPointFace(inWorldPos - lightPos);
                    if (faceVsmId < vsmConfig.activeVsmCount &&
                        projectToVsm(inWorldPos, N, toLight, vsmProjections[faceVsmId], vsmUv, vsmNdcZ)) {
                        selectedVsmId = faceVsmId;
                    }
                }
                if (selectedVsmId != 0xFFFFFFFFu) {
                    VsmProjectionData proj = vsmProjections[selectedVsmId];
                    uint dim = vsmConfig.virtualPagesDim;
                    float effBias = vsmEffectiveDepthBias(light.type, vsmNdcZ, proj.shadowParams.z);
                    float radiusUv = 2.0 / float(dim * vsmConfig.pageSize);
                    float rotAngle = vsmInterleavedGradientNoise(gl_FragCoord.xy) * 6.2831853;
                    mat2 rot = mat2(cos(rotAngle), -sin(rotAngle), sin(rotAngle), cos(rotAngle));
                    float sum = 0.0;
                    for (int tap = 0; tap < 4; ++tap) {
                        vec2 tapUv = clamp(vsmUv + (rot * VSM_POISSON_4[tap]) * radiusUv, vec2(0.0), vec2(1.0));
                        uvec2 tPage = vsmToroidalPage(min(uvec2(tapUv * float(dim)), uvec2(dim - 1u)), proj.pageOffsetFlags.xy, dim);
                        uvec2 ptEntry = vsmPageTable[proj.meta.z + tPage.y * dim + tPage.x];
                        sum += sampleVsmTap(tapUv, vsmNdcZ, effBias, vsmConfig, ptEntry, vsmStaticAtlas, vsmDynamicAtlas);
                    }
                    shadow = sum * 0.25;
                }
            }

            lit += shadeFoliageLight(
                toLight, light.color.rgb, light.color.a * attenuation * shadow, N, T, V, albedo, sssColor);
        }
    }

    outColor = vec4(lit * ao, 1.0);
}
