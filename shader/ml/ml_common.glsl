#ifndef LU_ML_COMMON_GLSL
#define LU_ML_COMMON_GLSL

#extension GL_EXT_buffer_reference : require
#extension GL_EXT_scalar_block_layout : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_KHR_shader_subgroup_basic : require
#extension GL_KHR_shader_subgroup_arithmetic : require

// Generic 64-bit Buffer Device Address (BDA) tensor pointer types.
// Allows arbitrary n-D BufferTensor views & slices via push constants without descriptor churn.
layout(buffer_reference, scalar, buffer_reference_align = 4) buffer FloatBuf {
    float data[];
};

layout(buffer_reference, scalar, buffer_reference_align = 4) readonly buffer ReadonlyFloatBuf {
    float data[];
};

layout(buffer_reference, scalar, buffer_reference_align = 4) buffer UintBuf {
    uint data[];
};

// Viridis-inspired perceptual colormap for visualizing scalar tensors in [0, 1].
vec3 mlColormapViridis(float t) {
    t = clamp(t, 0.0, 1.0);
    const vec3 c0 = vec3(0.267, 0.005, 0.329);
    const vec3 c1 = vec3(0.229, 0.322, 0.545);
    const vec3 c2 = vec3(0.128, 0.566, 0.551);
    const vec3 c3 = vec3(0.369, 0.789, 0.383);
    const vec3 c4 = vec3(0.993, 0.906, 0.144);
    if (t < 0.25) return mix(c0, c1, t * 4.0);
    if (t < 0.50) return mix(c1, c2, (t - 0.25) * 4.0);
    if (t < 0.75) return mix(c2, c3, (t - 0.50) * 4.0);
    return mix(c3, c4, (t - 0.75) * 4.0);
}

#endif // LU_ML_COMMON_GLSL
