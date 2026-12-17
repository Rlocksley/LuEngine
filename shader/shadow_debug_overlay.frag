#version 460

layout(location = 0) in vec2 inUv;
layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform sampler2D shadowAtlasRaw;

layout(push_constant) uniform DebugOverlayPush {
    vec2 usedUvScale; // (usedWidth / atlasWidth, usedHeight / atlasHeight)
} pc;

void main() {
    // Crisp 1-pixel border around the PiP preview.
    if (inUv.x < 0.008 || inUv.x > 0.992 || inUv.y < 0.008 || inUv.y > 0.992) {
        outColor = vec4(0.95, 0.78, 0.25, 1.0);
        return;
    }

    vec2 sampleUv = inUv * pc.usedUvScale;
    float d = texture(shadowAtlasRaw, sampleUv).r;
    // Reverse-Z: 0.0 = empty/far background, 1.0 = near caster.
    float vis = (d > 0.00001) ? mix(0.18, 1.0, pow(clamp(d, 0.0, 1.0), 0.55)) : 0.03;
    vec3 col = mix(vec3(0.04, 0.06, 0.12), vec3(0.95, 0.97, 1.0), vis);
    outColor = vec4(col, 1.0);
}
