#version 460
#extension GL_EXT_nonuniform_qualifier : require
#include "vsm_sample.glsl"
#include "atmosphere_common.glsl"

// =============================================================================
// LuEngine AAA 4-Layer Biome Terrain Splat PBR Shader (Phase 5)
//   inColor.rgba = normalized biome splat weights:
//     R = Meadow Turf        (material.textureIds.x)
//     G = Forest Moss/Litter (material.textureIds.y)
//     B = Dirt Trail/Clearing(material.textureIds.z)
//     A = Highland Cliff Rock(material.textureIds.w, triplanar on steep slopes!)
//   material.emissionTextureId = detail normal map for micro relief
// =============================================================================

layout(location = 0) in vec3 inWorldNormal;
layout(location = 1) in vec4 inColor;
layout(location = 2) in vec2 inTexCoord;
layout(location = 3) flat in uint inInstanceId;
layout(location = 4) in vec3 inWorldPos;

layout(location = 0) out vec4 outColor;

const float PI = 3.14159265359;

struct Material {
    uvec4 textureIds;
    vec4 albedo;
    vec4 ambient;
    vec4 emission;
    float roughness;
    float metallic;
    uint emissionTextureId;
    uint _pad;
};

struct Mesh {
    Material material;
    uint transformId;
    uint pipelineId;
    uint meshInfoId;
    uint valid;
    uint localTransformId;
    uint pad1;
    uint pad2;
    uint pad3;
};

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

layout(set = 0, binding = 1) uniform LightCountBuffer {
    uint count;
} lightCountBuffer;

layout(set = 0, binding = 2) readonly buffer LightBuffer {
    Light lights[];
} lightBuffer;

layout(set = 0, binding = 3) readonly buffer LightIndicesBuffer {
    uint lightIndices[];
} tileLightIndices;

layout(set = 0, binding = 4) readonly buffer TransformBuffer {
    Transform transforms[];
} transforms;

layout(set = 0, binding = 5) readonly buffer MeshBuffer {
    Mesh meshes[];
} meshes;

layout(set = 0, binding = 6) uniform sampler2D textureArray[];

layout(set = 0, binding = 7) uniform VsmConfigBuffer {
    VsmConfigGpu vsmConfig;
};

layout(set = 0, binding = 8) readonly buffer VsmProjectionBuffer {
    VsmProjectionData vsmProjections[];
};

layout(set = 0, binding = 9) readonly buffer VsmPageTableBuffer {
    uvec2 vsmPageTable[];
};

layout(set = 0, binding = 10) uniform sampler2D vsmStaticAtlas;
layout(set = 0, binding = 11) uniform sampler2D vsmDynamicAtlas;

#define TILE_WIDTH 16u
#define TILE_HEIGHT 16u
#define MAX_LIGHTS_PER_TILE 60u

float distributionGGX(vec3 N, vec3 H, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float nDotH = max(dot(N, H), 0.0);
    float denom = nDotH * nDotH * (a2 - 1.0) + 1.0;
    return a2 / max(PI * denom * denom, 1e-6);
}

float geometrySchlickGGX(float nDotV, float roughness) {
    float k = (roughness + 1.0) * (roughness + 1.0) / 8.0;
    return nDotV / max(nDotV * (1.0 - k) + k, 1e-6);
}

float geometrySmith(vec3 N, vec3 V, vec3 L, float roughness) {
    return geometrySchlickGGX(max(dot(N, V), 0.0), roughness) *
           geometrySchlickGGX(max(dot(N, L), 0.0), roughness);
}

vec3 fresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(1.0 - clamp(cosTheta, 0.0, 1.0), 5.0);
}

// Triplanar projection eliminates UV stretching on steep highland cliffs
vec3 sampleTriplanar(uint texId, vec3 worldPos, vec3 worldNormal, float scale) {
    vec3 blend = pow(abs(worldNormal), vec3(4.0));
    blend /= max(blend.x + blend.y + blend.z, 1e-4);
    vec3 cx = texture(textureArray[nonuniformEXT(texId)], worldPos.zy * scale).rgb;
    vec3 cy = texture(textureArray[nonuniformEXT(texId)], worldPos.xz * scale).rgb;
    vec3 cz = texture(textureArray[nonuniformEXT(texId)], worldPos.xy * scale).rgb;
    return cx * blend.x + cy * blend.y + cz * blend.z;
}

vec3 applyDetailNormal(vec3 surfaceNormal, vec2 texCoord, uint normalTextureId, float strength) {
    vec3 normal = normalize(surfaceNormal);
    vec3 pDx = dFdx(inWorldPos);
    vec3 pDy = dFdy(inWorldPos);
    vec2 uvDx = dFdx(texCoord);
    vec2 uvDy = dFdy(texCoord);
    float det = uvDx.x * uvDy.y - uvDx.y * uvDy.x;
    if (abs(det) <= 1e-8) return normal;

    vec3 T = (pDx * uvDy.y - pDy * uvDx.y) / det;
    T -= normal * dot(normal, T);
    float tLen2 = dot(T, T);
    if (tLen2 <= 1e-12) return normal;
    T *= inversesqrt(tLen2);
    vec3 B = normalize(cross(normal, T)) * sign(det);
    vec3 tNorm = texture(textureArray[nonuniformEXT(normalTextureId)], texCoord).xyz * 2.0 - 1.0;
    tNorm.xy *= strength;
    return normalize(mat3(T, B, normal) * normalize(tNorm));
}

float sampleVsmShadow(Light light, vec3 toLight, vec3 lightPos, vec3 geomNormal) {
    if (vsmConfig.enabled == 0u || light.vsmId == 0xFFFFFFFFu || light.vsmId >= vsmConfig.activeVsmCount) {
        return 1.0;
    }

    uint mapCount = (light.shadowFlags >> 8) & 0xFFu;
    uint selectedVsmId = 0xFFFFFFFFu;
    vec2 vsmUv = vec2(0.0);
    float vsmNdcZ = 1.0;

    if (light.type == 2u) {
        for (uint level = 0u; level < mapCount; ++level) {
            uint candId = light.vsmId + level;
            if (candId >= vsmConfig.activeVsmCount) break;
            VsmProjectionData candProj = vsmProjections[candId];
            vec2 candUv; float candZ;
            if (projectToVsm(inWorldPos, geomNormal, toLight, candProj, candUv, candZ) &&
                candUv.x >= 0.02 && candUv.x <= 0.98 && candUv.y >= 0.02 && candUv.y <= 0.98) {
                uint dim = vsmConfig.virtualPagesDim;
                uvec2 tPage = vsmToroidalPage(min(uvec2(candUv * float(dim)), uvec2(dim - 1u)), candProj.pageOffsetFlags.xy, dim);
                uvec2 pt = vsmPageTable[candProj.meta.z + tPage.y * dim + tPage.x];
                bool hasPhys = ((pt.x & 0xFFFFu) != VSM_INVALID_PHYS_PAGE) ||
                               (((pt.x & VSM_FLAG_HAS_DYNAMIC) != 0u) && ((pt.y & 0xFFFFu) != VSM_INVALID_PHYS_PAGE));
                if (hasPhys) {
                    selectedVsmId = candId; vsmUv = candUv; vsmNdcZ = candZ; break;
                }
            }
        }
    } else if (light.type == 1u) {
        if (projectToVsm(inWorldPos, geomNormal, toLight, vsmProjections[light.vsmId], vsmUv, vsmNdcZ)) {
            selectedVsmId = light.vsmId;
        }
    } else if (light.type == 0u && mapCount == 6u) {
        uint faceVsmId = light.vsmId + vsmSelectPointFace(inWorldPos - lightPos);
        if (faceVsmId < vsmConfig.activeVsmCount &&
            projectToVsm(inWorldPos, geomNormal, toLight, vsmProjections[faceVsmId], vsmUv, vsmNdcZ)) {
            selectedVsmId = faceVsmId;
        }
    }

    if (selectedVsmId == 0xFFFFFFFFu) return 1.0;

    VsmProjectionData proj = vsmProjections[selectedVsmId];
    uint dim = vsmConfig.virtualPagesDim;
    float virtualRes = float(dim * vsmConfig.pageSize);
    float effBias = vsmEffectiveDepthBias(light.type, vsmNdcZ, proj.shadowParams.z);
    float rotAngle = vsmInterleavedGradientNoise(gl_FragCoord.xy) * 6.2831853;
    mat2 rot = mat2(cos(rotAngle), -sin(rotAngle), sin(rotAngle), cos(rotAngle));

    if (vsmConfig.filterMode == 0u) {
        uvec2 tPage = vsmToroidalPage(min(uvec2(vsmUv * float(dim)), uvec2(dim - 1u)), proj.pageOffsetFlags.xy, dim);
        uvec2 ptEntry = vsmPageTable[proj.meta.z + tPage.y * dim + tPage.x];
        return sampleVsmTap(vsmUv, vsmNdcZ, effBias, vsmConfig, ptEntry, vsmStaticAtlas, vsmDynamicAtlas);
    }

    float filterTexels = clamp(2.25 + proj.shadowParams.x * 16.0, 2.0, 5.0);
    if (vsmConfig.filterMode >= 2u) {
        float searchRadiusUv = clamp(4.0 + proj.shadowParams.x * 48.0, 3.5, 10.0) / virtualRes;
        float blockerSum = 0.0;
        float blockerCount = 0.0;
        for (int b = 0; b < 8; ++b) {
            vec2 tapUv = vsmUv + (rot * VSM_POISSON_16[b * 2]) * searchRadiusUv;
            if (tapUv.x < 0.0 || tapUv.x > 1.0 || tapUv.y < 0.0 || tapUv.y > 1.0) continue;
            uvec2 tPage = vsmToroidalPage(min(uvec2(tapUv * float(dim)), uvec2(dim - 1u)), proj.pageOffsetFlags.xy, dim);
            uvec2 ptEntry = vsmPageTable[proj.meta.z + tPage.y * dim + tPage.x];
            float d = fetchVsmPhysicalDepth(tapUv, vsmConfig, ptEntry, vsmStaticAtlas, vsmDynamicAtlas);
            if (d >= 0.0 && (vsmNdcZ + effBias < d)) {
                blockerSum += d;
                blockerCount += 1.0;
            }
        }
        if (blockerCount < 0.5) return 1.0;
        float avgBlocker = blockerSum / blockerCount;
        float deltaDepth = max(avgBlocker - vsmNdcZ, 0.0);
        float penumbraFactor = (light.type == 2u)
            ? clamp(deltaDepth * 140.0, 0.0, 1.0)
            : clamp(deltaDepth / max(vsmNdcZ, 0.002), 0.0, 1.0);
        filterTexels = mix(1.0, clamp(4.5 + proj.shadowParams.x * 40.0, 4.0, 7.5), penumbraFactor);
    }

    float filterRadiusUv = filterTexels / virtualRes;
    float sum = 0.0;
    for (int tap = 0; tap < 16; ++tap) {
        vec2 tapUv = clamp(vsmUv + (rot * VSM_POISSON_16[tap]) * filterRadiusUv, vec2(0.0), vec2(1.0));
        uvec2 tPage = vsmToroidalPage(min(uvec2(tapUv * float(dim)), uvec2(dim - 1u)), proj.pageOffsetFlags.xy, dim);
        uvec2 ptEntry = vsmPageTable[proj.meta.z + tPage.y * dim + tPage.x];
        sum += sampleVsmTap(tapUv, vsmNdcZ, effBias, vsmConfig, ptEntry, vsmStaticAtlas, vsmDynamicAtlas);
    }
    return sum * (1.0 / 16.0);
}

vec3 evaluateLight(Light light, vec3 normal, vec3 geomNormal, vec3 viewDir,
                   vec3 albedo, float roughness) {
    Transform lt = transforms.transforms[light.transformId];
    vec3 lightPos = lt.position.xyz;
    vec3 lightDir = normalize((lt.model * vec4(0.0, 0.0, -1.0, 0.0)).xyz);

    vec3 toLight;
    float attenuation = 1.0;
    if (light.type == 2u) {
        toLight = normalize(-lightDir);
    } else {
        vec3 fromLight = inWorldPos - lightPos;
        float dist = length(fromLight);
        if (dist >= light.params.x) return vec3(0.0);
        toLight = -normalize(fromLight);
        float rangeFalloff = 1.0 - smoothstep(0.0, light.params.x, dist);
        attenuation = rangeFalloff * rangeFalloff / (1.0 + 0.09 * dist + 0.032 * dist * dist);
        if (light.type == 1u) {
            float coneCos = dot(normalize(fromLight), lightDir);
            attenuation *= smoothstep(light.params.z, light.params.y, coneCos);
        }
    }

    float nDotL = max(dot(normal, toLight), 0.0);
    float nDotV = max(dot(normal, viewDir), 0.0);
    if (nDotL <= 0.0 || nDotV <= 0.0) return vec3(0.0);

    float shadow = sampleVsmShadow(light, toLight, lightPos, geomNormal);
    vec3 H = normalize(toLight + viewDir);
    vec3 F = fresnelSchlick(max(dot(H, viewDir), 0.0), vec3(0.04));
    float D = distributionGGX(normal, H, roughness);
    float G = geometrySmith(normal, viewDir, toLight, roughness);

    vec3 specular = (D * G * F) / max(4.0 * nDotV * nDotL, 1e-5);
    vec3 diffuse = (1.0 - F) * albedo / PI;
    vec3 radiance = light.color.rgb * light.color.a * attenuation * shadow;
    return (diffuse + specular) * radiance * nDotL;
}

void main() {
    Material material = meshes.meshes[inInstanceId].material;
    vec3 geomNormal = normalize(inWorldNormal);
    float slope = 1.0 - clamp(geomNormal.y, 0.0, 1.0);

    // 4-Layer Biome Splat Weights from vertex color + slope-driven rock cliff override
    vec4 w = max(inColor, vec4(0.0));
    float cliffMask = smoothstep(0.16, 0.36, slope);
    w.a = max(w.a, cliffMask * 1.4);
    float wSum = max(w.r + w.g + w.b + w.a, 1e-4);
    w /= wSum;

    vec2 uvFine  = inWorldPos.xz * 0.28;
    vec2 uvMacro = inWorldPos.xz * 0.045;

    // Sample all 4 Lu::ProcTex biome layers (Triplanar for Highland Cliff Rock!)
    vec3 cMeadow = (material.textureIds.x != 0xffffffffu)
        ? texture(textureArray[nonuniformEXT(material.textureIds.x)], uvFine).rgb
        : vec3(0.24, 0.38, 0.14);
    vec3 cMoss = (material.textureIds.y != 0xffffffffu)
        ? texture(textureArray[nonuniformEXT(material.textureIds.y)], uvFine).rgb
        : vec3(0.15, 0.28, 0.10);
    vec3 cDirt = (material.textureIds.z != 0xffffffffu)
        ? texture(textureArray[nonuniformEXT(material.textureIds.z)], uvFine).rgb
        : vec3(0.32, 0.24, 0.16);
    vec3 cRock = (material.textureIds.w != 0xffffffffu)
        ? sampleTriplanar(material.textureIds.w, inWorldPos, geomNormal, 0.22)
        : vec3(0.38, 0.37, 0.35);

    // Height-weighted splat sharpening (crevice transitions between rock, moss, turf & dirt)
    vec4 hEst = vec4(
        dot(cMeadow, vec3(0.3, 0.6, 0.1)),
        dot(cMoss,   vec3(0.3, 0.6, 0.1)),
        dot(cDirt,   vec3(0.4, 0.4, 0.2)),
        dot(cRock,   vec3(0.33))
    );
    vec4 hw = w + hEst * 0.24 * w;
    float maxHw = max(max(hw.r, hw.g), max(hw.b, hw.a)) - 0.18;
    hw = max(hw - vec4(maxHw), vec4(0.0));
    hw /= max(hw.r + hw.g + hw.b + hw.a, 1e-4);

    vec3 albedo = cMeadow * hw.r + cMoss * hw.g + cDirt * hw.b + cRock * hw.a;

    // Subtle macro world-space color variation to eliminate far-distance tiling repetition
    float macroVar = 0.86 + 0.28 * atmoFbm(uvMacro * 2.2);
    albedo *= macroVar * material.albedo.rgb;

    // High-altitude snow dusting on peaks
    float snowMask = smoothstep(14.0, 21.0, inWorldPos.y) * smoothstep(0.32, 0.12, slope);
    albedo = mix(albedo, vec3(0.84, 0.88, 0.92), snowMask * 0.72);

    float roughness = clamp(0.86 * hw.r + 0.92 * hw.g + 0.88 * hw.b + 0.78 * hw.a - snowMask * 0.18, 0.35, 0.96);

    vec3 normal = geomNormal;
    if (material.emissionTextureId != 0xffffffffu) {
        normal = applyDetailNormal(geomNormal, uvFine, material.emissionTextureId, mix(0.65, 1.15, hw.a));
    }

    vec3 viewDir = normalize(camera.camPos.xyz - inWorldPos);

    // Synchronize hemisphere ambient & aerial perspective with primary directional sun light
    vec3 sunDir   = normalize(vec3(0.55, 0.42, 0.45));
    vec3 sunColor = vec3(1.0, 0.92, 0.78);
    float bestI = -1.0;
    uint nAll = min(lightCountBuffer.count, 32u);
    for (uint i = 0u; i < nAll; ++i) {
        Light l = lightBuffer.lights[i];
        if (l.type == 2u && l.color.a > bestI && l.transformId < transforms.transforms.length()) {
            bestI = l.color.a;
            vec3 fwd = normalize((transforms.transforms[l.transformId].model * vec4(0.0, 0.0, -1.0, 0.0)).xyz);
            sunDir = normalize(-fwd);
            sunColor = l.color.rgb;
        }
    }

    vec3 hemiAmb = evaluateHemisphereAmbient(normal, sunDir, sunColor, 1.0);
    vec3 color = albedo * (hemiAmb + material.ambient.rgb * 0.22);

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
        color += evaluateLight(lightBuffer.lights[lightIndex], normal, geomNormal, viewDir, albedo, roughness);
    }

    color = applyAerialPerspective(color, inWorldPos, camera.camPos.xyz, sunDir, sunColor, 55.0, 260.0);
    outColor = vec4(atmoTonemapACES(color), 1.0);
}
