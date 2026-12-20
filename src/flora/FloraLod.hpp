#pragma once

#include "FloraTypes.hpp"
#include "FloraSpecies.hpp"
#include "FloraRocks.hpp"
#include "ResourceHelpers.hpp"
#include "flecs.h"

#include <array>
#include <string>

namespace Lu {
namespace Flora {

    struct FloraLodChain {
        std::array<FloraBuildResult, 3> lods{}; // [0] = LOD0, [1] = LOD1, [2] = LOD2

        const FloraBuildResult& at(LodLevel l) const { return lods[static_cast<size_t>(l)]; }
    };

    struct RegisteredFloraLod {
        flecs::entity woodMesh{};
        flecs::entity foliageMesh{};
        Bounds3D bounds{};
    };

    struct RegisteredFloraChain {
        std::array<RegisteredFloraLod, 3> lods{};
    };

    inline FloraLodChain buildTreeLodChain(const TreeSpeciesDesc& desc, uint32_t seed) {
        FloraLodChain chain{};
        chain.lods[0] = TreeGrammar::buildTree(desc, seed, LodLevel::LOD0);
        chain.lods[1] = TreeGrammar::buildTree(desc, seed, LodLevel::LOD1);
        chain.lods[2] = TreeGrammar::buildTree(desc, seed, LodLevel::LOD2);
        return chain;
    }

    inline RegisteredFloraLod registerFloraBuild(flecs::world& world,
                                                 const std::string& namePrefix,
                                                 const FloraBuildResult& build) {
        RegisteredFloraLod reg{};
        reg.bounds = build.bounds;
        if (!build.woodMesh.empty()) {
            reg.woodMesh = Lu::Assets::registerMeshGeometry(
                world, namePrefix + "::Wood", build.woodMesh.vertices, build.woodMesh.indices);
        }
        if (!build.foliageMesh.empty()) {
            // Disconnected leaf-card canopies report ~5x larger meshopt simplification errors
            // than continuous wood tubes; scale error so foliage steps down in lockstep with wood.
            Lu::Core::LodBuildOptions foliageLodOpts{};
            foliageLodOpts.errorScale = 0.20f;
            reg.foliageMesh = Lu::Assets::registerMeshGeometry(
                world, namePrefix + "::Foliage", build.foliageMesh.vertices, build.foliageMesh.indices, false, foliageLodOpts);
        }
        return reg;
    }

    inline RegisteredFloraChain registerFloraLodChain(flecs::world& world,
                                                      const std::string& namePrefix,
                                                      const FloraLodChain& chain) {
        RegisteredFloraChain reg{};
        for (size_t i = 0; i < 3; ++i) {
            reg.lods[i] = registerFloraBuild(
                world, namePrefix + "::LOD" + std::to_string(i), chain.lods[i]);
        }
        return reg;
    }

    inline flecs::entity registerRockMesh(flecs::world& world,
                                          const std::string& name,
                                          const MeshData& mesh) {
        return Lu::Assets::registerMeshGeometry(world, name, mesh.vertices, mesh.indices);
    }

} // namespace Flora
} // namespace Lu
