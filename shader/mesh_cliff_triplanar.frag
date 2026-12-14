#version 460
#extension GL_EXT_nonuniform_qualifier : require
#include "vsm_sample.glsl"
#include "atmosphere_common.glsl"

// =============================================================================
// LuEngine Section II Triplanar Cliff & Geological Rock Fragment Shader
// Zero-stretch world-space triplanar PBR projection + Whiteout normal blending
// + macro rock strata break-up + VSM shadows + Rayleigh/Mie aerial perspective.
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

layout(set = 0, binding = 1) uniform LightCountBuffer { uint count; } lightCountBuffer;
layout(set = 0, binding = 2) readonly buffer LightBuffer { Light lights[]; } lightBuffer;
layout(set = 0, binding = 3) readonly buffer LightIndicesBuffer { uint lightIndices[]; } tileLightIndices;
layout(set = 0, binding = 4) readonly buffer TransformBuffer { Transform transforms[]; } transforms;
layout(set = 0, binding = 5) readonly buffer MeshBuffer { Mesh meshes[]; } meshes;
layout(set = 0, binding = 6) uniform sampler2D textureArray[];
layout(set = 0, binding = 7) uniform VsmConfigBuffer { VsmConfigGpu vsmConfig; };
layout(set = 0, binding = 8) readonly buffer VsmProjectionBuffer { VsmProjectionData vsmProjections[]; };
layout(set = 0, binding = 9) readonly buffer VsmPageTableBuffer { uvec2 vsmPageTable[]; };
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

vec4 sampleTriplanarColor(uint texId, vec3 wp, vec3 blend, float scale) {
    vec4 cx = texture(textureArray[nonuniformEXT(texId)], wp.zy * scale);
    vec4 cy = texture(textureArray[nonuniformEXT(texId)], wp.xz * scale);
    vec4 cz = texture(textureArray[nonuniformEXT(texId)], wp.xy * scale);
    return cx * blend.x + cy * blend.y + cz * blend.z;
}

vec3 sampleTriplanarNormal(uint texId, vec3 wp, vec3 geomN, vec3 blend, float scale) {
    vec3 tx = texture(textureArray[nonuniformEXT(texId)], wp.zy * scale).xyz * 2.0 - 1.0;
    vec3 ty = texture(textureArray[nonuniformEXT(texId)], wp.xz * scale).xyz * 2.0 - 1.0;
    vec3 tz = texture(textureArray[nonuniformEXT(texId)], wp.xy * scale).xyz * 2.0 - 1.0;

    // Whiteout triplanar normal swizzle
    vec3 nx = vec3(tx.z * sign(geomN.x), tx.y, tx.x);
    vec3 ny = vec3(ty.x, ty.z * sign(geomN.y), ty.y);
    vec3 nz = vec3(tz.x, tz.y, tz.z * sign(geomN.z));
    return normalize(nx * blend.x + ny * blend.y + nz * blend.z + geomN * 0.35);
}

float sampleVsmShadow(Light light, vec3 toLight, vec3 lightPosition, vec3 geomNormal) {
    float shadow = 1.0;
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
            vec2 candUv;
            float candZ;
            if (projectToVsm(inWorldPos, geomNormal, toLight, candProj, candUv, candZ) &&
                candUv.x >= 0.02 && candUv.x <= 0.98 && candUv.y >= 0.02 && candUv.y <= 0.98) {
                uint dim = vsmConfig.virtualPagesDim;
                uvec2 vPage = min(uvec2(candUv * float(dim)), uvec2(dim - 1u));
                uvec2 tPage = vsmToroidalPage(vPage, candProj.pageOffsetFlags.xy, dim);
                uvec2 pt = vsmPageTable[candProj.meta.z + tPage.y * dim + tPage.x];
                bool hasPhys = ((pt.x & 0xFFFFu) != VSM_INVALID_PHYS_PAGE) ||
                               (((pt.x & VSM_FLAG_HAS_DYNAMIC) != 0u) && ((pt.y & 0xFFFFu) != VSM_INVALID_PHYS_PAGE));
                if (hasPhys) {
                    selectedVsmId = candId;
                    vsmUv = candUv;
                    vsmNdcZ = candZ;
                    break;
                }
            }
        }
    }

    if (selectedVsmId == 0xFFFFFFFFu) return 1.0;

    VsmProjectionData proj = vsmProjections[selectedVsmId];
    uint dim = vsmConfig.virtualPagesDim;
    float effBias = vsmEffectiveDepthBias(light.type, vsmNdcZ, proj.shadowParams.z);

    float virtualRes = float(dim * vsmConfig.pageSize);
    float filterRadiusUv = 2.5 / virtualRes;
    float angle = vsmInterleavedGradientNoise(gl_FragCoord.xy) * 6.28318530718;
    float sA = sin(angle), cA = cos(angle);
    mat2 rot = mat2(cA, -sA, sA, cA);
    float sum = 0.0;
    for (int tap = 0; tap < 16; ++tap) {
        vec2 tapUv = vsmUv + (rot * VSM_POISSON_16[tap]) * filterRadiusUv;
        if (tapUv.x < 0.0 || tapUv.x > 1.0 || tapUv.y < 0.0 || tapUv.y > 1.0) {
            sum += 1.0;
            continue;
        }
        uvec2 vPage = min(uvec2(tapUv * float(dim)), uvec2(dim - 1u));
        uvec2 tPage = vsmToroidalPage(vPage, proj.pageOffsetFlags.xy, dim);
        uvec2 ptEntry = vsmPageTable[proj.meta.z + tPage.y * dim + tPage.x];
        sum += sampleVsmTap(tapUv, vsmNdcZ, effBias, vsmConfig, ptEntry, vsmStaticAtlas, vsmDynamicAtlas);
    }
    shadow = sum * (1.0 / 16.0);
    return shadow;
}

vec3 evaluateLight(Light light, vec3 normal, vec3 geomNormal, vec3 viewDir,
                   vec3 albedo, float metallic, float roughness) {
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
    }

    float shadow = sampleVsmShadow(light, toLight, lightPos, geomNormal);
    vec3 radiance = light.color.rgb * light.color.a * attenuation * shadow;

    float nDotL = max(dot(normal, toLight), 0.0);
    float nDotV = max(dot(normal, viewDir), 0.0);
    if (nDotL <= 0.0 || nDotV <= 0.0) return vec3(0.0);

    vec3 H = normalize(toLight + viewDir);
    vec3 F0 = mix(vec3(0.04), albedo, metallic);
    vec3 F = fresnelSchlick(max(dot(H, viewDir), 0.0), F0);
    float D = distributionGGX(normal, H, roughness);
    float G = geometrySmith(normal, viewDir, toLight, roughness);
    vec3 specular = (D * G * F) / max(4.0 * nDotV * nDotL, 1e-5);
    vec3 diffuse = (1.0 - F) * (1.0 - metallic) * albedo / PI;
    return (diffuse + specular) * radiance * nDotL;
}

void main() {
    Material material = meshes.meshes[inInstanceId].material;
    vec3 geomNormal = normalize(inWorldNormal);
    if (!gl_FrontFacing) geomNormal = -geomNormal;

    // Sharp world-space triplanar blend weights (eliminates UV stretching on sheer cliffs & overhangs!)
    vec3 triBlend = pow(abs(geomNormal), vec3(4.5));
    triBlend /= max(triBlend.x + triBlend.y + triBlend.z, 1e-5);
    const float triScale = 0.24;

    vec3 texAlbedo = vec3(1.0);
    if (material.textureIds.x != 0xffffffffu) {
        vec3 detailCol = sampleTriplanarColor(material.textureIds.x, inWorldPos, triBlend, triScale).rgb;
        vec3 macroCol  = sampleTriplanarColor(material.textureIds.x, inWorldPos + vec3(7.3, 1.9, -4.1), triBlend, triScale * 0.27).rgb;
        texAlbedo = mix(detailCol, detailCol * (0.72 + 0.56 * macroCol), 0.55);
    }

    vec3 normal = geomNormal;
    if (material.textureIds.y != 0xffffffffu) {
        normal = sampleTriplanarNormal(material.textureIds.y, inWorldPos, geomNormal, triBlend, triScale);
    }

    float roughness = clamp(material.roughness, 0.08, 1.0);
    float ao = 1.0;
    if (material.textureIds.z != 0xffffffffu) {
        vec4 ormth = sampleTriplanarColor(material.textureIds.z, inWorldPos, triBlend, triScale);
        roughness = clamp(ormth.r, 0.08, 1.0);
        ao        = clamp(ormth.g, 0.20, 1.0);
    }

    // Subtle sedimentary micro-strata variation in world Y
    float strataVar = 0.90 + 0.14 * sin(inWorldPos.y * 2.8 + sin(inWorldPos.x * 0.35 + inWorldPos.z * 0.35) * 1.4);
    vec3 albedo = texAlbedo * material.albedo.rgb * inColor.rgb * strataVar;
    float metallic = clamp(material.metallic, 0.0, 1.0);
    vec3 viewDir = normalize(camera.camPos.xyz - inWorldPos);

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

    vec3 hemiAmb = evaluateHemisphereAmbient(normal, sunDir, sunColor, ao);
    vec3 color = albedo * (hemiAmb + material.ambient.rgb * 0.22) + material.emission.rgb;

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
        color += evaluateLight(
            lightBuffer.lights[lightIndex],
            normal, geomNormal, viewDir,
            albedo, metallic, roughness
        );
    }

    color = applyAerialPerspective(color, inWorldPos, camera.camPos.xyz, sunDir, sunColor, 55.0, 280.0);
    outColor = vec4(atmoTonemapACES(color), 1.0);
}
