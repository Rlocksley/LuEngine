#ifndef FLORA_TRAMPLE_MAP_GLSL
#define FLORA_TRAMPLE_MAP_GLSL

// =============================================================================
// LuEngine Persistent World-Space Bend / Trample Map & Shockwave Helpers (Phase 7)
// Shared by flora_wind_pivot.glsl (trees/plants) and foliage_wind.glsl (grass).
//
// Supports both:
//   1. Camera-centered scrolling 2D RG16F Storage Texture sampling & viscoelastic decay
//      (`viscoelasticDecayBend`, `samplePersistentBendTex`)
//   2. MultiMeshParams trailing-interactor + radial shockwave impulse evaluation
//      (`params[2..4]` = tramplers/trail nodes, `params[5]` + `params[6].w` = radial shockwave)
// =============================================================================

// Viscoelastic spring-back decay curve (fast initial elastic rebound + slow viscous creep)
vec2 viscoelasticDecayBend(vec2 bendXZ, float dt, float recoveryTime) {
    float mag = length(bendXZ);
    if (mag < 1e-4) return vec2(0.0);
    float safeRec = max(recoveryTime, 0.5);
    // Higher deformation rebounds slightly faster (elastic), small residual creeps slowly (viscous)
    float rate = (1.65 + 1.85 * clamp(mag, 0.0, 1.0)) / safeRec;
    float factor = exp(-rate * max(dt, 0.0));
    vec2 nextBend = bendXZ * factor;
    return (length(nextBend) < 0.002) ? vec2(0.0) : nextBend;
}

// Samples a camera-centered 64m x 64m RG16F bend map texture at worldXZ
vec2 samplePersistentBendTex(sampler2D bendMap, vec2 worldXZ, vec2 mapOriginXZ, float mapWorldSize) {
    vec2 uv = (worldXZ - mapOriginXZ) / max(mapWorldSize, 1.0) + vec2(0.5);
    if (uv.x < 0.01 || uv.x > 0.99 || uv.y < 0.01 || uv.y > 0.99) {
        return vec2(0.0);
    }
    return texture(bendMap, uv).xy;
}

// Evaluates expanding radial shockwave ring (`params[5]` = vec4(originX, originZ, waveRadius, ringWidth),
// `params[6].w` = shockwavePeakForce). Returns outward XZ bend vector.
vec2 evaluateRadialShockwave(vec2 worldXZ, vec4 params[8]) {
    float peakForce = params[6].w;
    if (peakForce <= 0.001) return vec2(0.0);

    vec2 originXZ   = params[5].xy;
    float waveRad   = params[5].z;
    float ringWidth = max(params[5].w, 1.5);

    vec2 delta = worldXZ - originXZ;
    float dist = length(delta);
    vec2 dir   = (dist > 1e-4) ? (delta / dist) : vec2(1.0, 0.0);

    float ringDelta = dist - waveRad;
    float ringEnv   = exp(-(ringDelta * ringDelta) / (ringWidth * ringWidth));
    // Gentle lingering wake behind the blast front
    float wakeEnv   = (dist < waveRad) ? (0.28 * exp(-max(0.0, waveRad - dist) / (ringWidth * 2.5))) : 0.0;
    float force     = peakForce * clamp(ringEnv + wakeEnv, 0.0, 1.4);
    return dir * force;
}

#endif
