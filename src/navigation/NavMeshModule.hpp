#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "Navigation.hpp"
#include "NavComponents.hpp"
#include "NavGeometry.hpp"
#include "NavBuilder.hpp"
#include "component/CpuMeshGeometry.hpp"

#include <memory>
#include <vector>

namespace Lu::Navigation {

// Marks a specific NavMesh entity dirty so it rebuilds on the next NavPreUpdate.
inline void markNavMeshDirty(flecs::entity navEntity) {
    if (navEntity && navEntity.is_alive() && navEntity.has<Component::NavMesh>()) {
        navEntity.add<Component::NavMeshDirty>();
    }
}

// Marks whichever NavMesh(es) a surface entity contributes to as dirty.
inline void markAffectedNavMeshesDirty(flecs::entity surfaceEntity) {
    if (!surfaceEntity || !surfaceEntity.is_alive()) return;
    flecs::world world = surfaceEntity.world();

    bool hadExplicitTarget = false;
    surfaceEntity.each<Component::NavMemberOf>([&](flecs::entity target) {
        hadExplicitTarget = true;
        if (target.is_alive() && target.has<Component::NavMesh>()) {
            target.add<Component::NavMeshDirty>();
        }
    });

    if (!hadExplicitTarget) {
        // Unbound surfaces contribute to the default (first) NavMesh.
        flecs::entity firstNav{};
        world.each<const Component::NavMesh>([&](flecs::entity nav, const Component::NavMesh&) {
            if (!firstNav) firstNav = nav;
        });
        if (firstNav && firstNav.is_alive()) {
            firstNav.add<Component::NavMeshDirty>();
        }
    }
}

// Synchronous helper to immediately bake/rebuild a NavMesh entity outside the ECS tick if needed.
inline bool rebuildNavMeshNow(flecs::world& world, flecs::entity navEntity) {
    if (!navEntity || !navEntity.is_alive()) return false;
    const auto* cfg = navEntity.try_get<Component::NavMesh>();
    if (!cfg) return false;

    uint64_t nextVersion = 1;
    if (const auto* prev = navEntity.try_get<Component::NavMeshState>(); prev && prev->runtime) {
        nextVersion = prev->runtime->version + 1;
    }

    const NavExtractedGeometry geom = NavGeometryExtractor::extractForNavMesh(world, navEntity);
    NavBuildResult built = NavBuilder::build(*cfg, geom);

    if (built.valid()) {
        auto rt = std::make_shared<Component::NavMeshRuntime>();
        rt->navMesh   = std::move(built.navMesh);
        rt->query     = std::move(built.query);
        rt->crowd     = std::move(built.crowd);
        rt->version   = nextVersion;
        rt->tileCount = built.tileCount;
        rt->polyCount = built.polyCount;
        rt->maxAgents = built.maxAgents;
        rt->boundsMin = built.boundsMin;
        rt->boundsMax = built.boundsMax;

        navEntity.set<Component::NavMeshState>({std::move(rt)});
        navEntity.add<Component::NavMeshReady>();
        navEntity.remove<Component::NavMeshDirty>();
        return true;
    }

    navEntity.remove<Component::NavMeshReady>();
    navEntity.remove<Component::NavMeshState>();
    navEntity.remove<Component::NavMeshDirty>();
    return false;
}

} // namespace Lu::Navigation

namespace Lu::Module {

// Declares navigation ECS phases and manages NavMesh spaces, surfaces,
// obstacles, streaming, and spatial queries.
//
// Phase ordering (when PhysicsModule is imported before NavMeshModule):
//   PreUpdate -> NavPreUpdate -> NavUpdate -> PrePhysics -> PhysicsStep
//             -> PostPhysics -> NavPostUpdate -> OnUpdate
struct NavMeshModule {
    explicit NavMeshModule(flecs::world& world) {
        using namespace Component;

        // ---- Register components & tags ------------------------------------
        world.component<CpuMeshGeometry>();
        world.component<NavMesh>();
        world.component<NavSurface>();
        world.component<NavMemberOf>();
        world.component<NavMeshDirty>();
        world.component<NavMeshReady>();
        world.component<NavMeshState>();

        // ---- Declare ECS phases --------------------------------------------
        auto navPreUpdate = world.entity("NavPreUpdate")
            .add(flecs::Phase)
            .depends_on(flecs::PreUpdate);
        auto navUpdate = world.entity("NavUpdate")
            .add(flecs::Phase)
            .depends_on(navPreUpdate);

        flecs::entity prePhysics  = world.lookup("PrePhysics");
        flecs::entity postPhysics = world.lookup("PostPhysics");

        if (prePhysics) {
            prePhysics.depends_on(navUpdate);
        }

        auto navPostUpdate = world.entity("NavPostUpdate")
            .add(flecs::Phase)
            .depends_on(postPhysics ? postPhysics : navUpdate);

        world.entity(flecs::OnUpdate).depends_on(navPostUpdate);

        // Publish root aliases matching PhysicsModule's convention.
        world.use(navPreUpdate,  "NavPreUpdate");
        world.use(navUpdate,     "NavUpdate");
        world.use(navPostUpdate, "NavPostUpdate");

        // ---- Flecs 4.1 Dirty-Tag Observers ---------------------------------
        // Observers ONLY mark NavMeshDirty; never bake or spawn inside observers.
        world.observer<const NavMesh>("NavMeshMarkDirty")
            .event(flecs::OnAdd)
            .event(flecs::OnSet)
            .each([](flecs::entity e, const NavMesh&) {
                e.add<NavMeshDirty>();
            });

        world.observer<const NavMesh>("NavMeshCleanup")
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const NavMesh&) {
                e.remove<NavMeshState>();
                e.remove<NavMeshReady>();
                e.remove<NavMeshDirty>();
            });

        world.observer<const NavSurface>("NavSurfaceMarkDirty")
            .event(flecs::OnAdd)
            .event(flecs::OnSet)
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const NavSurface&) {
                Navigation::markAffectedNavMeshesDirty(e);
            });

        world.observer("NavSurfaceMembershipChanged")
            .with<NavSurface>().filter()
            .with<NavMemberOf>(flecs::Wildcard)
            .event(flecs::OnAdd)
            .event(flecs::OnRemove)
            .each([](flecs::iter& it, size_t i) {
                flecs::entity target = it.pair(1).second();
                if (target.is_alive() && target.has<NavMesh>()) {
                    target.add<NavMeshDirty>();
                }
            });

        // ---- Immediate NavPreUpdate Build System ---------------------------
        // Drains all dirty NavMesh entities into a local batch first (unlocking
        // Flecs tables), then bakes and commits NavMeshState in immediate mode.
        world.system<const NavMesh>("BuildNavMeshes")
            .with<NavMeshDirty>()
            .kind(navPreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                std::vector<flecs::entity> batch;
                while (it.next()) {
                    for (auto i : it) {
                        batch.push_back(it.entity(i));
                    }
                }
                flecs::world w = it.world();
                for (flecs::entity navEntity : batch) {
                    if (!navEntity.is_alive() || !navEntity.has<NavMesh>()) continue;
                    Navigation::rebuildNavMeshNow(w, navEntity);
                }
            });
    }
};

} // namespace Lu::Module
