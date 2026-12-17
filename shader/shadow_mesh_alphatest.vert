#version 460
#extension GL_ARB_shader_viewport_layer_array : enable
#include "shadow_common.glsl"

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec4 inColor;
layout(location = 3) in vec2 inTexCoord;

layout(location = 0) out vec2 outTexCoord;
layout(location = 1) flat out uint outAlbedoTexId;
layout(location = 2) flat out float outAlphaMult;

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

struct Mesh {
    Material material;
    uint transformId;
    uint pipelineId;
    uint meshInfoId;
    uint valid;
    uint localTransformId;
    uint flags;
    uint pad2;
    uint pad3;
};

layout(set = 0, binding = 0) readonly buffer ShadowViewBuffer {
    ShadowView views[];
} shadowViews;

layout(set = 0, binding = 1) readonly buffer TransformBuffer {
    Transform transforms[];
} transforms;

layout(set = 0, binding = 2) readonly buffer MeshBuffer {
    Mesh meshes[];
} meshes;

layout(set = 0, binding = 3) readonly buffer ShadowAlphaVisibleItemBuffer {
    ShadowMeshDrawItem items[];
} visibleItems;

layout(push_constant) uniform ShadowDrawPush {
    uint viewStart;
} pc;

void main() {
    ShadowMeshDrawItem item = visibleItems.items[gl_InstanceIndex];
    Mesh mesh = meshes.meshes[item.meshId];
    Transform worldT = transforms.transforms[mesh.transformId];
    Transform localT = transforms.transforms[mesh.localTransformId];
    vec4 worldPos = worldT.model * localT.model * vec4(inPosition, 1.0);
    ShadowView sv = shadowViews.views[pc.viewStart + item.viewportIndex];
    gl_Position = sv.viewProj * worldPos;
    gl_ViewportIndex = int(item.viewportIndex);

    outTexCoord = inTexCoord;
    outAlbedoTexId = mesh.material.textureIds.x;
    outAlphaMult = inColor.a * mesh.material.albedo.a;
}
