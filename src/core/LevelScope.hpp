#pragma once

#include "ResourceHelpers.hpp"
#include "ModelLoader.hpp"
#include "flecs.h"

#include <string>
#include <utility>
#include <vector>

namespace Lu {

// ============================================================================
//  Explicit Module & Entity Scope Teardown Helpers
// ============================================================================

// Destructs a Flecs module entity (and all systems, observers, and child entities
// scoped under it) so the module is cleanly unloaded and can be re-imported later.
// Persistent modules outside this scope are untouched.
inline void UnloadModuleScope(flecs::world& world, flecs::entity moduleEntity) {
    (void)world;
    if (moduleEntity && moduleEntity.is_alive()) {
        moduleEntity.destruct();
    }
}

// Overload looking up a module by full Flecs path (e.g. "Demo29::Level1Module").
inline void UnloadModuleScope(flecs::world& world, const char* modulePath) {
    if (!modulePath || !*modulePath) return;
    Assets::ScopedRootScope root(world);
    if (auto mod = world.lookup(modulePath); mod && mod.is_alive()) {
        mod.destruct();
    }
}

// Lightweight entity-scope handle for grouping all entities owned by a level.
// All child entities created through LevelScope are destroyed cleanly via
// destroy(), triggering OnRemove observers (Mesh, Transform, Light, Skeleton,
// Mesh2D, Text2D, PhysicsBody, NavMesh, etc.).
class LevelScope {
public:
    LevelScope() = default;

    LevelScope(flecs::world& world, const std::string& scopeName) {
        Assets::ScopedRootScope root(world);
        root_ = world.entity(scopeName.c_str());
    }

    flecs::entity root() const { return root_; }
    bool isValid() const { return root_ && root_.is_alive(); }

    flecs::entity entity(flecs::world& world) const {
        return world.entity().child_of(root_);
    }

    flecs::entity entity(flecs::world& world, const char* name) const {
        return world.entity(name).child_of(root_);
    }

    void destroy() {
        if (root_ && root_.is_alive()) {
            root_.destruct();
        }
        root_ = flecs::entity{};
    }

    static void destroy(flecs::world& world, const std::string& scopeName) {
        Assets::ScopedRootScope root(world);
        if (auto scope = world.lookup(scopeName.c_str()); scope && scope.is_alive()) {
            scope.destruct();
        }
    }

private:
    flecs::entity root_{};
};

namespace Assets {

// ============================================================================
//  Explicit Asset Manifest Scope
//  Records every GPU/CPU asset registered for a level so unloadAll(world)
//  emits the exact matching Unregister* requests in dependency order without
//  touching persistent/shared assets.
// ============================================================================
class AssetScope {
public:
    flecs::entity registerMeshPipe(flecs::world& world, const GraphicsPipelineConfig& config) {
        flecs::entity e = Assets::registerMeshPipe(world, config);
        meshPipes_.push_back(config.name);
        return e;
    }

    flecs::entity registerTransparentMeshPipe(flecs::world& world, const TransparentGraphicsPipelineConfig& config) {
        flecs::entity e = Assets::registerTransparentMeshPipe(world, config);
        meshPipes_.push_back(config.name);
        return e;
    }

    flecs::entity registerSkeletonPipe(flecs::world& world, const GraphicsPipelineConfig& config) {
        flecs::entity e = Assets::registerSkeletonPipe(world, config);
        skeletonPipes_.push_back(config.name);
        return e;
    }

    flecs::entity registerTransparentSkeletonPipe(flecs::world& world, const TransparentGraphicsPipelineConfig& config) {
        flecs::entity e = Assets::registerTransparentSkeletonPipe(world, config);
        skeletonPipes_.push_back(config.name);
        return e;
    }

    flecs::entity registerMultiMeshPipe(flecs::world& world, const GraphicsPipelineConfig& config) {
        flecs::entity e = Assets::registerMultiMeshPipe(world, config);
        multiMeshPipes_.push_back(config.name);
        return e;
    }

    flecs::entity registerTransparentMultiMeshPipe(flecs::world& world, const TransparentGraphicsPipelineConfig& config) {
        flecs::entity e = Assets::registerTransparentMultiMeshPipe(world, config);
        multiMeshPipes_.push_back(config.name);
        return e;
    }

    flecs::entity registerMultiMeshComputePipe(flecs::world& world, const ComputePipelineConfig& config) {
        flecs::entity e = Assets::registerMultiMeshComputePipe(world, config);
        multiMeshComputePipes_.push_back(config.name);
        return e;
    }

    flecs::entity registerMesh2DPipe(flecs::world& world, const Graphics2DPipelineConfig& config) {
        flecs::entity e = Assets::registerMesh2DPipe(world, config);
        mesh2DPipes_.push_back(config.name);
        return e;
    }

    flecs::entity registerTransparentMesh2DPipe(flecs::world& world, const TransparentGraphics2DPipelineConfig& config) {
        flecs::entity e = Assets::registerTransparentMesh2DPipe(world, config);
        mesh2DPipes_.push_back(config.name);
        return e;
    }

    flecs::entity registerFontPipe(flecs::world& world, const TransparentGraphics2DPipelineConfig& config) {
        flecs::entity e = Assets::registerFontPipe(world, config);
        fontPipes_.push_back(config.name);
        return e;
    }

    flecs::entity registerMeshGeometry(flecs::world& world, const std::string& name,
        const std::vector<Vertex::Mesh>& vertices, const std::vector<uint32_t>& indices,
        bool keepForNav = false) {
        flecs::entity e = Assets::registerMeshGeometry(world, name, vertices, indices, keepForNav);
        meshGeometries_.push_back(name);
        return e;
    }

    template<typename Shape>
    flecs::entity registerShape(flecs::world& world, const std::string& name,
        const Shape& shape, bool keepForNav = false) {
        return registerMeshGeometry(world, name, shape.getVertices(), shape.getIndices(), keepForNav);
    }

    flecs::entity registerMesh2DGeometry(flecs::world& world, const std::string& name,
        const std::vector<Vertex::Vertex2D>& vertices, const std::vector<uint32_t>& indices) {
        flecs::entity e = Assets::registerMesh2DGeometry(world, name, vertices, indices);
        mesh2DGeometries_.push_back(name);
        return e;
    }

    template<typename Shape>
    flecs::entity registerShape2D(flecs::world& world, const std::string& name, const Shape& shape) {
        return registerMesh2DGeometry(world, name, shape.getVertices(), shape.getIndices());
    }

    flecs::entity registerTexture(flecs::world& world, const std::string& name, const std::string& filePath) {
        flecs::entity e = Assets::registerTexture(world, name, filePath);
        textures_.push_back(name);
        return e;
    }

    flecs::entity registerTexture(flecs::world& world, const std::string& name, Core::TextureCpu cpuTexture) {
        flecs::entity e = Assets::registerTexture(world, name, std::move(cpuTexture));
        textures_.push_back(name);
        return e;
    }

    flecs::entity registerFont(flecs::world& world, const FontConfig& config) {
        flecs::entity e = Assets::registerFont(world, config);
        fonts_.push_back(config.name);
        return e;
    }

    flecs::entity registerFont(flecs::world& world, const std::string& name,
        const std::string& filePath, uint32_t pixelSize = 48, bool sdf = true) {
        flecs::entity e = Assets::registerFont(world, name, filePath, pixelSize, sdf);
        fonts_.push_back(name);
        return e;
    }

    flecs::entity loadModel(flecs::world& world, const std::string& name, const std::string& filePath,
        const std::string& prefix = "Mesh::", const std::string& pipelineName = "MeshPipe::Simple",
        bool keepForNav = false) {
        flecs::entity prefab = Assets::loadModel(world, name, filePath, prefix, pipelineName, keepForNav);
        if (prefab && prefab.is_alive()) {
            models_.push_back(std::string(prefab.path().c_str()));
        }
        return prefab;
    }

    flecs::entity loadSkeletonModel(flecs::world& world, const std::string& name, const std::string& filePath,
        const std::string& prefix = "Skeleton::", const std::string& pipelineName = "SkeletonPipe::Simple",
        float bakeFrameRate = 30.0f) {
        flecs::entity prefab = Assets::loadSkeletonModel(world, name, filePath, prefix, pipelineName, bakeFrameRate);
        if (prefab && prefab.is_alive()) {
            models_.push_back(std::string(prefab.path().c_str()));
        }
        return prefab;
    }

    void trackModel(const std::string& prefabName) {
        models_.push_back(prefabName);
    }

    void unloadAll(flecs::world& world) {
        // 1. Models (prefabs, meshes, skeletons, animations, textures)
        for (auto it = models_.rbegin(); it != models_.rend(); ++it) {
            Assets::unloadModel(world, *it);
        }
        models_.clear();

        // 2. Standalone geometries, textures, fonts
        for (auto it = meshGeometries_.rbegin(); it != meshGeometries_.rend(); ++it) {
            Assets::unregisterMeshGeometry(world, *it);
        }
        meshGeometries_.clear();

        for (auto it = mesh2DGeometries_.rbegin(); it != mesh2DGeometries_.rend(); ++it) {
            Assets::unregisterMesh2DGeometry(world, *it);
        }
        mesh2DGeometries_.clear();

        for (auto it = textures_.rbegin(); it != textures_.rend(); ++it) {
            Assets::unregisterTexture(world, *it);
        }
        textures_.clear();

        for (auto it = fonts_.rbegin(); it != fonts_.rend(); ++it) {
            Assets::unregisterFont(world, *it);
        }
        fonts_.clear();

        // 3. Pipelines last
        for (auto it = meshPipes_.rbegin(); it != meshPipes_.rend(); ++it) {
            Assets::unregisterMeshPipe(world, *it);
        }
        meshPipes_.clear();

        for (auto it = skeletonPipes_.rbegin(); it != skeletonPipes_.rend(); ++it) {
            Assets::unregisterSkeletonPipe(world, *it);
        }
        skeletonPipes_.clear();

        for (auto it = multiMeshPipes_.rbegin(); it != multiMeshPipes_.rend(); ++it) {
            Assets::unregisterMultiMeshPipe(world, *it);
        }
        multiMeshPipes_.clear();

        for (auto it = multiMeshComputePipes_.rbegin(); it != multiMeshComputePipes_.rend(); ++it) {
            Assets::unregisterMultiMeshComputePipe(world, *it);
        }
        multiMeshComputePipes_.clear();

        for (auto it = mesh2DPipes_.rbegin(); it != mesh2DPipes_.rend(); ++it) {
            Assets::unregisterMesh2DPipe(world, *it);
        }
        mesh2DPipes_.clear();

        for (auto it = fontPipes_.rbegin(); it != fontPipes_.rend(); ++it) {
            Assets::unregisterFontPipe(world, *it);
        }
        fontPipes_.clear();
    }

    bool empty() const {
        return models_.empty() && meshGeometries_.empty() && mesh2DGeometries_.empty() &&
               textures_.empty() && fonts_.empty() && meshPipes_.empty() &&
               skeletonPipes_.empty() && multiMeshPipes_.empty() &&
               multiMeshComputePipes_.empty() && mesh2DPipes_.empty() && fontPipes_.empty();
    }

private:
    std::vector<std::string> models_;
    std::vector<std::string> meshGeometries_;
    std::vector<std::string> mesh2DGeometries_;
    std::vector<std::string> textures_;
    std::vector<std::string> fonts_;
    std::vector<std::string> meshPipes_;
    std::vector<std::string> skeletonPipes_;
    std::vector<std::string> multiMeshPipes_;
    std::vector<std::string> multiMeshComputePipes_;
    std::vector<std::string> mesh2DPipes_;
    std::vector<std::string> fontPipes_;
};

} // namespace Assets
} // namespace Lu
