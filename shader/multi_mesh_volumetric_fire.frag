#version 460

// =============================================================================
// multi_mesh_volumetric_fire.frag
//
// Single-proxy (1x overdraw!) bounded volumetric SDF fire raymarcher.
// Rendered in the half-resolution VolumetricPass (R16G16B16A16_SFLOAT, 1x MSAA)
// with hardware 3D noise (binding 10) and full-res SceneDepthMap clamping (binding 8).
//
// Guarantees O(1) bounded GPU cost at ANY camera distance (even 10 cm from or
// directly inside the flame volume!).
// =============================================================================

layout(location = 0) in vec3 inLocalPos;
layout(location = 1) flat in vec3 inLocalCamPos;
layout(location = 2) flat in vec3 inHalfExtents;
layout(location = 3) flat in vec4 inFireDims;    // baseRadius, flameHeight, intensity, seed
layout(location = 4) flat in vec4 inFireTuning;  // turbStrength, flickerSpeed, coreTightness, glowStrength
layout(location = 5) flat in vec3 inTint;
layout(location = 6) flat in mat4 inLocalToWorld;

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

// Interleaved Gradient Noise for banding-free ray jittering.
float ign(vec2 p) {
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

// Black-body-ish flame ramp (linear HDR).
vec3 fireRamp(float t) {
    const vec3 c0 = vec3(0.00, 0.00, 0.00);
    const vec3 c1 = vec3(0.32, 0.012, 0.00);   // deep ember red
    const vec3 c2 = vec3(0.95, 0.11, 0.008);   // red-orange
    const vec3 c3 = vec3(1.15, 0.36, 0.02);    // orange
    const vec3 c4 = vec3(1.35, 0.68, 0.11);    // yellow-orange
    const vec3 c5 = vec3(1.55, 1.05, 0.45);    // bright yellow
    const vec3 c6 = vec3(1.85, 1.65, 1.25);    // white-hot HDR core
    vec3 c = mix(c0, c1, smoothstep(0.00, 0.16, t));
    c = mix(c, c2, smoothstep(0.16, 0.34, t));
    c = mix(c, c3, smoothstep(0.34, 0.54, t));
    c = mix(c, c4, smoothstep(0.54, 0.74, t));
    c = mix(c, c5, smoothstep(0.74, 0.96, t));
    c = mix(c, c6, smoothstep(0.96, 1.28, t));
    return c;
}

vec2 intersectAABB(vec3 ro, vec3 rd, vec3 boxMin, vec3 boxMax) {
    vec3 invRd = 1.0 / (rd + vec3(1e-7));
    vec3 t0 = (boxMin - ro) * invRd;
    vec3 t1 = (boxMax - ro) * invRd;
    vec3 tMin = min(t0, t1);
    vec3 tMax = max(t0, t1);
    float tEnter = max(max(tMin.x, tMin.y), tMin.z);
    float tExit  = min(min(tMax.x, tMax.y), tMax.z);
    return vec2(tEnter, tExit);
}

// Reconstruct world distance from Vulkan [0, 1] depth buffer.
float reconstructWorldDist(vec2 uv, float depthVal) {
    if (depthVal >= 0.99999) return 1e6;
    vec4 ndc = vec4(uv * 2.0 - 1.0, depthVal, 1.0);
    vec4 viewPos = camera.inverseProjection * ndc;
    viewPos.xyz /= viewPos.w;
    return length(viewPos.xyz);
}

void main() {
    vec3 ro = inLocalCamPos;
    vec3 toBack = inLocalPos - ro;
    float backDistLocal = length(toBack);
    if (backDistLocal < 1e-5) discard;
    vec3 rd = toBack / backDistLocal;

    vec3 boxCenter = vec3(0.0, inHalfExtents.y - 0.12, 0.0);
    vec3 boxMin = boxCenter - inHalfExtents;
    vec3 boxMax = boxCenter + inHalfExtents;

    vec2 hit = intersectAABB(ro, rd, boxMin, boxMax);
    float tStart = max(hit.x, 0.0);
    float tEnd   = min(hit.y, backDistLocal);

    // Clamp ray against full-resolution opaque scene depth (logs, terrain, characters).
    vec2 halfRes = max(vec2(1.0), ceil(camera.screenSize * 0.5));
    vec2 screenUV = clamp(gl_FragCoord.xy / halfRes, vec2(0.001), vec2(0.999));
    float sceneDepthVal = texture(sceneDepth, screenUV).r;
    float worldSceneDist = reconstructWorldDist(screenUV, sceneDepthVal);

    // Convert local ray step length to world distance ratio
    vec3 worldRd = (inLocalToWorld * vec4(rd, 0.0)).xyz;
    float localToWorldLen = max(length(worldRd), 1e-5);
    float tSceneLocal = worldSceneDist / localToWorldLen;
    tEnd = min(tEnd, tSceneLocal);

    if (tEnd <= tStart) {
        discard;
    }

    float baseRadius  = inFireDims.x;
    float flameHeight = inFireDims.y;
    float intensity   = inFireDims.z;
    float seed        = inFireDims.w;

    float turbStrength  = inFireTuning.x;
    float flickerSpeed  = inFireTuning.y;
    float coreTightness = inFireTuning.z;
    float glowStrength  = inFireTuning.w;

    float clock = camera.time * flickerSpeed + seed * 17.3;

    // Gentle wind gust sway shared across the whole flame
    vec2 wind = vec2(
        sin(clock * 0.73) + 0.5 * sin(clock * 1.91 + 1.1),
        0.55 * sin(clock * 0.49 + 0.6) + 0.35 * sin(clock * 1.43)
    ) * 0.18 * turbStrength;

    // Hard-capped 28-step raymarch with IGN jitter (constant O(1) cost at any distance!)
    const int STEPS = 28;
    float rayLen = tEnd - tStart;
    float dt = rayLen / float(STEPS);
    float t = tStart + dt * ign(gl_FragCoord.xy + fract(camera.time) * 37.0);

    vec3 accumLight = vec3(0.0);
    float transmittance = 1.0;

    for (int i = 0; i < STEPS; ++i) {
        vec3 P = ro + rd * t;
        float h = P.y;

        if (h > -0.10 && h < flameHeight * 1.28) {
            float hn = clamp(h / flameHeight, 0.0, 1.0);

            // Sway upper flame tongues gently with wind
            vec3 Q = P;
            Q.xz -= wind * (hn * hn) * flameHeight;

            // 2 hardware trilinear 3D noise fetches (replaces 56 ALU hash13 ops!)
            vec3 uvwFlow   = vec3(Q.x * 0.24, Q.y * 0.18 - clock * 0.46, Q.z * 0.24) + vec3(seed * 0.37);
            vec3 uvwDetail = vec3(Q.x * 0.48, Q.y * 0.28 - clock * 0.88, Q.z * 0.48) + vec3(0.31, 0.17, 0.59);
            vec4 nFlow   = texture(noise3D, uvwFlow);   // R = smooth, G = fbm, B = ridge, A = worley
            vec4 nDetail = texture(noise3D, uvwDetail);

            // Domain warp the local XZ position for licking flame tongues
            vec2 warp = (vec2(nFlow.r, nFlow.g) - 0.5) * (0.28 + 0.65 * hn) * baseRadius * turbStrength;
            vec2 qxz = Q.xz + warp;
            float rad = length(qxz);

            // Tapered whole-fire SDF volume: wide base, sharp flickering tongues at tip
            float tipMod = 0.62 + 0.65 * nFlow.g + 0.28 * (nDetail.b - 0.5);
            float localTipHeight = flameHeight * tipMod;
            float R = baseRadius * mix(1.05, 0.06, pow(hn, 0.72)) + (nDetail.g - 0.5) * baseRadius * 0.55;

            float dVol = (rad - R) / max(baseRadius, 0.1);
            float radialMask = 1.0 - smoothstep(-0.25, 0.35, dVol);
            float baseMask   = smoothstep(-0.08, 0.14, h);
            float topMask    = 1.0 - smoothstep(0.68 * localTipHeight, localTipHeight, h);

            // Carve internal wisps & flame tongues with ridge/streak noise
            float tongue = smoothstep(0.18, 0.85, nDetail.b * 0.65 + nFlow.a * 0.35);
            float density = radialMask * baseMask * topMask * mix(0.45, 1.35, tongue);

            // Soft outer warm glow halo (replaces 14 huge full-screen glow quads!)
            float glowDist = length(vec3(Q.x, (Q.y - flameHeight * 0.35) * 0.75, Q.z)) / (baseRadius * 2.1);
            float halo = exp(-glowDist * glowDist * 3.8) * glowStrength * 0.06 * (0.82 + 0.35 * nFlow.r);

            if (density > 0.004 || halo > 0.001) {
                // Soft depth fade right at scene surfaces (logs/ground)
                float depthEdgeFade = clamp((tSceneLocal - t) / max(dt * 1.5, 0.06), 0.0, 1.0);
                density *= depthEdgeFade;

                // Temperature field: white-hot core near base axis, cooling to orange/red at rim & tips
                float axisHeat = (1.0 - smoothstep(0.0, max(R * coreTightness, 0.08), rad))
                               * (1.0 - smoothstep(0.0, 0.72 * flameHeight, h));
                float T = 0.32 + 0.72 * axisHeat + (nDetail.b - 0.45) * 0.55 + (nFlow.g - 0.5) * 0.25;
                T *= mix(1.05, 0.42, smoothstep(0.15, 1.05, hn));
                T = clamp(T, 0.0, 1.30);

                float sigma = density * 3.4;
                float stepAlpha = 1.0 - exp(-sigma * dt);
                vec3 flameCol = fireRamp(T) * inTint * intensity;

                // Premultiplied emission + slight soot absorption
                accumLight += transmittance * (flameCol * stepAlpha + vec3(1.0, 0.34, 0.05) * inTint * halo * dt * 2.4);
                transmittance *= (1.0 - stepAlpha * 0.88);

                if (transmittance < 0.02) {
                    transmittance = 0.0;
                    break;
                }
            }
        }
        t += dt;
    }

    float finalAlpha = clamp(1.0 - transmittance, 0.0, 1.0);
    if (dot(accumLight, vec3(1.0)) <= 1e-4 && finalAlpha <= 1e-4) {
        discard;
    }
    outColor = vec4(accumLight, finalAlpha);
}
