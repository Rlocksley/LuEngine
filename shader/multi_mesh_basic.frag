#version 460
#extension GL_EXT_nonuniform_qualifier : require
#include "shadow_common.glsl"
#include "lod_common.glsl"

layout(location = 0) in vec3 inWorldNormal;
layout(location = 1) in vec4 inColor;
layout(location = 2) in vec2 inTexCoord;
layout(location = 3) flat in vec4 inMaterialAlbedo;
layout(location = 4) flat in vec4 inMaterialAmbient;
layout(location = 5) in vec3 inWorldPos;
layout(location = 6) flat in vec4 inMaterialEmission;
layout(location = 7) flat in uvec4 inTextureIds;
layout(location = 8) flat in uint inEmissionTextureId;
layout(location = 9) flat in vec2 inRoughnessMetallic;
layout(location = 10) flat in uint inMultiMeshId;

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

layout(set = 0, binding = 7) uniform sampler2D textureArray[];

layout(set = 0, binding = 11) uniform ShadowConfigBuffer {
    ShadowConfigGpu shadowConfig;
};

layout(set = 0, binding = 12) readonly buffer ShadowLightBuffer {
    ShadowLightData shadowLights[];
};

layout(set = 0, binding = 13) readonly buffer ShadowMatrixBuffer {
    mat4 shadowMatrices[];
};

layout(set = 0, binding = 14) uniform sampler2DShadow shadowAtlas;
#include "shadow_sample.glsl"

layout(set = 0, binding = 16) uniform LodConfigBuffer {
    LodConfigGpu lodConfig;
};

layout(set = 0, binding = 17, std430) readonly buffer MultiMeshLodStateBuffer {
    uint states[];
} multiMeshLodStates;

#define TILE_WIDTH 16u
#define TILE_HEIGHT 16u
#define MAX_LIGHTS_PER_TILE 60u

vec3 evaluateLight(Light light, vec3 normal, vec3 viewDirection, float roughness) {
    Transform lightTransform = transforms.transforms[light.transformId];
    vec3 lightPosition = lightTransform.position.xyz;
    vec3 lightDirection = normalize((lightTransform.model * vec4(0.0, 0.0, -1.0, 0.0)).xyz);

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
            float cone = smoothstep(light.params.z, light.params.y, coneCosine);
            attenuation *= cone;
        }
    }

    float diffuseFactor = max(dot(normal, toLight), 0.0);
    vec3 halfwayDirection = normalize(toLight + viewDirection);
    float shininess = mix(128.0, 4.0, clamp(roughness, 0.0, 1.0));
    float specularFactor = pow(max(dot(normal, halfwayDirection), 0.0), shininess);

    vec3 diffuse = diffuseFactor * light.color.rgb;
    vec3 specular = specularFactor * light.color.rgb * 0.2;

    vec3 geomNormal = normalize(inWorldNormal);
    float viewDepth = length(inWorldPos - camera.camPos.xyz);
    float shadow = evaluateShadow(light.shadowIndex, inWorldPos, geomNormal, lightPosition, lightDirection, viewDepth);

    return (diffuse + specular) * light.color.a * attenuation * shadow;
}

vec3 applyNormalMap(vec3 surfaceNormal, vec2 texCoord, uint normalTextureId) {
    vec3 normal = normalize(surfaceNormal);
    vec3 positionDx = dFdx(inWorldPos);
    vec3 positionDy = dFdy(inWorldPos);
    vec2 texCoordDx = dFdx(texCoord);
    vec2 texCoordDy = dFdy(texCoord);
    float uvDeterminant = texCoordDx.x * texCoordDy.y - texCoordDx.y * texCoordDy.x;
    if (abs(uvDeterminant) <= 1e-8) {
        return normal;
    }

    vec3 tangent = (positionDx * texCoordDy.y - positionDy * texCoordDx.y) / uvDeterminant;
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
    vec3 normal = normalize(inWorldNormal);
    if (inTextureIds.y != 0xffffffffu) {
        normal = applyNormalMap(normal, inTexCoord, inTextureIds.y);
    }

    float roughness = inRoughnessMetallic.x;
    if (inTextureIds.z != 0xffffffffu) {
        roughness = texture(textureArray[nonuniformEXT(inTextureIds.z)], inTexCoord).r;
    }

    vec3 viewDirection = normalize(camera.camPos.xyz - inWorldPos);
    vec3 lighting = inMaterialAmbient.rgb;

    if (lightCountBuffer.count == 0u) {
        // Fallback directional light when no Light entities are present in the scene.
        vec3 L = normalize(vec3(1.0, 1.0, 1.0));
        float ndl = max(dot(normal, L), 0.0);
        vec3 H = normalize(L + viewDirection);
        float spec = pow(max(dot(normal, H), 0.0), 32.0) * 0.18;
        lighting += (ndl + spec) * 0.85;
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
            lighting += evaluateLight(
                lightBuffer.lights[lightIndex], normal, viewDirection, roughness);
        }
    }

    vec4 surfaceColor = inColor * inMaterialAlbedo;
    if (inTextureIds.x != 0xffffffffu) {
        surfaceColor *= texture(textureArray[nonuniformEXT(inTextureIds.x)], inTexCoord);
    }

    vec3 emission = inMaterialEmission.rgb;
    if (inEmissionTextureId != 0xffffffffu) {
        emission *= texture(textureArray[nonuniformEXT(inEmissionTextureId)], inTexCoord).rgb;
    }

    vec3 color = surfaceColor.rgb * lighting + emission;
    if ((lodConfig.flags & LOD_CONFIG_FLAG_DEBUG_COLORIZE) != 0u) {
        uint activeLod = multiMeshLodStates.states[inMultiMeshId] & 0xFu;
        vec3 dbg = lodDebugColor(activeLod);
        float luma = max(dot(color, vec3(0.2126, 0.7152, 0.0722)), 0.15);
        color = mix(color, dbg * clamp(luma * 1.4, 0.25, 1.35), 0.75);
    }

    outColor = vec4(color, surfaceColor.a);
}
