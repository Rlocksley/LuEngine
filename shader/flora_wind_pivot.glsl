#ifndef FLORA_WIND_PIVOT_GLSL
#define FLORA_WIND_PIVOT_GLSL

#include "flora_trample_map.glsl"

// =============================================================================
// LuEngine Pivot-Baked 4-Tier Hierarchical GPU Wind & Analytic Normal Rotation
// (Section IV — Phase 6.1, 6.2, 6.4)
//
// Shared 1:1 between multi_mesh_tree_wind.vert (main pass) and
// vsm_multimesh_tree_wind.vert (VSM shadow pass) for lockstep shadows.
//
// MultiMeshParams layout:
//   params[0] = (windDir.x, windDir.z, windStrength, windSpeed)
//   params[1] = (macroFreq, branchAmp, flutterAmp, heightNorm)
//   params[2..4] = interactive tramplers / persistent trail nodes vec4(worldPos.xyz, radius)
//   params[5]    = active radial shockwave vec4(originX, originZ, waveRadius, ringWidth)
//                  (or 4th trampler sphere when params[6].w <= 0.001)
//   params[6]    = (trampleStrength, windShadowFactor, rainIntensity, shockwaveForce)
// =============================================================================

float pivotWindHash(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float pivotWindNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float a = pivotWindHash(i);
    float b = pivotWindHash(i + vec2(1.0, 0.0));
    float c = pivotWindHash(i + vec2(0.0, 1.0));
    float d = pivotWindHash(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

// Arc-length-preserving Rodrigues rotation around unit axis `k`
vec3 floraRodriguesRotate(vec3 v, vec3 k, float theta) {
    float c = cos(theta);
    float s = sin(theta);
    return v * c + cross(k, v) * s + k * dot(k, v) * (1.0 - c);
}

// 4-Tier Pivot-Baked Arc-Length-Preserving Wind + Analytic Normal Rotation:
//   Tier 4: Dual-axis torsional leaf flutter + raindrop tap impulses
//   Tier 3: Outer limb/twig secondary sway around limb pivot
//   Tier 2: Primary bough sway around trunk-collar pivot (zero branch detachment!)
//   Tier 1: Trunk cantilever rotation around root base (0, 0, 0) + persistent trample/shockwave
void floraWindPivotDeform(
    inout vec3 worldPos,
    inout vec3 worldNormal,
    vec3 instOriginWorld,
    vec3 localPos,
    float leafTipMask,   // 0.0 on wood trunks & VSM shadow pass; [0..1] on foliage cards
    float time,
    vec4 params[8])
{
    vec2 windDir = (length(params[0].xy) > 1e-4) ? normalize(params[0].xy) : vec2(0.92, 0.38);
    float windStrength = params[0].z;
    float windSpeed    = (params[0].w > 0.01) ? params[0].w : 1.5;

    float macroFreq  = (params[1].x > 0.001) ? params[1].x : 0.055;
    float branchAmp  = params[1].y;
    float flutterAmp = params[1].z;
    float heightNorm = max(params[1].w, 1.0);

    // Optional wind-shadow attenuation (0.0 in params[6].y defaults to 1.0 unshadowed)
    float windShadow    = (params[6].y > 0.001) ? clamp(params[6].y, 0.05, 1.0) : 1.0;
    float rainIntensity = clamp(params[6].z, 0.0, 1.5);
    float effWind       = windStrength * windShadow;

    // Anchor vertices at or below root base firmly to terrain
    float hNorm = clamp(localPos.y / heightNorm, 0.0, 1.6);
    if (hNorm <= 0.012) return;

    // Advected 2-octave curl-like gust field (spatially synced with GrassModule!)
    vec2 flowMacro = instOriginWorld.xz * macroFreq - windDir * (time * windSpeed * 0.40);
    vec2 flowMeso  = instOriginWorld.xz * (macroFreq * 2.4) - windDir * (time * windSpeed * 0.95);
    float gustMacro = smoothstep(0.14, 0.92, pivotWindNoise(flowMacro));
    float gustMeso  = pivotWindNoise(flowMeso + vec2(4.7, 2.3));
    float gust      = clamp(gustMacro * 0.72 + gustMeso * 0.28, 0.0, 1.25);

    vec2 windPerp = vec2(-windDir.y, windDir.x);
    float swirl = (pivotWindNoise(flowMacro * 1.35 + vec2(9.1, 3.7)) - 0.5) * 0.45;
    vec2 localWindDir = normalize(windDir + windPerp * swirl);

    vec3 bendAxis  = normalize(vec3(-localWindDir.y, 0.0, localWindDir.x));
    vec3 crossAxis = normalize(vec3(localWindDir.x, 0.0, localWindDir.y));
    float instPhase = pivotWindHash(floor(instOriginWorld.xz * 2.0)) * 6.2831853;

    // Work in instance-relative world coordinates anchored at instOriginWorld (root pivot)
    vec3 relPos = worldPos - instOriginWorld;
    vec3 nrm = normalize(worldNormal);

    // ---- Tier 4: Dual-Axis Torsional Leaf Edge Flutter + Raindrop Tap Impulses ----
    if (flutterAmp > 0.0001 && leafTipMask > 0.01) {
        float leafPhase = dot(localPos, vec3(3.7, 5.1, 3.3)) + instPhase;
        float flutFreq  = 5.8 + 2.4 * windSpeed;
        float torsionA  = sin(time * flutFreq + leafPhase) * flutterAmp * (0.45 + 0.95 * gust) * leafTipMask * max(effWind, 0.18);
        float torsionB  = cos(time * (flutFreq * 1.37) + leafPhase * 1.3) * flutterAmp * 0.55 * (0.35 + 0.85 * gust) * leafTipMask * max(effWind, 0.18);

        // Raindrop high-frequency downward tap impulse when raining
        float rainTap = 0.0;
        if (rainIntensity > 0.02) {
            float dropPulse = pow(max(0.0, sin(time * 17.0 + leafPhase * 4.3)), 8.0);
            rainTap = -dropPulse * rainIntensity * 0.045 * leafTipMask;
        }

        // Apply torsional flutter to both position micro-displacement and surface normal!
        relPos += nrm * (torsionA * 0.65) + vec3(0.0, rainTap, 0.0);
        nrm = floraRodriguesRotate(nrm, crossAxis, clamp(torsionA * 3.8, -0.55, 0.55));
        nrm = floraRodriguesRotate(nrm, bendAxis,  clamp(torsionB * 2.6 + rainTap * 4.0, -0.45, 0.45));
    }

    // ---- Tier 2 & 3: Primary Bough & Outer Limb Pivot Rotation (zero branch shearing!) ----
    float radialDist = length(relPos.xz);
    if (branchAmp > 0.0001 && radialDist > 0.14) {
        // Approximate bough trunk-collar pivot at (0, relPos.y * 0.82, 0)
        vec3 boughPivot = vec3(0.0, relPos.y * 0.82, 0.0);
        vec3 fromPivot  = relPos - boughPivot;
        float boughReach = clamp(radialDist / (heightNorm * 0.48), 0.0, 1.35);

        float branchPhase = dot(floor(localPos.xz * 1.4), vec2(1.9, 2.7)) + instPhase;
        float boughTheta  = sin(time * (2.35 * windSpeed) + branchPhase)
                          * branchAmp * 0.95 * (0.35 + 0.90 * gust) * effWind * boughReach;
        float limbTwist   = cos(time * (1.85 * windSpeed) + branchPhase * 0.83)
                          * branchAmp * 0.55 * (0.35 + 0.85 * gust) * effWind * boughReach;

        boughTheta = clamp(boughTheta, -0.34, 0.34);
        limbTwist  = clamp(limbTwist,  -0.26, 0.26);

        // Rotate both position around bough collar pivot AND normal in lockstep
        fromPivot = floraRodriguesRotate(fromPivot, bendAxis,  boughTheta);
        fromPivot = floraRodriguesRotate(fromPivot, crossAxis, limbTwist);
        relPos = boughPivot + fromPivot;

        nrm = floraRodriguesRotate(nrm, bendAxis,  boughTheta);
        nrm = floraRodriguesRotate(nrm, crossAxis, limbTwist);
    }

    // ---- Tier 1: Trunk Cantilever Rodrigues Rotation Around Root Base (0, 0, 0) ----
    float bendCurve   = pow(hNorm, 1.45);
    float primaryWave = sin(time * (1.22 * windSpeed) + instPhase) * 0.42 + 0.58;
    float trunkTheta  = effWind * (0.065 + 0.145 * gust) * primaryWave * bendCurve;
    float crossTheta  = sin(time * (0.92 * windSpeed) + instPhase * 1.37) * effWind * 0.042 * bendCurve;

    trunkTheta = clamp(trunkTheta, -0.38, 0.48);
    crossTheta = clamp(crossTheta, -0.22, 0.22);

    relPos = floraRodriguesRotate(relPos, bendAxis,  trunkTheta);
    relPos = floraRodriguesRotate(relPos, crossAxis, crossTheta);
    nrm    = floraRodriguesRotate(nrm,    bendAxis,  trunkTheta);
    nrm    = floraRodriguesRotate(nrm,    crossAxis, crossTheta);

    // ---- Phase 7: Interactive Trampling (Low Plants) & Radial Shockwave Blast ----
    float trampleStrength = params[6].x;
    int maxTramplerSlot = (params[6].w > 0.001) ? 4 : 5;
    if (trampleStrength > 0.001 && heightNorm <= 3.5) {
        for (int ti = 2; ti <= maxTramplerSlot; ++ti) {
            vec4 tr = params[ti];
            if (tr.w <= 0.001) continue;
            vec3 delta = instOriginWorld - tr.xyz;
            float distXZ = length(delta.xz);
            float distY  = abs(delta.y);
            if (distXZ < tr.w && distY < tr.w * 1.5) {
                float falloff = 1.0 - smoothstep(0.0, tr.w, distXZ);
                vec2 pushDir = (distXZ > 1e-4) ? (delta.xz / distXZ) : localWindDir;
                vec3 pushAxis = normalize(vec3(-pushDir.y, 0.0, pushDir.x));
                float pushTheta = clamp(falloff * falloff * trampleStrength * 0.95 * bendCurve, 0.0, 1.25);
                relPos = floraRodriguesRotate(relPos, pushAxis, pushTheta);
                nrm    = floraRodriguesRotate(nrm,    pushAxis, pushTheta);
            }
        }
    }

    // Radial shockwave impulse blast (affects both trees and low plants!)
    vec2 shockXZ = evaluateRadialShockwave(instOriginWorld.xz, params);
    float shockMag = length(shockXZ);
    if (shockMag > 0.001) {
        vec2 sDir = shockXZ / shockMag;
        vec3 sAxis = normalize(vec3(-sDir.y, 0.0, sDir.x));
        float scaleByH = clamp(3.5 / heightNorm, 0.28, 1.15);
        float sTheta = clamp(shockMag * 0.42 * scaleByH * bendCurve, 0.0, 0.95);
        relPos = floraRodriguesRotate(relPos, sAxis, sTheta);
        nrm    = floraRodriguesRotate(nrm,    sAxis, sTheta);
    }

    worldPos    = instOriginWorld + relPos;
    worldNormal = normalize(nrm);
}

#endif
