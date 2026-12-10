#version 460

layout(location = 0) in vec3 inWorldNormal;
layout(location = 1) in vec3 inColor;
layout(location = 2) in float inHeight01;
layout(location = 3) in float inRootAo;
layout(location = 4) in vec3 inWorldPos;
layout(location = 5) in float inGust;
layout(location = 6) in float inMidrib;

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
    uint pad0;
    uint pad1;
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

#define TILE_WIDTH 16u
#define TILE_HEIGHT 16u
#define MAX_LIGHTS_PER_TILE 60u

vec3 shadeFoliageLight(vec3 L, vec3 lightColor, float intensity,
                       vec3 N, vec3 V, vec3 albedo, vec3 sssColor) {
    vec3 H = normalize(L + V);
    float ndl = clamp((dot(N, L) + 0.35) / 1.35, 0.0, 1.0);
    float spec = pow(max(dot(N, H), 0.0), 28.0) * (0.18 + 0.25 * inMidrib) * smoothstep(0.15, 0.85, inHeight01);
    float sss = pow(max(dot(V, -L), 0.0), 3.5) * smoothstep(0.15, 1.0, inHeight01) * 0.55;
    return (albedo * ndl * 0.95 + spec + sssColor * sss) * lightColor * intensity;
}

void main() {
    vec3 N = normalize(inWorldNormal);
    if (!gl_FrontFacing) N = -N;

    vec3 V = normalize(camera.camPos.xyz - inWorldPos);

    float ao = mix(inRootAo, 1.0, smoothstep(0.0, 0.72, inHeight01));
    ao *= mix(1.0, 0.88, inGust * (1.0 - inHeight01));

    vec3 rootTint = inColor * vec3(0.38, 0.52, 0.26);
    vec3 tipTint  = inColor * vec3(1.18, 1.24, 0.68);
    vec3 albedo = mix(rootTint, tipTint, smoothstep(0.0, 0.95, inHeight01));
    albedo *= mix(0.92, 1.06, inMidrib);

    vec3 skyAmbient = mix(vec3(0.08, 0.11, 0.06), vec3(0.18, 0.26, 0.30), N.y * 0.5 + 0.5);
    vec3 sssColor = vec3(0.42, 0.62, 0.12);
    vec3 lit = albedo * skyAmbient;

    if (lightCountBuffer.count == 0u) {
        // Fallback warm sun when scene has no Light entities.
        lit += shadeFoliageLight(
            normalize(vec3(0.55, 0.72, 0.42)),
            vec3(1.05, 0.98, 0.84), 1.0, N, V, albedo, sssColor);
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
            lit += shadeFoliageLight(
                toLight, light.color.rgb, light.color.a * attenuation, N, V, albedo, sssColor);
        }
    }

    outColor = vec4(lit * ao, 1.0);
}
