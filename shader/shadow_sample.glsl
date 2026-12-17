// Shadow evaluation header for LuEngine's Unified 2D Shadow Atlas (ShadowStrategy2).
// Expects the including fragment shader to declare:
//   - uniform ShadowConfigBuffer { ShadowConfigGpu shadowConfig; };
//   - readonly buffer ShadowLightBuffer { ShadowLightData shadowLights[]; };
//   - readonly buffer ShadowMatrixBuffer { mat4 shadowMatrices[]; };
//   - uniform sampler2DShadow shadowAtlas;

#ifndef LU_SHADOW_SAMPLE_GLSL
#define LU_SHADOW_SAMPLE_GLSL

#include "shadow_common.glsl"

// WickedEngine's 16-tap Vogel disk offsets (shadowHF.hlsli).
const vec2 SHADOW_VOGEL_16[16] = vec2[16](
    vec2( 0.176776695,  0.000000000),
    vec2(-0.225670791,  0.206970446),
    vec2( 0.034572144, -0.393769890),
    vec2( 0.273828298,  0.376128286),
    vec2(-0.509464145, -0.147644311),
    vec2( 0.517990947, -0.274704307),
    vec2(-0.251283437,  0.586192369),
    vec2(-0.213076457, -0.650013089),
    vec2( 0.654032648,  0.320496410),
    vec2(-0.766213417,  0.174348325),
    vec2( 0.453363121, -0.680876255),
    vec2( 0.145410866,  0.844577909),
    vec2(-0.742994726, -0.491009951),
    vec2( 0.916328073, -0.159712851),
    vec2(-0.625838637,  0.717830062),
    vec2(-0.070675761, -0.981741548)
);

float shadowIGN(vec2 fragCoord) {
    return fract(52.9829189 * fract(dot(fragCoord, vec2(0.06711056, 0.00583715))));
}

uint resolveShadowTapCount(float viewDepth) {
    uint taps = shadowConfig.tapCount;
    if (taps == 255u) {
        if (viewDepth <= 18.0) return 16u;
        if (viewDepth <= 45.0) return 8u;
        if (viewDepth <= 90.0) return 4u;
        return 1u;
    }
    return taps;
}

float sampleShadowRectVogel(vec2 localUv,
                            float refDepth,
                            vec2 rectOrigin,
                            vec2 rectSize,
                            float penumbraScale,
                            float viewDepth,
                            bool isPointLight) {
    vec2 rcpAtlas = vec2(shadowConfig.rcpAtlasWidth, shadowConfig.rcpAtlasHeight);
    vec2 borderInset = 0.75 * rcpAtlas;
    vec2 uvMin = rectOrigin + borderInset;
    vec2 uvMax = rectOrigin + rectSize - borderInset;
    vec2 centerUv = clamp(rectOrigin + localUv * rectSize, uvMin, uvMax);

    uint taps = resolveShadowTapCount(viewDepth);
    if (taps <= 1u) {
        return texture(shadowAtlas, vec3(centerUv, refDepth));
    }

    uint stepStride = (taps <= 4u) ? 4u : ((taps <= 8u) ? 2u : 1u);
    uint sampleCount = (taps <= 4u) ? 4u : ((taps <= 8u) ? 8u : 16u);

    // Smooth penumbra radius in shadow-map texels.
    // Point lights use smaller per-face resolutions (64..256px), so keep their PCF disk compact
    // to prevent light leaking around wall corners into adjacent rooms.
    float radiusTexels = isPointLight
        ? clamp(penumbraScale * 14.0 + 1.15, 1.0, 2.25)
        : clamp(penumbraScale * 28.0 + 3.2, 2.5, 7.0);
    if (sampleCount <= 4u) {
        radiusTexels *= 0.65;
    } else if (sampleCount <= 8u) {
        radiusTexels *= 0.85;
    }
    vec2 spread = rcpAtlas * radiusTexels;

    float angle = shadowIGN(gl_FragCoord.xy) * 6.28318530718;
    float s = sin(angle);
    float c = cos(angle);
    mat2 rot = mat2(c, -s, s, c);

    float sum = 0.0;
    float weightSum = 0.0;
    for (uint i = 0u; i < sampleCount; ++i) {
        vec2 diskPt = SHADOW_VOGEL_16[i * stepStride];
        float w = 1.0 - 0.35 * dot(diskPt, diskPt);
        vec2 tapUv = clamp(centerUv + (rot * diskPt) * spread, uvMin, uvMax);
        sum += texture(shadowAtlas, vec3(tapUv, refDepth)) * w;
        weightSum += w;
    }
    return sum / max(weightSum, 1e-4);
}

bool projectDirCascade(uint matrixIdx,
                       vec3 worldPos,
                       vec3 worldNormal,
                       vec3 toLight,
                       float normalBiasMult,
                       float cascadePixelWidth,
                       out vec2 outUv,
                       out float outNdcZ,
                       out float outEdgeMax) {
    mat4 vp = shadowMatrices[matrixIdx];
    // Row 0 length of ortho VP equals 1.0 / cascadeRadius -> exact world texel size for this cascade.
    float invRadius = max(length(vec3(vp[0][0], vp[1][0], vp[2][0])), 1e-5);
    float texelWorldSize = (2.0 / invRadius) / max(cascadePixelWidth, 1.0);

    float nDotL = clamp(dot(worldNormal, toLight), 0.0, 1.0);
    float sinTheta = sqrt(max(1.0 - nDotL * nDotL, 0.0));
    vec3 biasedPos = worldPos + worldNormal * (normalBiasMult * texelWorldSize * (0.45 + 1.8 * sinTheta));

    vec4 clip = vp * vec4(biasedPos, 1.0);
    vec3 ndc = clip.xyz / max(clip.w, 1e-6);

    outEdgeMax = max(abs(ndc.x), abs(ndc.y));
    outUv = ndc.xy * 0.5 + 0.5;
    outNdcZ = ndc.z;
    return (outEdgeMax <= 0.99 && ndc.z >= 0.001 && ndc.z <= 0.999);
}

float evaluateDirectionalShadow(ShadowLightData sd, vec3 worldPos, vec3 worldNormal, vec3 lightDir, float viewDepth) {
    float cascadePxW = sd.atlasMulAdd.x * shadowConfig.atlasWidth;
    vec3 toLight = normalize(-lightDir);

    for (uint c = 0u; c < sd.cascadeCount; ++c) {
        vec2 uv;
        float ndcZ;
        float edgeMax;
        if (projectDirCascade(sd.matrixOffset + c, worldPos, worldNormal, toLight, sd.biasParams.x, cascadePxW, uv, ndcZ, edgeMax)) {
            vec2 rectOrigin = sd.atlasMulAdd.zw + vec2(float(c) * sd.atlasMulAdd.x, 0.0);
            float refDepth = clamp(ndcZ + sd.biasParams.y * 0.5, 0.0, 1.0);
            float sh = sampleShadowRectVogel(uv, refDepth, rectOrigin, sd.atlasMulAdd.xy, sd.biasParams.z, viewDepth, false);

            // Smoothly blend the outer 12% of cascade c with cascade c + 1.
            float blendFactor = clamp((edgeMax - 0.87) / 0.12, 0.0, 1.0);
            if (blendFactor > 0.0 && (c + 1u) < sd.cascadeCount) {
                vec2 uvNext;
                float ndcZNext;
                float edgeNext;
                if (projectDirCascade(sd.matrixOffset + c + 1u, worldPos, worldNormal, toLight, sd.biasParams.x, cascadePxW, uvNext, ndcZNext, edgeNext)) {
                    vec2 nextOrigin = sd.atlasMulAdd.zw + vec2(float(c + 1u) * sd.atlasMulAdd.x, 0.0);
                    float refNext = clamp(ndcZNext + sd.biasParams.y * 0.5, 0.0, 1.0);
                    float shNext = sampleShadowRectVogel(uvNext, refNext, nextOrigin, sd.atlasMulAdd.xy, sd.biasParams.z, viewDepth, false);
                    sh = mix(sh, shNext, blendFactor);
                }
            }
            return sh;
        }
    }
    return 1.0;
}

float evaluateSpotShadow(ShadowLightData sd, vec3 worldPos, vec3 worldNormal, vec3 lightPos, float viewDepth) {
    mat4 vp = shadowMatrices[sd.matrixOffset];
    // Estimate exact world-space texel size at receiver depth for slope-scaled normal-offset bias.
    vec4 rawClip = vp * vec4(worldPos, 1.0);
    if (rawClip.w <= 1e-4) {
        return 1.0;
    }
    float spotPxW = max(sd.atlasMulAdd.x * shadowConfig.atlasWidth, 1.0);
    float projScale = max(length(vec3(vp[0][0], vp[1][0], vp[2][0])), 1e-4);
    float texelWorldSize = (2.0 * rawClip.w) / (spotPxW * projScale);

    vec3 toLight = normalize(lightPos - worldPos);
    float nDotL = clamp(dot(worldNormal, toLight), 0.0, 1.0);
    float sinTheta = sqrt(max(1.0 - nDotL * nDotL, 0.0));
    vec3 biasedPos = worldPos + worldNormal * (sd.biasParams.x * texelWorldSize * (0.35 + 1.5 * sinTheta));

    vec4 clip = vp * vec4(biasedPos, 1.0);
    if (clip.w <= 1e-4) {
        return 1.0;
    }

    vec3 ndc = clip.xyz / clip.w;
    vec2 uv = ndc.xy * 0.5 + 0.5;
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 || ndc.z <= 0.0 || ndc.z >= 1.0) {
        return 1.0;
    }

    // Relative depth bias for Reverse-Z perspective (avoids overpowering small ndc.z at far distances).
    float relBias = max(ndc.z * 0.002, 1e-5);
    float refDepth = clamp(ndc.z + relBias, 0.0, 1.0);
    return sampleShadowRectVogel(uv, refDepth, sd.atlasMulAdd.zw, sd.atlasMulAdd.xy, sd.biasParams.z, viewDepth, false);
}

// Analytic cubemap projection matching kCubeFaces[6] in ShadowPackage.cpp 1:1.
// Returns (u, v, faceIndex) where (u, v) in [0, 1] and faceIndex in {0..5}.
vec3 shadowCubemapToUV(vec3 L, out float majorAxis) {
    vec3 a = abs(L);
    vec2 uv;
    float face;
    if (a.x >= a.y && a.x >= a.z) {
        majorAxis = a.x;
        float invM = 0.5 / max(majorAxis, 1e-5);
        if (L.x >= 0.0) {
            face = 0.0; // +X: right = +Z, up = +Y
            uv = vec2(0.5 + L.z * invM, 0.5 - L.y * invM);
        } else {
            face = 1.0; // -X: right = -Z, up = +Y
            uv = vec2(0.5 - L.z * invM, 0.5 - L.y * invM);
        }
    } else if (a.y >= a.x && a.y >= a.z) {
        majorAxis = a.y;
        float invM = 0.5 / max(majorAxis, 1e-5);
        if (L.y >= 0.0) {
            face = 2.0; // +Y: right = +X, up = +Z
            uv = vec2(0.5 + L.x * invM, 0.5 - L.z * invM);
        } else {
            face = 3.0; // -Y: right = +X, up = -Z
            uv = vec2(0.5 + L.x * invM, 0.5 + L.z * invM);
        }
    } else {
        majorAxis = a.z;
        float invM = 0.5 / max(majorAxis, 1e-5);
        if (L.z >= 0.0) {
            face = 4.0; // +Z: right = -X, up = +Y
            uv = vec2(0.5 - L.x * invM, 0.5 - L.y * invM);
        } else {
            face = 5.0; // -Z: right = +X, up = +Y
            uv = vec2(0.5 + L.x * invM, 0.5 - L.y * invM);
        }
    }
    return vec3(clamp(uv, vec2(0.0), vec2(1.0)), face);
}

float evaluatePointShadow(ShadowLightData sd, vec3 worldPos, vec3 worldNormal, vec3 lightPos, float viewDepth) {
    vec3 rawL = worldPos - lightPos;
    float rawMajor = max(abs(rawL.x), max(abs(rawL.y), abs(rawL.z)));
    if (rawMajor <= 1e-4) {
        return 1.0;
    }

    // Slope-scaled normal offset bias clamped tightly so low-res cubemap faces never push
    // shadow samples across solid wall corners into adjacent rooms.
    float facePxW = max(sd.atlasMulAdd.x * shadowConfig.atlasWidth, 1.0);
    float texelWorldSize = (2.0 * rawMajor) / facePxW;
    vec3 toLight = normalize(-rawL);
    float nDotL = clamp(dot(worldNormal, toLight), 0.0, 1.0);
    float sinTheta = sqrt(max(1.0 - nDotL * nDotL, 0.0));
    float normalOffset = min(sd.biasParams.x * texelWorldSize * (0.25 + 0.65 * sinTheta), 0.14);
    vec3 biasedPos = worldPos + worldNormal * normalOffset;

    float majorAxis;
    vec3 uvFace = shadowCubemapToUV(biasedPos - lightPos, majorAxis);
    uint faceIdx = uint(uvFace.z);

    // If this cubemap face was frustum-culled, or not packed into the visible-face strip, return lit cleanly.
    if (((sd.flags >> (8u + faceIdx)) & 1u) == 0u) {
        return 1.0;
    }
    uint packedSlot = (sd.matrixOffset >> (faceIdx * 3u)) & 7u;
    if (packedSlot >= 6u) {
        return 1.0;
    }

    // Analytic Reverse-Z depth directly from major axis (zero matrix-array reads!).
    float ndcZ = sd.cubeDepthRemap.x / max(majorAxis, 1e-3) + sd.cubeDepthRemap.y;
    if (ndcZ <= 0.0 || ndcZ >= 1.0) {
        return 1.0;
    }

    float relBias = max(ndcZ * 0.0015, 1e-5);
    float refDepth = clamp(ndcZ + relBias, 0.0, 1.0);
    vec2 faceOrigin = sd.atlasMulAdd.zw + vec2(float(packedSlot) * sd.atlasMulAdd.x, 0.0);
    return sampleShadowRectVogel(uvFace.xy, refDepth, faceOrigin, sd.atlasMulAdd.xy, sd.biasParams.z, viewDepth, true);
}

vec3 evaluateShadowDebugTint(uint shadowIndex, vec3 worldPos, vec3 worldNormal) {
    if (shadowConfig.debugMode != 2u || shadowConfig.enabled == 0u || shadowIndex == SHADOW_INVALID_INDEX) {
        return vec3(1.0);
    }
    ShadowLightData sd = shadowLights[shadowIndex];
    if ((sd.flags & SHADOW_FLAG_VALID) == 0u || sd.lightType != SHADOW_LIGHT_DIRECTIONAL) {
        return vec3(1.0);
    }
    const vec3 kCascadeColors[4] = vec3[4](
        vec3(1.0, 0.35, 0.35), // Cascade 0: Red
        vec3(0.35, 1.0, 0.35), // Cascade 1: Green
        vec3(0.35, 0.55, 1.0), // Cascade 2: Blue
        vec3(1.0, 0.90, 0.30)  // Cascade 3: Yellow
    );
    float cascadePxW = sd.atlasMulAdd.x * shadowConfig.atlasWidth;
    for (uint c = 0u; c < sd.cascadeCount; ++c) {
        vec2 uv;
        float ndcZ;
        float edgeMax;
        if (projectDirCascade(sd.matrixOffset + c, worldPos, worldNormal, vec3(0.0, 1.0, 0.0), sd.biasParams.x, cascadePxW, uv, ndcZ, edgeMax)) {
            return kCascadeColors[min(c, 3u)];
        }
    }
    return vec3(0.6, 0.6, 0.6);
}

float evaluateShadow(uint shadowIndex,
                     vec3 worldPos,
                     vec3 worldNormal,
                     vec3 lightPos,
                     vec3 lightDir,
                     float viewDepth) {
    if (shadowConfig.enabled == 0u || shadowIndex == SHADOW_INVALID_INDEX) {
        return 1.0;
    }

    ShadowLightData sd = shadowLights[shadowIndex];
    if ((sd.flags & SHADOW_FLAG_VALID) == 0u) {
        return 1.0;
    }

    if (sd.lightType == SHADOW_LIGHT_DIRECTIONAL) {
        float sh = evaluateDirectionalShadow(sd, worldPos, worldNormal, lightDir, viewDepth);
        float maxDist = max(sd.biasParams.w, 1.0);
        float fade = smoothstep(maxDist * 0.85, maxDist, viewDepth);
        return mix(sh, 1.0, fade);
    }

    if (sd.lightType == SHADOW_LIGHT_SPOT) {
        float sh = evaluateSpotShadow(sd, worldPos, worldNormal, lightPos, viewDepth);
        float maxDist = max(sd.biasParams.w, 1.0);
        float fade = smoothstep(maxDist * 0.85, maxDist, viewDepth);
        return mix(sh, 1.0, fade);
    }

    if (sd.lightType == SHADOW_LIGHT_POINT) {
        float sh = evaluatePointShadow(sd, worldPos, worldNormal, lightPos, viewDepth);
        float maxDist = max(sd.biasParams.w, 1.0);
        float fade = smoothstep(maxDist * 0.85, maxDist, viewDepth);
        return mix(sh, 1.0, fade);
    }

    return 1.0;
}

#endif // LU_SHADOW_SAMPLE_GLSL
