#ifndef FOLIAGE_WIND_GLSL
#define FOLIAGE_WIND_GLSL

#include "flora_trample_map.glsl"

// Shared Foliage48 rolling wind field, cantilever bend, and interactive trampling.
// Included by both multi_mesh_foliage_compact.vert (main pass) and
// vsm_multimesh_foliage_compact.vert (VSM shadow pass) so blade geometry and shadows stay 1:1 locked.

float foliageHash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float foliageNoise2(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float a = foliageHash12(i);
    float b = foliageHash12(i + vec2(1.0, 0.0));
    float c = foliageHash12(i + vec2(0.0, 1.0));
    float d = foliageHash12(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

// Arc-length-preserving cantilever bend in the vertical plane aligned with `dirXZ`.
void foliageBendAlongDir(inout vec3 p, inout vec3 n, vec2 dirXZ, float theta) {
    float c = cos(theta);
    float s = sin(theta);

    float along = dot(p.xz, dirXZ);
    vec2 perp = p.xz - dirXZ * along;
    float newAlong = along * c + p.y * s;
    float newY     = p.y * c - along * s;
    p.xz = perp + dirXZ * newAlong;
    p.y  = newY;

    float nAlong = dot(n.xz, dirXZ);
    vec2 nPerp = n.xz - dirXZ * nAlong;
    float newNAlong = nAlong * c + n.y * s;
    float newNY     = n.y * c - nAlong * s;
    n.xz = nPerp + dirXZ * newNAlong;
    n.y  = newNY;
}

// Applies natural droop, rolling 2D-noise wind gusts, micro-flutter, and interactive trampling
// to blade-local position `p` and normal `n` (already scaled and yaw-rotated).
void foliageDeformBlade(
    inout vec3 p,
    inout vec3 n,
    vec3 baseWorld,
    vec2 bladeForward,
    float h,
    float naturalArch,
    float phase,
    float time,
    vec4 params[8],
    out float outCombinedGust)
{
    // params[0] = (windDir.x, windDir.z, windStrength, windSpeed)
    // params[1] = (macroFreq, mesoFreq, microFlutter, bendStiffness)
    vec2 windDir = (length(params[0].xy) > 1e-4) ? normalize(params[0].xy) : vec2(0.92, 0.38);
    float windStrength = params[0].z;
    float windSpeed = params[0].w;
    float macroFreq = max(params[1].x, 0.02);
    float mesoFreq  = max(params[1].y, 0.05);
    float microAmp  = params[1].z;
    float stiffness = max(params[1].w, 0.2);

    vec2 flowMacro = baseWorld.xz * macroFreq - windDir * (time * windSpeed * 0.45);
    vec2 flowMeso  = baseWorld.xz * mesoFreq  - windDir * (time * windSpeed * 1.15);

    float macroGust = smoothstep(0.18, 0.92, foliageNoise2(flowMacro));
    float mesoWave  = foliageNoise2(flowMeso + vec2(3.7, 1.9));

    vec2 windPerp = vec2(-windDir.y, windDir.x);
    float swirl = (foliageNoise2(flowMacro * 1.4 + vec2(11.3, 5.1)) - 0.5) * 0.55;
    vec2 localWindDir = normalize(windDir + windPerp * swirl);

    float microFlutter = sin(time * (4.2 + 1.8 * fract(phase * 3.17)) + phase * 6.2831853)
                       * microAmp * (0.35 + 0.65 * macroGust);

    float combinedGust = clamp(macroGust * 0.72 + mesoWave * 0.28, 0.0, 1.0);
    outCombinedGust = combinedGust;

    // 1. Natural organic droop along the blade's facing direction
    float droopTheta = naturalArch * (h * h) * 0.85;
    foliageBendAlongDir(p, n, bladeForward, droopTheta);

    // 2. Spatially correlated wind gust + tip micro-flutter
    float windTheta = (windStrength * (0.25 + 1.15 * combinedGust) / stiffness) * pow(h, 1.65)
                    + microFlutter * (h * h * h);
    windTheta = clamp(windTheta, -0.35, 1.28);
    foliageBendAlongDir(p, n, localWindDir, windTheta);

    // 3. Interactive character / entity trampling (params[2..4] or [2..5] = vec4(worldPos.xyz, radius), params[6].x = strength)
    float trampleStrength = (params[6].x > 0.0) ? params[6].x : 1.15;
    int maxTramplerSlot = (params[6].w > 0.001) ? 4 : 5;
    for (int ti = 2; ti <= maxTramplerSlot; ++ti) {
        vec4 tr = params[ti];
        if (tr.w <= 0.001) continue;
        vec3 delta = baseWorld - tr.xyz;
        float distXZ = length(delta.xz);
        float distY  = abs(delta.y);
        if (distXZ < tr.w && distY < tr.w * 1.4) {
            float falloff = 1.0 - smoothstep(0.0, tr.w, distXZ);
            float yFalloff = 1.0 - smoothstep(tr.w * 0.4, tr.w * 1.4, distY);
            float push = falloff * falloff * yFalloff * trampleStrength;
            vec2 pushDir = (distXZ > 1e-4) ? (delta.xz / distXZ) : bladeForward;
            float trampleTheta = clamp(push * 1.38 * pow(h, 1.35), 0.0, 1.42);
            foliageBendAlongDir(p, n, pushDir, trampleTheta);
        }
    }

    // 4. Phase 7.3: Radial shockwave impulse wave (params[5] = (originX, originZ, waveRad, ringW), params[6].w = peakForce)
    vec2 shockXZ = evaluateRadialShockwave(baseWorld.xz, params);
    float shockMag = length(shockXZ);
    if (shockMag > 0.001) {
        vec2 shockDir = shockXZ / shockMag;
        float shockTheta = clamp(shockMag * 1.18 * pow(h, 1.25), 0.0, 1.42);
        foliageBendAlongDir(p, n, shockDir, shockTheta);
    }
}

#endif
