#version 460
#extension GL_EXT_nonuniform_qualifier : require
#include "vsm_sample.glsl"
#include "lod_common.glsl"

layout(location = 0) in vec3 inWorldNormal;
layout(location = 1) in vec4 inColor;
layout(location = 2) in vec2 inTexCoord;
layout(location = 3) flat in uint inInstanceId;
layout(location = 4) in vec3 inWorldPos;
layout(location = 5) flat in float inLodFade;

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
    uint localTransformId;   // MeshTransform slot, 0 = identity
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

layout(set = 0, binding = 12) uniform LodConfigBuffer {
    LodConfigGpu lodConfig;
};

layout(set = 0, binding = 13) readonly buffer MeshLodStateBuffer {
    uint states[];
} meshLodStates;

#define TILE_WIDTH 16u
#define TILE_HEIGHT 16u
#define MAX_LIGHTS_PER_TILE 60u

float distributionGGX(vec3 normal, vec3 halfwayDirection, float roughness) {
    float alpha = roughness * roughness;
    float alphaSquared = alpha * alpha;
    float nDotH = max(dot(normal, halfwayDirection), 0.0);
    float denominator = nDotH * nDotH * (alphaSquared - 1.0) + 1.0;
    return alphaSquared / max(PI * denominator * denominator, 1e-6);
}

float geometrySchlickGGX(float nDotDirection, float roughness) {
    float k = (roughness + 1.0) * (roughness + 1.0) / 8.0;
    return nDotDirection / max(nDotDirection * (1.0 - k) + k, 1e-6);
}

float geometrySmith(vec3 normal, vec3 viewDirection, vec3 lightDirection, float roughness) {
    return geometrySchlickGGX(max(dot(normal, viewDirection), 0.0), roughness) *
        geometrySchlickGGX(max(dot(normal, lightDirection), 0.0), roughness);
}

vec3 fresnelSchlick(float cosine, vec3 f0) {
    return f0 + (1.0 - f0) * pow(1.0 - clamp(cosine, 0.0, 1.0), 5.0);
}

vec3 evaluateLight(
    Light light,
    vec3 normal,
    vec3 viewDirection,
    vec3 albedo,
    float metallic,
    float roughness
) {
    Transform lightTransform = transforms.transforms[light.transformId];
    vec3 lightPosition = lightTransform.position.xyz;
    vec3 lightDirection = normalize(
        (lightTransform.model * vec4(0.0, 0.0, -1.0, 0.0)).xyz);

    vec3 toLight;
    float attenuation = 1.0;
    if (light.type == 2u) {
        toLight = normalize(-lightDirection);
    } else {
        vec3 fromLight = inWorldPos - lightPosition;
        float distanceToLight = length(fromLight);
        if (distanceToLight >= light.params.x) {
            return vec3(0.0);
        }

        toLight = -normalize(fromLight);
        float rangeFalloff = 1.0 - smoothstep(0.0, light.params.x, distanceToLight);
        attenuation = rangeFalloff * rangeFalloff /
            (1.0 + 0.09 * distanceToLight + 0.032 * distanceToLight * distanceToLight);

        if (light.type == 1u) {
            float coneCosine = dot(normalize(fromLight), lightDirection);
            attenuation *= smoothstep(light.params.z, light.params.y, coneCosine);
        }
    }

    float nDotL = max(dot(normal, toLight), 0.0);
    float nDotV = max(dot(normal, viewDirection), 0.0);
    if (nDotL <= 0.0 || nDotV <= 0.0) {
        return vec3(0.0);
    }

    vec3 halfwayDirection = normalize(toLight + viewDirection);
    vec3 f0 = mix(vec3(0.04), albedo, metallic);
    vec3 fresnel = fresnelSchlick(max(dot(halfwayDirection, viewDirection), 0.0), f0);
    float distribution = distributionGGX(normal, halfwayDirection, roughness);
    float geometry = geometrySmith(normal, viewDirection, toLight, roughness);

    vec3 specular = (distribution * geometry * fresnel) /
        max(4.0 * nDotV * nDotL, 1e-5);
    vec3 diffuseWeight = (1.0 - fresnel) * (1.0 - metallic);
    vec3 diffuse = diffuseWeight * albedo / PI;

    float shadow = 1.0;
    if (vsmConfig.enabled != 0u && light.vsmId != 0xFFFFFFFFu && light.vsmId < vsmConfig.activeVsmCount) {
        uint mapCount = (light.shadowFlags >> 8) & 0xFFu;
        uint selectedVsmId = 0xFFFFFFFFu;
        vec2 vsmUv = vec2(0.0);
        float vsmNdcZ = 1.0;
        vec3 geomNormal = normalize(inWorldNormal);

        if (light.type == 2u) {
            // Directional Clipmaps: pick finest covering level whose page is resident
            for (uint level = 0u; level < mapCount; ++level) {
                uint candId = light.vsmId + level;
                if (candId >= vsmConfig.activeVsmCount) break;
                VsmProjectionData candProj = vsmProjections[candId];
                vec2 candUv;
                float candZ;
                if (projectToVsm(inWorldPos, geomNormal, toLight, candProj, candUv, candZ)) {
                    if (candUv.x >= 0.02 && candUv.x <= 0.98 && candUv.y >= 0.02 && candUv.y <= 0.98) {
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
        } else if (light.type == 1u) {
            VsmProjectionData candProj = vsmProjections[light.vsmId];
            if (projectToVsm(inWorldPos, geomNormal, toLight, candProj, vsmUv, vsmNdcZ)) {
                selectedVsmId = light.vsmId;
            }
        } else if (light.type == 0u && mapCount == 6u) {
            uint face = vsmSelectPointFace(inWorldPos - lightPosition);
            uint faceVsmId = light.vsmId + face;
            if (faceVsmId < vsmConfig.activeVsmCount) {
                VsmProjectionData candProj = vsmProjections[faceVsmId];
                if (projectToVsm(inWorldPos, geomNormal, toLight, candProj, vsmUv, vsmNdcZ)) {
                    selectedVsmId = faceVsmId;
                }
            }
        }

        if (selectedVsmId != 0xFFFFFFFFu) {
            VsmProjectionData proj = vsmProjections[selectedVsmId];
            uint dim = vsmConfig.virtualPagesDim;
            float virtualRes = float(dim * vsmConfig.pageSize);
            float rotAngle = vsmInterleavedGradientNoise(gl_FragCoord.xy) * 6.2831853;
            float s = sin(rotAngle);
            float c = cos(rotAngle);
            mat2 rot = mat2(c, -s, s, c);

            if (vsmConfig.filterMode == 0u) {
                // 1-tap crisp lookup
                uvec2 vPage = min(uvec2(vsmUv * float(dim)), uvec2(dim - 1u));
                uvec2 tPage = vsmToroidalPage(vPage, proj.pageOffsetFlags.xy, dim);
                uvec2 ptEntry = vsmPageTable[proj.meta.z + tPage.y * dim + tPage.x];
                shadow = sampleVsmTap(vsmUv, vsmNdcZ, proj.shadowParams.z, vsmConfig, ptEntry, vsmStaticAtlas, vsmDynamicAtlas);
            } else {
                float filterTexels = clamp(2.25 + proj.shadowParams.x * 16.0, 2.0, 5.0);
                bool earlyLit = false;

                // Phase 11.2: SMRT / Variable-Penumbra PCSS contact-hardening blocker search
                if (vsmConfig.filterMode >= 2u) {
                    float searchRadiusUv = clamp(4.0 + proj.shadowParams.x * 48.0, 3.5, 10.0) / virtualRes;
                    float blockerSum = 0.0;
                    float blockerCount = 0.0;
                    for (int b = 0; b < 8; ++b) {
                        vec2 tapUv = vsmUv + (rot * VSM_POISSON_16[b * 2]) * searchRadiusUv;
                        if (tapUv.x < 0.0 || tapUv.x > 1.0 || tapUv.y < 0.0 || tapUv.y > 1.0) continue;
                        uvec2 vPage = min(uvec2(tapUv * float(dim)), uvec2(dim - 1u));
                        uvec2 tPage = vsmToroidalPage(vPage, proj.pageOffsetFlags.xy, dim);
                        uvec2 ptEntry = vsmPageTable[proj.meta.z + tPage.y * dim + tPage.x];
                        float d = fetchVsmPhysicalDepth(tapUv, vsmConfig, ptEntry, vsmStaticAtlas, vsmDynamicAtlas);
                        if (d >= 0.0 && (vsmNdcZ + proj.shadowParams.z < d)) {
                            blockerSum += d;
                            blockerCount += 1.0;
                        }
                    }
                    if (blockerCount < 0.5) {
                        shadow = 1.0;
                        earlyLit = true;
                    } else {
                        float avgBlocker = blockerSum / blockerCount;
                        float deltaDepth = max(avgBlocker - vsmNdcZ, 0.0);
                        float penumbraFactor = (light.type == 2u)
                            ? clamp(deltaDepth * 140.0, 0.0, 1.0)
                            : clamp(deltaDepth / max(vsmNdcZ, 0.002), 0.0, 1.0);
                        // Razor-sharp contact shadow (~1.0 texel) -> wide soft penumbra (~6.5 texels)
                        filterTexels = mix(1.0, clamp(4.5 + proj.shadowParams.x * 40.0, 4.0, 7.5), penumbraFactor);
                    }
                }

                if (!earlyLit) {
                    float filterRadiusUv = filterTexels / virtualRes;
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
                        sum += sampleVsmTap(tapUv, vsmNdcZ, proj.shadowParams.z, vsmConfig, ptEntry, vsmStaticAtlas, vsmDynamicAtlas);
                    }
                    shadow = sum * (1.0 / 16.0);
                }
            }

            // Smooth distance fade for local lights
            if (light.type != 2u) {
                float camDist = length(inWorldPos - camera.camPos.xyz);
                float maxDist = max(proj.lightPosAndMaxDist.w, 1.0);
                float fade = smoothstep(maxDist * 0.85, maxDist, camDist);
                shadow = mix(shadow, 1.0, fade);
            }
        }
    }

    vec3 radiance = light.color.rgb * light.color.a * attenuation * shadow;
    return (diffuse + specular) * radiance * nDotL;
}

vec3 applyNormalMap(vec3 surfaceNormal, vec2 texCoord, uint normalTextureId) {
    vec3 normal = normalize(surfaceNormal);
    vec3 positionDx = dFdx(inWorldPos);
    vec3 positionDy = dFdy(inWorldPos);
    vec2 texCoordDx = dFdx(texCoord);
    vec2 texCoordDy = dFdy(texCoord);
    float uvDeterminant = texCoordDx.x * texCoordDy.y -
        texCoordDx.y * texCoordDy.x;
    if (abs(uvDeterminant) <= 1e-8) {
        return normal;
    }

    vec3 tangent = (positionDx * texCoordDy.y - positionDy * texCoordDx.y) /
        uvDeterminant;
    tangent -= normal * dot(normal, tangent);
    float tangentLengthSquared = dot(tangent, tangent);
    if (tangentLengthSquared <= 1e-12) {
        return normal;
    }
    tangent *= inversesqrt(tangentLengthSquared);
    vec3 bitangent = normalize(cross(normal, tangent)) * sign(uvDeterminant);
    vec3 tangentNormal = texture(
        textureArray[nonuniformEXT(normalTextureId)], texCoord).xyz * 2.0 - 1.0;
    return normalize(mat3(tangent, bitangent, normal) * tangentNormal);
}

void main() {
    if (lodShouldDiscardCrossFade(gl_FragCoord.xy, inLodFade)) {
        discard;
    }
    Material material = meshes.meshes[inInstanceId].material;
    vec3 normal = normalize(inWorldNormal);
    if (material.textureIds.y != 0xffffffffu) {
        normal = applyNormalMap(normal, inTexCoord, material.textureIds.y);
    }
    vec3 viewDirection = normalize(camera.camPos.xyz - inWorldPos);
    vec4 surfaceColor = vec4(inColor.rgb, inColor.a) * material.albedo;
    if (material.textureIds.x != 0xffffffffu) {
        surfaceColor *= texture(
            textureArray[nonuniformEXT(material.textureIds.x)],
            inTexCoord);
    }
    vec3 albedo = surfaceColor.rgb;
    float metallic = clamp(material.metallic, 0.0, 1.0);
    float roughness = clamp(material.roughness, 0.045, 1.0);
    if (material.textureIds.z != 0xffffffffu) {
        roughness = clamp(
            texture(textureArray[nonuniformEXT(material.textureIds.z)], inTexCoord).r,
            0.045,
            1.0);
    }
    if (material.textureIds.w != 0xffffffffu) {
        metallic = clamp(
            texture(textureArray[nonuniformEXT(material.textureIds.w)], inTexCoord).r,
            0.0,
            1.0);
    }

    vec3 emission = material.emission.rgb;
    if (material.emissionTextureId != 0xffffffffu) {
        emission *= texture(
            textureArray[nonuniformEXT(material.emissionTextureId)], inTexCoord).rgb;
    }
    vec3 color = albedo * material.ambient.rgb + emission;
    uint px = uint(gl_FragCoord.x);
    uint py = uint(gl_FragCoord.y);
    uint tilesX = (uint(camera.screenSize.x) + TILE_WIDTH - 1u) / TILE_WIDTH;
    uint tileX = px / TILE_WIDTH;
    uint tileY = py / TILE_HEIGHT;
    uint tileIndex = tileY * tilesX + tileX;
    uint entriesPerTile = MAX_LIGHTS_PER_TILE + 1u;
    uint base = tileIndex * entriesPerTile;
    uint count = min(tileLightIndices.lightIndices[base], MAX_LIGHTS_PER_TILE);

    for (uint index = 0u; index < count; ++index) {
        uint lightIndex = tileLightIndices.lightIndices[base + 1u + index];
        if (lightIndex >= lightCountBuffer.count ||
            lightBuffer.lights[lightIndex].transformId >= transforms.transforms.length()) {
            continue;
        }
        color += evaluateLight(
            lightBuffer.lights[lightIndex],
            normal,
            viewDirection,
            albedo,
            metallic,
            roughness
        );
    }

    if ((lodConfig.flags & LOD_CONFIG_FLAG_DEBUG_COLORIZE) != 0u) {
        uint st = meshLodStates.states[inInstanceId];
        uint activeLod = (inLodFade < 0.0) ? ((st >> 4) & 0xFu) : (st & 0xFu);
        vec3 dbg = lodDebugColor(activeLod);
        // Preserve lighting contrast while clearly indicating active LOD (Green/Yellow/Orange/Red)
        float luma = max(dot(color, vec3(0.2126, 0.7152, 0.0722)), 0.15);
        color = mix(color, dbg * clamp(luma * 1.4, 0.25, 1.35), 0.75);
    }

    outColor = vec4(color, surfaceColor.a);
}
