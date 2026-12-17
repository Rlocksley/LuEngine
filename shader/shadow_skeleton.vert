#version 460
#extension GL_ARB_shader_viewport_layer_array : enable
#include "shadow_common.glsl"

#define MAX_BONES_PER_SKELETON 128u
#define MATS_PER_SKELETON (2u * MAX_BONES_PER_SKELETON)

layout(location = 0) in vec3 inPosition;
layout(location = 1) in ivec4 inBones;
layout(location = 2) in vec4 inWeights;
layout(location = 3) in int inNodeIndex;

struct Transform {
    mat4 model;
    mat4 normal;
    vec4 scale;
    vec4 rotation;
    vec4 position;
};

struct Material {
    uvec4 textureIds;
    vec4 albedo;
    vec4 ambient;
    vec4 emission;
    float roughness;
    float metallic;
    uint emissionTextureId;
    uint pad0;
};

struct SkeletonMesh {
    Material material;
    uint transformId;
    uint pipelineId;
    uint meshInfoId;
    uint skeletonId;
    uint nodeIndex;
    uint valid;
    uint localTransformId;
    uint pad1;
};

layout(set = 0, binding = 0) readonly buffer ShadowViewBuffer {
    ShadowView views[];
} shadowViews;

layout(set = 0, binding = 1) readonly buffer TransformBuffer {
    Transform transforms[];
} transforms;

layout(set = 0, binding = 2) readonly buffer SkeletonMeshBuffer {
    SkeletonMesh meshes[];
} meshes;

layout(set = 0, binding = 3) readonly buffer SkeletonBuffer {
    mat4 data[];
} skeletons;

layout(set = 0, binding = 4) readonly buffer ShadowSkelVisibleItemBuffer {
    ShadowMeshDrawItem items[];
} visibleItems;

layout(push_constant) uniform ShadowDrawPush {
    uint viewStart;
} pc;

void main() {
    ShadowMeshDrawItem item = visibleItems.items[gl_InstanceIndex];
    SkeletonMesh mesh = meshes.meshes[item.meshId];
    Transform worldT = transforms.transforms[mesh.transformId];
    Transform localT = transforms.transforms[mesh.localTransformId];
    uint base = mesh.skeletonId * MATS_PER_SKELETON;

    mat4 skinMatrix;
    if (mesh.nodeIndex != 0xFFFFFFFFu) {
        skinMatrix = skeletons.data[base + MAX_BONES_PER_SKELETON + mesh.nodeIndex];
    } else if (inNodeIndex == -1) {
        skinMatrix = inWeights.x * skeletons.data[base + uint(inBones.x)]
                   + inWeights.y * skeletons.data[base + uint(inBones.y)]
                   + inWeights.z * skeletons.data[base + uint(inBones.z)]
                   + inWeights.w * skeletons.data[base + uint(inBones.w)];
    } else {
        skinMatrix = skeletons.data[base + MAX_BONES_PER_SKELETON + uint(inNodeIndex)];
    }

    vec4 worldPos = worldT.model * localT.model * skinMatrix * vec4(inPosition, 1.0);
    ShadowView sv = shadowViews.views[pc.viewStart + item.viewportIndex];
    gl_Position = sv.viewProj * worldPos;
    gl_ViewportIndex = int(item.viewportIndex);
}
