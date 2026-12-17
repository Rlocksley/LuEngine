#version 460
#extension GL_EXT_buffer_reference2 : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_ARB_shader_draw_parameters : require
#extension GL_ARB_shader_viewport_layer_array : enable
#include "shadow_common.glsl"
#include "foliage_wind.glsl"

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec4 inColor;
layout(location = 3) in vec2 inTexCoord;

struct Transform {
    mat4 model;
    mat4 normal;
    vec4 scale;
    vec4 rotation;
    vec4 position;
};

struct FoliageInstance {
    vec4 posScale;     // xyz = local position, w = height scale
    vec4 rotBendPhase; // x = yaw, y = natural arch, z = width scale, w = phase
    vec4 colorAoType;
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

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer FoliageInstanceBuffer {
    FoliageInstance values[];
};

layout(set = 0, binding = 0) readonly buffer ShadowViewBuffer {
    ShadowView views[];
} shadowViews;

layout(set = 0, binding = 1, std430) readonly buffer ParentTransformBuffer {
    Transform values[];
} parentTransforms;

layout(set = 0, binding = 2, std430) readonly buffer MultiMeshBuffer {
    MultiMesh values[];
} multiMeshes;

layout(set = 0, binding = 3, std430) readonly buffer MultiMeshParamsBuffer {
    MultiMeshParams values[];
} multiMeshParams;

layout(set = 0, binding = 4) readonly buffer ShadowMMVisibleItemBuffer {
    ShadowMeshDrawItem items[];
} visibleItems;

layout(set = 0, binding = 5) uniform CameraBuffer {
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

layout(push_constant) uniform ShadowMMDrawPush {
    uint viewStart;
    uint drawOffset;
} pc;

void main() {
    ShadowMeshDrawItem item = visibleItems.items[pc.drawOffset + uint(gl_DrawID)];
    MultiMesh mm = multiMeshes.values[item.meshId];
    FoliageInstanceBuffer instBuf = FoliageInstanceBuffer(mm.meshInstanceBufferAddress[0]);
    FoliageInstance inst = instBuf.values[gl_InstanceIndex];
    Transform parent = parentTransforms.values[mm.transformId];
    MultiMeshParams mp = multiMeshParams.values[item.meshId];

    float h = clamp(inTexCoord.y, 0.0, 1.0);
    float yaw = inst.rotBendPhase.x;
    float naturalArch = inst.rotBendPhase.y;
    float widthScale = inst.rotBendPhase.z;
    float phase = inst.rotBendPhase.w;
    float heightScale = inst.posScale.w;

    vec3 baseLocal = inst.posScale.xyz;
    vec3 baseWorld = (parent.model * vec4(baseLocal, 1.0)).xyz;
    float cYaw = cos(yaw);
    float sYaw = sin(yaw);
    vec2 bladeForward = vec2(-sYaw, cYaw);

    vec3 localP = vec3(inPosition.x * widthScale, inPosition.y * heightScale, inPosition.z * widthScale);
    vec3 localN = normalize(inNormal);
    vec3 p = vec3(localP.x * cYaw - localP.z * sYaw, localP.y, localP.x * sYaw + localP.z * cYaw);
    vec3 n = vec3(localN.x * cYaw - localN.z * sYaw, localN.y, localN.x * sYaw + localN.z * cYaw);

    float dummyGust = 0.0;
    foliageDeformBlade(p, n, baseWorld, bladeForward, h, naturalArch, phase, camera.time, mp.params, dummyGust);

    vec4 worldPos = parent.model * vec4(baseLocal + p, 1.0);
    ShadowView sv = shadowViews.views[pc.viewStart + item.viewportIndex];
    gl_Position = sv.viewProj * worldPos;
    gl_ViewportIndex = int(item.viewportIndex);
}
