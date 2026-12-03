#version 460

// Shared vertex shader for all analytical SDF UI pipelines (mesh2d_ui.frag, mesh2d_ui_surface.frag,
// mesh2d_ui_soft.frag, mesh2d_ui_progress.frag, mesh2d_ui_edge.frag).
// The mesh is a unit square (0,0)..(1,1) with uv (0,0)..(1,1); the quad is padded by 1 pixel on each side
// so anti-aliased SDF edges never clip against the quad boundary.
layout(location = 0) in vec2 inPosition;
layout(location = 1) in vec2 inUv;
layout(location = 2) in vec4 inColor;

layout(location = 0) out vec4 outColor;
layout(location = 1) out vec2 outUv;
layout(location = 2) flat out uint outTextureId;
layout(location = 3) flat out uint outMeshId;
layout(location = 4) out vec2 outClip;
layout(location = 5) out vec2 outLocal;            // 0..1 inside the unexpanded quad
layout(location = 6) flat out vec2 outSize;        // size of the shape in local/world pixels
layout(location = 7) flat out vec4 outParams;      // Mesh2D::params
layout(location = 8) flat out vec4 outBorder;      // Mesh2D::uvRect (legacy border color when untextured, or uvRect)
layout(location = 9) flat out vec4 outExtra;       // Mesh2D::extra (border RGBA when textured, or extended shader params)
layout(location = 10) flat out float outTime;      // Camera2DBuffer::time

struct Transform2D{
    mat4 model;
    vec2 position;
    vec2 scale;
    vec4 rotation;
    uint positionZ;
    uint pad0;
    uint pad1;
    uint pad2;
};

struct Mesh2D{
    vec4 color;
    vec4 uvRect;          // u offset, v offset, u scale, v scale
    vec4 params;
    vec4 extra;
    uint textureId;
    uint transform2DId;
    uint pipelineId;
    uint meshInfoId;
    uint valid;
    uint clip2DId;
    uint pad1;
    uint pad2;
};
struct Clip2D { vec2 position; vec2 size; };

layout(set = 0, binding = 0) uniform Camera2DBuffer {
    mat4 viewProjection;  // world pixels -> clip space xy
    mat4 view;            // world pixels -> screen pixels
    vec2 position;
    vec2 screenSize;
    float zoom;
    float rotation;
    float deltaTime;
    float time;
} camera;

layout(set = 0, binding = 1) readonly buffer Transform2DBuffer {
    Transform2D transforms[];
} transforms;

layout(set = 0, binding = 2) readonly buffer Mesh2DBuffer {
    Mesh2D meshes[];
} meshes;
layout(set = 0, binding = 4) readonly buffer Clip2DBuffer { Clip2D clips[]; } clip2Darray;

const float LAYER_COUNT = 65536.0;

void main() {
    Mesh2D mesh = meshes.meshes[gl_InstanceIndex];
    Transform2D transform = transforms.transforms[mesh.transform2DId];

    // 1 pixel padding on every side in unit-square space
    vec2 size = max(transform.scale, vec2(1e-3));
    vec2 corner = inUv * 2.0 - 1.0;
    vec2 pad = corner / size;
    vec2 world = (transform.model * vec4(inPosition + pad, 0.0, 1.0)).xy;
    vec4 clip = camera.viewProjection * vec4(world, 0.0, 1.0);

    float depth = 1.0 - (float(min(transform.positionZ, 65535u)) + 1.0) / (LAYER_COUNT + 1.0);

    gl_Position = vec4(clip.xy, depth, 1.0);
    outColor = inColor * mesh.color;
    outUv = mesh.uvRect.xy + (inUv + pad) * mesh.uvRect.zw;
    outLocal = inUv + pad;
    outSize = size;
    outParams = mesh.params;
    outBorder = mesh.uvRect;
    outExtra = mesh.extra;
    outTime = camera.time;
    outTextureId = mesh.textureId;
    outMeshId = gl_InstanceIndex;

    outClip = vec2(0.5);
    if (mesh.clip2DId != 0xFFFFFFFFu) {
        Clip2D rect = clip2Darray.clips[mesh.clip2DId];
        outClip = all(greaterThan(rect.size, vec2(0.0))) ? (world - rect.position) / rect.size : vec2(-1.0);
    }
}
