#version 460

// Depth-aware bilateral upsample & premultiplied composite of the half-resolution
// volumetric target (SDF fire, smoke, glow) onto the full-resolution scene.
layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform sampler2D volumetricColor;
layout(set = 0, binding = 1) uniform sampler2D sceneDepth;

void main() {
    vec2 fullTexSize = vec2(textureSize(sceneDepth, 0));
    vec2 inUV = gl_FragCoord.xy / fullTexSize;
    vec2 halfTexSize = vec2(textureSize(volumetricColor, 0));
    vec2 halfTexel = 1.0 / halfTexSize;

    // 4-tap bilateral upsample around the current UV weighted by full-res depth similarity
    // to reduce haloing along sharp foreground edges (e.g. logs in front of flames).
    float centerDepth = texture(sceneDepth, inUV).r;

    vec2 baseUV = (floor(inUV * halfTexSize - 0.5) + 0.5) * halfTexel;
    vec2 f = clamp((inUV - baseUV) * halfTexSize, 0.0, 1.0);

    vec2 offsets[4] = vec2[4](
        vec2(0.0, 0.0),
        vec2(halfTexel.x, 0.0),
        vec2(0.0, halfTexel.y),
        vec2(halfTexel.x, halfTexel.y)
    );
    float bilinearW[4] = float[4](
        (1.0 - f.x) * (1.0 - f.y),
        f.x * (1.0 - f.y),
        (1.0 - f.x) * f.y,
        f.x * f.y
    );

    vec4 accum = vec4(0.0);
    float weightSum = 0.0;
    for (int i = 0; i < 4; ++i) {
        vec2 sampleUV = clamp(baseUV + offsets[i], halfTexel * 0.5, 1.0 - halfTexel * 0.5);
        float sampleDepth = texture(sceneDepth, sampleUV).r;
        float depthDiff = abs(centerDepth - sampleDepth);
        float depthWeight = exp(-depthDiff * 180.0);
        float w = bilinearW[i] * (0.05 + 0.95 * depthWeight);
        accum += texture(volumetricColor, sampleUV) * w;
        weightSum += w;
    }

    vec4 vol = (weightSum > 1e-5) ? (accum / weightSum) : texture(volumetricColor, inUV);
    if (dot(vol.rgb, vec3(1.0)) <= 1e-5 && vol.a <= 1e-5) {
        discard;
    }
    // Premultiplied output: pipeline blends ONE + ONE_MINUS_SRC_ALPHA.
    outColor = vol;
}
