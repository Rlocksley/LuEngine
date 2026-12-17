#version 460
#include "atmosphere_common.glsl"

layout(location = 0) in vec3 inRayDir;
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

layout(set = 0, binding = 1) uniform LightCountBuffer {
    uint count;
} lightCountBuffer;

layout(set = 0, binding = 2) readonly buffer LightBuffer {
    Light lights[];
} lightBuffer;

layout(set = 0, binding = 4) readonly buffer TransformBuffer {
    Transform transforms[];
} transforms;

void main() {
    vec3 rayDir = normalize(inRayDir);

    // Synchronize sky scattering & sun disc automatically with the scene's primary directional light
    vec3 sunDir   = normalize(vec3(0.55, 0.42, 0.45));
    vec3 sunColor = vec3(1.0, 0.92, 0.78);
    float bestIntensity = -1.0;

    uint nLights = min(lightCountBuffer.count, 64u);
    for (uint i = 0u; i < nLights; ++i) {
        Light l = lightBuffer.lights[i];
        if (l.type == 2u && l.color.a > bestIntensity && l.transformId < transforms.transforms.length()) {
            bestIntensity = l.color.a;
            Transform lt = transforms.transforms[l.transformId];
            vec3 lightForward = normalize((lt.model * vec4(0.0, 0.0, -1.0, 0.0)).xyz);
            sunDir   = normalize(-lightForward); // Direction toward the sun in the sky
            sunColor = l.color.rgb;
        }
    }

    vec3 sky = evaluateSkyScattering(rayDir, sunDir, sunColor);
    vec3 sun = evaluateSunDisc(rayDir, sunDir, sunColor);
    vec4 clouds = evaluateProceduralClouds(rayDir, sunDir, sunColor, camera.time);

    // Composite clouds over sky + attenuate sun disc smoothly behind thick clouds
    vec3 hdrColor = mix(sky + sun * (1.0 - clouds.a * 0.85), clouds.rgb, clouds.a);

    // Subtle filmic tone mapping for lush golden-hour & solar highlight roll-off
    outColor = vec4(atmoTonemapACES(hdrColor), 1.0);
}
