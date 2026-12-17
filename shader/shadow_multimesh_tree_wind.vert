#version 460
#extension GL_EXT_buffer_reference2 : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_ARB_shader_draw_parameters : require
#extension GL_ARB_shader_viewport_layer_array : enable
#include "shadow_common.glsl"
#include "flora_wind_pivot.glsl"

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

struct Material {
    uvec4 texturesIds;
    vec4 albedo;
    vec4 ambient;
    vec4 emission;
    float roughness;
    float metallic;
    uint emissionTextureId;
    uint pad1;
};

struct MeshInstance {
    Material material;
    Transform transform;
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

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer MeshInstanceBuffer {
    MeshInstance values[];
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
    MeshInstanceBuffer instBuf = MeshInstanceBuffer(mm.meshInstanceBufferAddress[0]);
    MeshInstance inst = instBuf.values[gl_InstanceIndex];
    Transform parent = parentTransforms.values[mm.transformId];
    MultiMeshParams mp = multiMeshParams.values[item.meshId];

    mat4 model = parent.model * inst.transform.model;
    vec3 instOriginWorld = (model * vec4(0.0, 0.0, 0.0, 1.0)).xyz;
    vec3 worldPos = (model * vec4(inPosition, 1.0)).xyz;
    vec3 worldNormal = normalize((parent.normal * inst.transform.normal * vec4(inNormal, 0.0)).xyz);

    float leafTipMask = clamp(1.0 - inTexCoord.y, 0.0, 1.0);
    floraWindPivotDeform(worldPos, worldNormal, instOriginWorld, inPosition, leafTipMask, camera.time, mp.params);

    ShadowView sv = shadowViews.views[pc.viewStart + item.viewportIndex];
    gl_Position = sv.viewProj * vec4(worldPos, 1.0);
    gl_ViewportIndex = int(item.viewportIndex);
}
