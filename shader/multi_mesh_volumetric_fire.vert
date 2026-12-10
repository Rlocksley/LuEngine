#version 460
#extension GL_EXT_buffer_reference2 : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_ARB_shader_draw_parameters : require

// =============================================================================
// multi_mesh_volumetric_fire.vert
//
// Instanced single-proxy volumetric SDF fire vertex shader.
// Draws a unit cube [-0.5, 0.5]^3 (cullMode = FRONT, so back faces render even
// when the camera flies directly inside the flame volume!).
// Uses compact 64-byte ParticleInstance:
//   posSize        = (localOffset.xyz, uniformScale)
//   velRoll        = (baseRadius, flameHeight, intensity, seed)
//   ageLifeSeedClk = (turbStrength, flickerSpeed, coreTightness, unused)
//   colorFlags     = (tint.rgb, glowStrength)
// =============================================================================

layout(location = 0) in vec3 inPosition;

layout(location = 0) out vec3 outLocalPos;          // back-face vertex in fire-local space (base at y = 0)
layout(location = 1) flat out vec3 outLocalCamPos;  // camera position in fire-local space
layout(location = 2) flat out vec3 outHalfExtents;  // AABB half extents around (0, halfExtents.y, 0)
layout(location = 3) flat out vec4 outFireDims;     // baseRadius, flameHeight, intensity, seed
layout(location = 4) flat out vec4 outFireTuning;   // turbStrength, flickerSpeed, coreTightness, glowStrength
layout(location = 5) flat out vec3 outTint;
layout(location = 6) flat out mat4 outLocalToWorld;

struct Transform {
    mat4 model;
    mat4 normal;
    vec4 scale;
    vec4 rotation;
    vec4 position;
};

struct ParticleInstance {
    vec4 posSize;
    vec4 velRoll;
    vec4 ageLifeSeedClk;
    vec4 colorFlags;
};

struct MultiMesh {
    uint transformId;
    uint computePipeId;
    uint pipelineId;
    uint meshInfoId;
    uint size;
    uint valid;
    uint mode;
    uint format;
    uint64_t meshInstanceBufferAddress[2];
    vec4 cullSphere;
};

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer ParticleInstanceBuffer {
    ParticleInstance values[];
};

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

layout(set = 0, binding = 1, std430) readonly buffer ParentTransformBuffer {
    Transform values[];
} parentTransforms;

layout(set = 0, binding = 2, std430) readonly buffer MultiMeshBuffer {
    MultiMesh values[];
} multiMeshes;

void main() {
    MultiMesh mesh = multiMeshes.values[gl_DrawID];
    ParticleInstanceBuffer instBuf = ParticleInstanceBuffer(mesh.meshInstanceBufferAddress[0]);
    ParticleInstance inst = instBuf.values[gl_InstanceIndex];
    Transform parent = parentTransforms.values[mesh.transformId];

    float scale = max(inst.posSize.w, 0.05);
    float baseRadius  = max(inst.velRoll.x, 0.15);
    float flameHeight = max(inst.velRoll.y, 0.40);

    // Bounding volume encloses the flickering flame tongues + soft outer glow halo.
    vec3 halfExtents = vec3(baseRadius * 2.25, flameHeight * 0.72, baseRadius * 2.25);

    // Shift unit cube [-0.5, 0.5]^3 so its bottom rests slightly below y = 0 (at -0.15)
    // and top reaches ~1.30 * flameHeight.
    vec3 localCenterOffset = vec3(0.0, halfExtents.y - 0.12, 0.0);
    vec3 localPos = localCenterOffset + inPosition * (halfExtents * 2.0);

    // Build fire-local -> world matrix (parent transform * instance offset & uniform scale)
    mat4 instModel = mat4(
        vec4(scale, 0.0, 0.0, 0.0),
        vec4(0.0, scale, 0.0, 0.0),
        vec4(0.0, 0.0, scale, 0.0),
        vec4(inst.posSize.xyz, 1.0)
    );
    mat4 localToWorld = parent.model * instModel;
    mat4 worldToLocal = inverse(localToWorld);

    vec4 worldPos = localToWorld * vec4(localPos, 1.0);
    gl_Position = camera.viewProjection * worldPos;

    outLocalPos = localPos;
    outLocalCamPos = (worldToLocal * vec4(camera.camPos.xyz, 1.0)).xyz;
    outHalfExtents = halfExtents;
    outFireDims = vec4(baseRadius, flameHeight, max(inst.velRoll.z, 0.1), inst.velRoll.w);
    outFireTuning = vec4(
        max(inst.ageLifeSeedClk.x, 0.2),
        max(inst.ageLifeSeedClk.y, 0.3),
        clamp(inst.ageLifeSeedClk.z, 0.2, 2.0),
        max(inst.colorFlags.w, 0.0)
    );
    outTint = inst.colorFlags.rgb;
    outLocalToWorld = localToWorld;
}
