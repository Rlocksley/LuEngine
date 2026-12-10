#version 460

// =============================================================================
// multi_mesh_fire_smoke_fast.frag
//
// Half-resolution volumetric SDF smoke shader using hardware 3D noise (binding 10),
// full-res SceneDepthMap soft-particle fade (binding 8), and close-up opacity
// compensation from multi_mesh_cull.comp.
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
layout(set = 0, binding = 10) uniform sampler3D noise3D;

float reconstructWorldDist(vec2 uv, float depthVal) {
    if (depthVal >= 0.99999) return 1e6;
    vec4 ndc = vec4(uv * 2.0 - 1.0, depthVal, 1.0);
    vec4 viewPos = camera.inverseProjection * ndc;
    viewPos.xyz /= viewPos.w;
    return length(viewPos.xyz);
}

void main() {
    float r2 = dot(inUV, inUV);
    if (r2 > 1.0) discard;

    // Soft-particle depth test & fade against full-res opaque scene
    vec2 halfRes = max(vec2(1.0), ceil(camera.screenSize * 0.5));
    vec2 screenUV = clamp(gl_FragCoord.xy / halfRes, vec2(0.001), vec2(0.999));
    float sceneDist = reconstructWorldDist(screenUV, texture(sceneDepth, screenUV).r);
    float depthDiff = sceneDist - inViewDepth;
    if (depthDiff <= 0.0) discard;
    float softFade = clamp(depthDiff / 0.45, 0.0, 1.0);

    float a = inState.x;
    float clock = inState.w;
    vec3 P = inLocalPos;

    // 1 hardware trilinear 3D noise fetch (replaces 40 ALU hash13 ops!)
    vec3 uvw = vec3(P.x * 0.22, P.y * 0.16 - clock * 0.09, P.z * 0.22);
    vec4 n = texture(noise3D, uvw); // R = smooth, G = fbm, B = ridge, A = worley

    vec2 p = inUV + (vec2(n.g, n.a) - 0.5) * 0.48;
    float d = length(p) - 0.54 - (n.a - 0.5) * 0.34;
    float coverage = 1.0 - smoothstep(-0.22, 0.24, d);
    if (coverage <= 0.002) discard;

    float fadeIn  = smoothstep(0.02, 0.22, a);
    float fadeOut = 1.0 - smoothstep(0.45, 1.0, a);
    float alpha = coverage * fadeIn * fadeOut * softFade * 0.18 * inLook.x * inLook.y * inLook.z;
    alpha = clamp(alpha, 0.0, 0.72);

    // Lit orange from below by the fire
    float h = max(P.y, 0.0);
    float nearFire = exp(-max(h - 0.45, 0.0) * 0.85) * (1.0 - 0.55 * a);
    float flicker = 0.78 + 0.42 * sin(clock * 8.5 + inState.z * 20.0);
    float underside = clamp(0.55 - p.y * 0.75, 0.0, 1.0);
    vec3 fireLight = vec3(1.0, 0.36, 0.07) * nearFire * underside * flicker * 0.95;

    vec3 base = inTint * (0.55 + 0.85 * n.g);
    vec3 rgb = base + fireLight * (0.12 + 0.22 * n.a);

    outColor = vec4(rgb * alpha, alpha);
}
