#version 460

// =============================================================================
// multi_mesh_fire_spark_fast.frag
//
// Additive twinkling sparks/embers with depth occlusion against SceneDepthMap.
// Pure additive output (alpha = 0 with premultiplied ONE + ONE_MINUS_SRC_ALPHA).
// =============================================================================

layout(location = 0) in vec2 inUV;
layout(location = 1) flat in vec4 inState;     // age01, life, seed, clock
layout(location = 2) flat in vec4 inLook;      // brightness, opacityComp, nearFade, speed2
layout(location = 3) flat in vec3 inTint;
layout(location = 4) in vec3 inLocalPos;
layout(location = 5) in float inViewDepth;

layout(location = 0) out vec4 outColor;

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

layout(set = 0, binding = 8) uniform sampler2D sceneDepth;

vec3 fireRamp(float t) {
    const vec3 c1 = vec3(0.45, 0.02, 0.0);
    const vec3 c2 = vec3(1.00, 0.22, 0.01);
    const vec3 c3 = vec3(1.40, 0.72, 0.14);
    const vec3 c4 = vec3(1.90, 1.55, 0.95);
    vec3 c = mix(c1, c2, smoothstep(0.05, 0.35, t));
    c = mix(c, c3, smoothstep(0.35, 0.70, t));
    c = mix(c, c4, smoothstep(0.70, 1.15, t));
    return c;
}

float reconstructWorldDist(vec2 uv, float depthVal) {
    if (depthVal >= 0.99999) return 1e6;
    vec4 ndc = vec4(uv * 2.0 - 1.0, depthVal, 1.0);
    vec4 viewPos = camera.inverseProjection * ndc;
    viewPos.xyz /= viewPos.w;
    return length(viewPos.xyz);
}

void main() {
    float d = length(vec2(inUV.x, inUV.y * 0.85));
    if (d > 1.0) discard;

    vec2 halfRes = max(vec2(1.0), ceil(camera.screenSize * 0.5));
    vec2 screenUV = clamp(gl_FragCoord.xy / halfRes, vec2(0.001), vec2(0.999));
    float sceneDist = reconstructWorldDist(screenUV, texture(sceneDepth, screenUV).r);
    if (inViewDepth > sceneDist) discard;

    float a = inState.x;
    float seed = inState.z;
    float clock = inState.w;

    float window = 1.0 - smoothstep(0.60, 1.0, d);
    float core = exp(-d * d * 9.5);
    float halo = exp(-d * 3.5) * 0.32;

    float twinkle = 0.55 + 0.45 * sin(clock * (26.0 + 24.0 * fract(seed * 13.7)) + seed * 90.0);
    float fade = (1.0 - a * a) * smoothstep(0.0, 0.06, a);
    float heat = 1.12 - 0.95 * pow(a, 0.55);

    vec3 col = fireRamp(heat) * inTint * (core + halo) * window * fade * twinkle * inLook.x * inLook.z * 1.15;
    outColor = vec4(col, 0.0);
}
