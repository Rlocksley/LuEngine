#version 460

layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform sampler2D uAccum;
layout(set = 0, binding = 1) uniform sampler2D uReveal;

void main() {
    ivec2 coord = ivec2(gl_FragCoord.xy);
    float reveal = texelFetch(uReveal, coord, 0).r;
    if (reveal >= 0.9999) {
        discard;
    }

    vec4 accum = texelFetch(uAccum, coord, 0);
    if (isinf(max(max(abs(accum.r), abs(accum.g)), max(abs(accum.b), abs(accum.a))))) {
        accum.rgb = vec3(accum.a);
    }

    vec3 averageColor = accum.rgb / max(accum.a, 1e-5);
    outColor = vec4(averageColor, clamp(1.0 - reveal, 0.0, 1.0));
}
