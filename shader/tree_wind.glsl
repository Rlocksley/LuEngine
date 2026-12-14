#ifndef TREE_WIND_GLSL
#define TREE_WIND_GLSL

// =============================================================================
// LuEngine Hierarchical Tree & Plant GPU Wind (Phase 4)
// Shared by multi_mesh_tree_wind.vert (main pass) and
// vsm_multimesh_tree_wind.vert (VSM shadow pass) for 1:1 wind/shadow lockstep.
//
// MultiMeshParams layout:
//   params[0] = (windDir.x, windDir.z, windStrength, windSpeed)
//   params[1] = (macroFreq, branchAmp, flutterAmp, heightNorm)
//   params[2..5] = interactive trampler spheres vec4(worldPos.xyz, radius)
//   params[6].x = tramplerStrength (for ferns/bushes/flowers)
// =============================================================================

float treeWindHash(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float treeWindNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = treeWindHash(i);
    float b = treeWindHash(i + vec2(1.0, 0.0));
    float c = treeWindHash(i + vec2(0.0, 1.0));
    float d = treeWindHash(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

void treeDeformVertex(
    inout vec3 worldPos,
    inout vec3 worldNormal,
    vec3 instOriginWorld,
    vec3 localPos,
    float leafTipMask, // 0.0 on wood trunks/stem bases, up to 1.0 at foliage card tips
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

    // Anchor vertices at or below root base firmly to terrain
    float hNorm = clamp(localPos.y / heightNorm, 0.0, 1.6);
    if (hNorm <= 0.015) return;

    // World-space rolling wind gust field (synced spatially with GrassModule!)
    vec2 flow = instOriginWorld.xz * macroFreq - windDir * (time * windSpeed * 0.38);
    float gust = smoothstep(0.15, 0.92, treeWindNoise(flow));
    float instPhase = treeWindHash(floor(instOriginWorld.xz * 2.0)) * 6.2831853;

    // 1. Macro Trunk / Crown Cantilever Bend
    float bendFactor = pow(hNorm, 1.75);
    float primaryWave = sin(time * (1.25 * windSpeed) + instPhase) * 0.45 + 0.55;
    float macroDisp = windStrength * (0.28 + 0.95 * gust) * primaryWave * bendFactor * 0.52;
    vec2 windPerp = vec2(-windDir.y, windDir.x);
    float crossSway = sin(time * (0.95 * windSpeed) + instPhase * 1.37) * windStrength * 0.14 * bendFactor;

    vec3 totalOffset = vec3(
        windDir.x * macroDisp + windPerp.x * crossSway,
        -abs(macroDisp) * 0.16 * hNorm, // Slight arc-length drop
        windDir.y * macroDisp + windPerp.y * crossSway
    );

    // 2. Meso Branch Oscillation (scaled by horizontal distance from trunk axis)
    float radialDist = length(localPos.xz);
    if (branchAmp > 0.0001 && radialDist > 0.12) {
        float branchPhase = dot(localPos.xz, vec2(1.7, 2.3)) + instPhase;
        float bob = sin(time * (2.6 * windSpeed) + branchPhase) * branchAmp * (0.35 + 0.85 * gust);
        float sway = cos(time * (2.1 * windSpeed) + branchPhase * 0.8) * branchAmp * 0.65 * (0.35 + 0.85 * gust);
        float rWeight = clamp(radialDist / (heightNorm * 0.45), 0.0, 1.4);
        totalOffset += vec3(windPerp.x * sway, bob, windPerp.y * sway) * rWeight * windStrength;
    }

    // 3. Micro Leaf Flutter (high-frequency outer foliage shimmer)
    if (flutterAmp > 0.0001 && leafTipMask > 0.01) {
        float leafPhase = dot(worldPos, vec3(3.1, 4.7, 2.9));
        float flut = sin(time * (5.8 + 2.2 * windSpeed) + leafPhase) * flutterAmp * (0.4 + 0.8 * gust) * leafTipMask;
        totalOffset += worldNormal * flut * max(windStrength, 0.25);
    }

    // 4. Interactive Hero Brushing for Low Plants (ferns, bushes, wildflowers)
    float trampleStrength = params[6].x;
    if (trampleStrength > 0.001 && heightNorm <= 3.0) {
        for (int ti = 2; ti <= 5; ++ti) {
            vec4 tr = params[ti];
            if (tr.w <= 0.001) continue;
            vec3 delta = instOriginWorld - tr.xyz;
            float distXZ = length(delta.xz);
            float distY  = abs(delta.y);
            if (distXZ < tr.w && distY < tr.w * 1.5) {
                float falloff = 1.0 - smoothstep(0.0, tr.w, distXZ);
                vec2 pushDir = (distXZ > 1e-4) ? (delta.xz / distXZ) : windDir;
                float push = falloff * falloff * trampleStrength * bendFactor * 0.85;
                totalOffset.xz += pushDir * push;
                totalOffset.y  -= push * 0.35;
            }
        }
    }

    worldPos += totalOffset;
}

#endif
