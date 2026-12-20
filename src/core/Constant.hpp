#pragma once
#include "Global.hpp"
namespace Lu{
    namespace Core{
        const uint32_t MAX_FRAMES_PER_SECOND_ECS = 240; 
        const uint32_t MAX_FRAMES_IN_FLIGHT = 2;
        const uint32_t MAX_MESH_INFOS = 1024;
        const uint32_t MAX_MESH_VERTEX_BUFFER_SIZE = 1024 * 1024;
        const uint32_t MAX_MESH_INDEX_BUFFER_SIZE = 1024 * 1024 * 2;
        const uint32_t MAX_VERTICES_PER_MESH = 1024 * 512;
        const uint32_t MAX_INDICES_PER_MESH = 1024 * 1024;
        // ---- Level of Detail (LOD) ----------------------------------------
        // Must match MAX_LOD_LEVELS in shader/lod_common.glsl
        const uint32_t MAX_LOD_LEVELS = 4;
        const uint32_t MIN_TRIS_FOR_LOD = 24;
        const uint32_t MAX_ECS_REQUESTS_PROCESSED_PER_FRAME = 1024 * 256; 
        const uint32_t MAX_ECS_REQUEST_CREATE_MULTI_MESH_PER_FRAME = 64;
        const uint32_t MAX_TRANSFORMS = 1024 * 256;
        const uint32_t MAX_MESHES = 1024 * 256;
        const uint32_t MAX_MULTI_MESHES = 1024 * 2;
        const uint32_t MAX_MESH_PIPELINES = 256;
        const uint32_t MAX_MULTI_MESH_PIPELINES = 256;
        const uint32_t MAX_MULTI_MESH_COMPUTE_PIPELINES = 256;
        const uint32_t MAX_MULTI_MESH_INSTANCES = 100000;
        const uint32_t MAX_MULTI_MESH_STAGING_INSTANCES = 65536;
        const uint32_t MAX_MULTI_MESH_STAGING_BYTES = 16 * 1024 * 1024; // 16 MB per frame-in-flight
        const uint32_t MAX_MULTI_MESH_UPLOAD_INSTANCES = MAX_MULTI_MESH_STAGING_INSTANCES;
        const uint32_t MAX_TEXTURES = 256;
        const uint32_t MAX_LIGHTS = 1024;

        // ---- Skeletons ----------------------------------------------------
        // careful: MAX_BONES_PER_SKELETON must match the shaders
        // (skeleton_pose.comp, skeleton_basic.vert, skeleton_depth.vert, skeleton_cull.comp)
        const uint32_t MAX_BONES_PER_SKELETON = 128;          // nodes (bones + attach nodes) per skeleton asset
        const uint32_t MATS_PER_SKELETON = 2 * MAX_BONES_PER_SKELETON; // [skin matrices | node matrices]
        const uint32_t MAX_SKELETON_ASSETS = 256;
        const uint32_t MAX_SKELETONS = 4096;                  // live skeleton instances
        const uint32_t MAX_SKELETON_POSES_PER_FRAME = MAX_SKELETONS * 64; // node poses uploaded per frame
        const uint32_t MAX_SKELETON_MESHES = 1024 * 64;
        const uint32_t MAX_SKELETON_MESH_INFOS = 1024;
        const uint32_t MAX_SKELETON_VERTEX_BUFFER_SIZE = 1024 * 512;
        const uint32_t MAX_SKELETON_INDEX_BUFFER_SIZE = 1024 * 1024 * 2;
        const uint32_t MAX_SKELETON_MESH_PIPELINES = 64;

        // ---- 2D / Text ----------------------------------------------------
        const uint32_t MAX_TRANSFORMS_2D = 1024 * 16;         // live Transform2D components
        const uint32_t MAX_CLIPS_2D = 1024 * 16;
        const uint32_t MAX_FONTS = 64;                        // registered fonts (each one atlas texture, see MAX_TEXTURES)
        const uint32_t MAX_FONT_PIPELINES = 64;
        // capacity of the FontBuffer = glyph structs of ALL texts. It is also the capacity of the per-frame
        // glyph instance buffer: every glyph slot is uploaded at most once per frame (dirty tracking),
        // so the instance buffer can never overflow.
        const uint32_t MAX_FONT_GLYPHS = 1024 * 32;
        const uint32_t MAX_GLYPHS_PER_TEXT = 4096;            // longer strings are truncated

        // ---- 2D / Mesh2D (GUI) ----------------------------------------------
        const uint32_t MAX_MESHES_2D = 1024 * 16;             // live Mesh2D components
        const uint32_t MAX_MESH2D_PIPELINES = 64;
        const uint32_t MAX_MESH2D_INFOS = 1024;               // registered 2D geometries
        const uint32_t MAX_MESH2D_VERTEX_BUFFER_SIZE = 1024 * 256;
        const uint32_t MAX_MESH2D_INDEX_BUFFER_SIZE = 1024 * 512;
        const uint32_t MAX_VERTICES_PER_MESH_2D = 1024 * 64;  // per registered 2D geometry
        const uint32_t MAX_INDICES_PER_MESH_2D = 1024 * 128;


        //careful: 
        //for this constants 
        //you also have to change 
        //the constants in the shaders
        const uint32_t TILE_WIDTH = 16;
        const uint32_t TILE_HEIGHT = 16;
        const uint32_t MAX_LIGHTS_PER_TILE = 60;

        //careful: must match the shaders (font_basic.vert, font_cull.comp)
        // positionZ (layer of a Transform2D) is clamped to this range; layer 65535 is the front-most.
        const uint32_t TRANSFORM_2D_LAYER_COUNT = 65536;

        // ---- World-Space 2D UI (WorldSpaceUIStrategy) -----------------------
        const uint32_t MAX_WORLD_SPRITES = 4096;
        const uint32_t MAX_WORLD_TEXT_ENTRIES = 2048;
        const uint32_t MAX_WORLD_TEXT_GLYPHS = 32768;
        const uint32_t MAX_WORLD_GLYPHS_PER_TEXT = 256;

        // ---- Unified 2D Shadow Atlas (ShadowStrategy2) --------------------
        // Must match the shadow shaders (shadow_common.glsl, shadow_sample.glsl, shadow_*.comp/vert)
        const uint32_t SHADOW_MAX_LIGHTS = 256;
        const uint32_t SHADOW_MAX_DIR_CASCADES = 4;
        const uint32_t SHADOW_MAX_VIEWS_PER_BATCH = 16;
        const uint32_t SHADOW_MAX_BATCHES = 64;
        const uint32_t SHADOW_MAX_TOTAL_VIEWS = SHADOW_MAX_BATCHES * SHADOW_MAX_VIEWS_PER_BATCH; // 1024
        const uint32_t SHADOW_MAX_MATRICES = 256;
        const uint32_t SHADOW_MAX_PIPE_SLOTS = 8;
        const uint32_t SHADOW_MAX_MESH_DRAWS_PER_BATCH = 65536;
    }
}
