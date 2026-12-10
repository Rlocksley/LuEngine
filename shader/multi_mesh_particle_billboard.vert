#version 460
#extension GL_EXT_buffer_reference2 : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_ARB_shader_draw_parameters : require

// =============================================================================
// multi_mesh_particle_billboard.vert
//
// Compact 64-byte ParticleInstance billboard vertex shader.
// Features:
//   - Degenerate triangle collapse when nearFade <= 0.005 (0 wasted fragments!)
//   - Maximum clip-space billboard radius clamp (prevents single quad eating 100% screen)
//   - Automatic opacity compensation forwarded from multi_mesh_cull.comp (cullStates.y)
// =============================================================================

layout(location = 0) in vec3 inPosition;
layout(location = 3) in vec2 inTexCoord;

layout(location = 0) out vec2 outUV;
layout(location = 1) flat out vec4 outState;     // age01, life, seed, clock
layout(location = 2) flat out vec4 outLook;      // brightness, opacityComp, nearFade, speed2
layout(location = 3) flat out vec3 outTint;
layout(location = 4) out vec3 outLocalPos;
layout(location = 5) out float outViewDepth;     // positive distance along camera view space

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

struct MultiMeshParams {
    vec4 params[8];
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

layout(set = 0, binding = 3, std430) readonly buffer MultiMeshParamsBuffer {
    MultiMeshParams values[];
} multiMeshParams;

layout(set = 0, binding = 9, std430) readonly buffer MultiMeshCullStateBuffer {
    vec4 values[];
} cullStates;

void main() {
    MultiMesh mesh = multiMeshes.values[gl_DrawID];
    ParticleInstanceBuffer instBuf = ParticleInstanceBuffer(mesh.meshInstanceBufferAddress[0]);
    ParticleInstance inst = instBuf.values[gl_InstanceIndex];
    Transform parent = parentTransforms.values[mesh.transformId];
    MultiMeshParams mp = multiMeshParams.values[gl_DrawID];
    vec4 cullState = cullStates.values[gl_DrawID];

    vec3 localCenter = inst.posSize.xyz;
    float size = inst.posSize.w;
    vec3 velocity = inst.velRoll.xyz;
    float roll = inst.velRoll.w;
    float age = inst.ageLifeSeedClk.x;
    float life = max(inst.ageLifeSeedClk.y, 1e-3);
    int kind = int(mp.params[2].z + 0.5);
    float stretch = mp.params[2].w;
    bool alignToVelocity = (kind == 2);

    mat3 parentRot = mat3(parent.model);
    float parentScale = length(parent.model[0].xyz);
    vec3 worldCenter = (parent.model * vec4(localCenter, 1.0)).xyz;

    float distToCam = length(worldCenter - camera.camPos.xyz);
    float nearFade = smoothstep(camera.nearClip + 0.12, camera.nearClip + 0.65 + 0.5 * size * parentScale, distToCam);

    // Collapse invisible / near-clipped quads to a degenerate off-screen point (0 fragments!)
    if (nearFade <= 0.005 || size <= 0.001 || inst.ageLifeSeedClk.y <= 0.0) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        outUV = vec2(0.0);
        outState = vec4(0.0);
        outLook = vec4(0.0);
        outTint = vec3(0.0);
        outLocalPos = vec3(0.0);
        outViewDepth = 0.0;
        return;
    }

    // Clamp world billboard size when very close so a single smoke puff never covers 100% of screen
    float maxWorldSize = (kind == 2) ? (distToCam * 0.25) : (distToCam * 0.55);
    float clampedSize = min(size * parentScale, maxWorldSize);

    vec3 camRight = vec3(camera.view[0][0], camera.view[1][0], camera.view[2][0]);
    vec3 camUp    = vec3(camera.view[0][1], camera.view[1][1], camera.view[2][1]);

    vec2 upScreen = vec2(camRight.y, camUp.y);
    float upLen = length(upScreen);
    upScreen = (upLen > 1e-3) ? upScreen / upLen : vec2(0.0, 1.0);
    vec3 axisY = camRight * upScreen.x + camUp * upScreen.y;
    vec3 axisX = camRight * upScreen.y - camUp * upScreen.x;

    vec3 velWorld = parentRot * velocity;
    vec2 v2 = vec2(dot(velWorld, axisX), dot(velWorld, axisY));
    float speed2 = length(v2);

    if (alignToVelocity) {
        vec2 d = (speed2 > 1e-3) ? v2 / speed2 : vec2(0.0, 1.0);
        vec3 ax = axisX * d.y - axisY * d.x;
        vec3 ay = axisX * d.x + axisY * d.y;
        axisX = ax;
        axisY = ay;
    } else if (roll != 0.0) {
        float c = cos(roll), s = sin(roll);
        vec3 ax = axisX * c + axisY * s;
        vec3 ay = axisY * c - axisX * s;
        axisX = ax;
        axisY = ay;
    }

    float lenY = 1.0 + stretch * speed2 * 1.6;
    vec2 uv = inTexCoord * 2.0 - 1.0;
    vec3 offsetWorld = (axisX * uv.x + axisY * uv.y * lenY) * (0.5 * clampedSize);
    vec3 worldPos = worldCenter + offsetWorld;

    vec4 viewPos = camera.view * vec4(worldPos, 1.0);
    gl_Position = camera.projection * viewPos;

    float opacityComp = clamp(cullState.y, 1.0, 4.0);

    outUV = uv;
    outState = vec4(clamp(age / life, 0.0, 1.0), life, inst.ageLifeSeedClk.z, inst.ageLifeSeedClk.w);
    outLook = vec4(inst.colorFlags.w, opacityComp, nearFade, speed2);
    outTint = inst.colorFlags.rgb;
    outLocalPos = localCenter + inverse(parentRot) * offsetWorld;
    outViewDepth = length(viewPos.xyz);
}
