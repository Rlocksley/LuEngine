#version 460
#extension GL_EXT_nonuniform_qualifier : require
#include "shadow_common.glsl"
#include "atmosphere_common.glsl"
#include "lod_common.glsl"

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
    uint shadowIndex;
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

layout(set = 0, binding = 7) uniform ShadowConfigBuffer {
    ShadowConfigGpu shadowConfig;
};

layout(set = 0, binding = 8) readonly buffer ShadowLightBuffer {
    ShadowLightData shadowLights[];
};

layout(set = 0, binding = 9) readonly buffer ShadowMatrixBuffer {
    mat4 shadowMatrices[];
};

layout(set = 0, binding = 10) uniform sampler2DShadow shadowAtlas;
#include "shadow_sample.glsl"

layout(set = 0, binding = 12) uniform LodConfigBuffer {
    LodConfigGpu lodConfig;
};

layout(set = 0, binding = 13) readonly buffer MeshLodStateBuffer {
    uint states[];
} meshLodStates;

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

float sampleShadow(Light light, vec3 lightDir, vec3 lightPosition, vec3 geomNormal) {
    float viewDepth = length(inWorldPos - camera.camPos.xyz);
    return evaluateShadow(light.shadowIndex, inWorldPos, geomNormal, lightPosition, lightDir, viewDepth);
}

vec3 evaluateLight(Light light, vec3 normal, vec3 geomNormal, vec3 viewDir,
                   vec3 albedo, float metallic, float roughness, float translucency) {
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

    float shadow = sampleShadow(light, lightDir, lightPos, geomNormal);
    vec3 radiance = light.color.rgb * light.color.a * attenuation * shadow;

    float nDotL = max(dot(normal, toLight), 0.0);
    float nDotV = max(dot(normal, viewDir), 0.0);
    vec3 direct = vec3(0.0);

    if (nDotL > 0.0 && nDotV > 0.0) {
        vec3 H = normalize(toLight + viewDir);
        vec3 F0 = mix(vec3(0.04), albedo, metallic);
        vec3 F = fresnelSchlick(max(dot(H, viewDir), 0.0), F0);
        float D = distributionGGX(normal, H, roughness);
        float G = geometrySmith(normal, viewDir, toLight, roughness);
        vec3 specular = (D * G * F) / max(4.0 * nDotV * nDotL, 1e-5);
        vec3 diffuse = (1.0 - F) * (1.0 - metallic) * albedo / PI;
        direct = (diffuse + specular) * radiance * nDotL;
    }

    // Backlit Foliage Subsurface Scattering (warm transmitted sunlight through thin leaves)
    if (translucency > 0.02) {
        vec3 backLightDir = normalize(toLight + normal * 0.35);
        float backScatter = pow(clamp(dot(viewDir, -backLightDir), 0.0, 1.0), 3.5);
        float wrapDiff = max(0.0, dot(-normal, toLight) * 0.5 + 0.5) * 0.35;
        vec3 sssTint = albedo * vec3(1.18, 1.24, 0.72);
        direct += sssTint * radiance * translucency * (backScatter * 0.85 + wrapDiff);
    }

    return direct;
}

vec3 applyNormalMap(vec3 surfaceNormal, vec2 texCoord, uint normalTextureId) {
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
    return normalize(mat3(T, B, normal) * tNorm);
}

void main() {
    Material material = meshes.meshes[inInstanceId].material;

    vec4 surfaceColor = vec4(inColor.rgb, inColor.a) * material.albedo;
    if (material.textureIds.x != 0xffffffffu) {
        surfaceColor *= texture(textureArray[nonuniformEXT(material.textureIds.x)], inTexCoord);
    }
    if (surfaceColor.a < 0.42) {
        discard;
    }

    vec3 geomNormal = normalize(inWorldNormal);
    if (!gl_FrontFacing) {
        geomNormal = -geomNormal;
    }
    vec3 normal = geomNormal;
    if (material.textureIds.y != 0xffffffffu) {
        normal = applyNormalMap(geomNormal, inTexCoord, material.textureIds.y);
    }

    float roughness = clamp(material.roughness, 0.045, 1.0);
    float ao = 1.0;
    float translucency = 0.0;
    if (material.textureIds.z != 0xffffffffu) {
        vec4 ormth = texture(textureArray[nonuniformEXT(material.textureIds.z)], inTexCoord);
        roughness    = clamp(ormth.r, 0.045, 1.0);
        ao           = clamp(ormth.g, 0.15, 1.0);
        translucency = ormth.b;
    }
    float metallic = clamp(material.metallic, 0.0, 1.0);
    if (material.textureIds.w != 0xffffffffu) {
        metallic = clamp(texture(textureArray[nonuniformEXT(material.textureIds.w)], inTexCoord).r, 0.0, 1.0);
    }

    vec3 albedo = surfaceColor.rgb;
    vec3 viewDir = normalize(camera.camPos.xyz - inWorldPos);

    // Find primary directional sun light for synchronized hemisphere ambient & aerial perspective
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

    vec3 emission = material.emission.rgb;
    if (material.emissionTextureId != 0xffffffffu) {
        emission *= texture(textureArray[nonuniformEXT(material.emissionTextureId)], inTexCoord).rgb;
    }

    vec3 hemiAmb = evaluateHemisphereAmbient(normal, sunDir, sunColor, ao);
    vec3 color = albedo * (hemiAmb + material.ambient.rgb * 0.25) + emission;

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
            albedo, metallic, roughness, translucency
        );
    }

    // Unified aerial perspective horizon fog + filmic tonemapping
    color = applyAerialPerspective(color, inWorldPos, camera.camPos.xyz, sunDir, sunColor, 48.0, 260.0);
    vec3 mapped = atmoTonemapACES(color);
    if ((lodConfig.flags & LOD_CONFIG_FLAG_DEBUG_COLORIZE) != 0u) {
        uint activeLod = meshLodStates.states[inInstanceId] & 0xFu;
        vec3 dbg = lodDebugColor(activeLod);
        float luma = max(dot(mapped, vec3(0.2126, 0.7152, 0.0722)), 0.15);
        mapped = mix(mapped, dbg * clamp(luma * 1.4, 0.25, 1.35), 0.75);
    }
    outColor = vec4(mapped, 1.0);
}
