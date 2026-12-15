#version 460
#extension GL_EXT_buffer_reference2 : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_ARB_shader_draw_parameters : require
#include "flora_wind_pivot.glsl"

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec4 inColor;
layout(location = 3) in vec2 inTexCoord;

layout(location = 0) out vec3 outWorldNormal;
layout(location = 1) out vec4 outColor;
layout(location = 2) out vec2 outTexCoord;
layout(location = 3) flat out vec4 outMaterialAlbedo;
layout(location = 4) flat out vec4 outMaterialAmbient;
layout(location = 5) out vec3 outWorldPos;
layout(location = 6) flat out vec4 outMaterialEmission;
layout(location = 7) flat out uvec4 outTextureIds;
layout(location = 8) flat out uint outEmissionTextureId;
layout(location = 9) flat out vec2 outRoughnessMetallic;
layout(location = 10) flat out uint outMultiMeshId;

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

void main() {
    MultiMesh mesh = multiMeshes.values[gl_DrawID];
    MeshInstanceBuffer transformBuffer = MeshInstanceBuffer(mesh.meshInstanceBufferAddress[0]);
    MeshInstance instance = transformBuffer.values[gl_InstanceIndex];
    Transform parent = parentTransforms.values[mesh.transformId];
    MultiMeshParams mp = multiMeshParams.values[gl_DrawID];

    mat4 model = parent.model * instance.transform.model;
    vec3 instOriginWorld = (model * vec4(0.0, 0.0, 0.0, 1.0)).xyz;
    vec3 worldPos = (model * vec4(inPosition, 1.0)).xyz;
    vec3 worldNormal = normalize((parent.normal * instance.transform.normal * vec4(inNormal, 0.0)).xyz);

    // Botanical cards have stem at v=1.0 and leaf tip at v=0.0
    float leafTipMask = clamp(1.0 - inTexCoord.y, 0.0, 1.0);
    floraWindPivotDeform(worldPos, worldNormal, instOriginWorld, inPosition, leafTipMask, camera.time, mp.params);

    gl_Position = camera.viewProjection * vec4(worldPos, 1.0);
    outWorldNormal = worldNormal;
    outColor = inColor;
    outTexCoord = inTexCoord;
    outMaterialAlbedo = instance.material.albedo;
    outMaterialAmbient = instance.material.ambient;
    outWorldPos = worldPos;
    outMaterialEmission = instance.material.emission;
    outTextureIds = instance.material.texturesIds;
    outEmissionTextureId = instance.material.emissionTextureId;
    outRoughnessMetallic = vec2(instance.material.roughness, instance.material.metallic);
    outMultiMeshId = uint(gl_DrawID);
}
