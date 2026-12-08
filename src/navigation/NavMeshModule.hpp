#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "Navigation.hpp"
#include "NavComponents.hpp"
#include "NavGeometry.hpp"
#include "NavBuilder.hpp"
#include "NavPathfinder.hpp"
#include "component/CpuMeshGeometry.hpp"
#include "component/Transform.hpp"

#include <DetourTileCache.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <random>
#include <unordered_set>
#include <vector>

namespace Lu::Navigation {

// Marks a specific NavMesh entity dirty so it rebuilds on the next NavPreUpdate.
inline void markNavMeshDirty(flecs::entity navEntity) {
    if (navEntity && navEntity.is_alive() && navEntity.has<Component::NavMesh>()) {
        navEntity.add<Component::NavMeshDirty>();
    }
}

// Resolves which NavMesh entity an item (surface, obstacle, volume, link, query) belongs to.
inline flecs::entity resolveNavMeshTarget(flecs::world& world, flecs::entity e) {
    flecs::entity bound{};
    if (e && e.is_alive()) {
        e.each<Component::NavMemberOf>([&](flecs::entity target) {
            if (!bound && target.is_alive() && target.has<Component::NavMesh>()) {
                bound = target;
            }
        });
    }
    if (bound) return bound;

    flecs::entity first{};
    world.each<const Component::NavMesh>([&](flecs::entity nav, const Component::NavMesh&) {
        if (!first) first = nav;
    });
    return first;
}

// Marks whichever NavMesh(es) a surface/volume/link entity contributes to as dirty.
inline void markAffectedNavMeshesDirty(flecs::entity entity) {
    if (!entity || !entity.is_alive()) return;
    flecs::world world = entity.world();

    bool hadExplicitTarget = false;
    entity.each<Component::NavMemberOf>([&](flecs::entity target) {
        hadExplicitTarget = true;
        if (target.is_alive() && target.has<Component::NavMesh>()) {
            target.add<Component::NavMeshDirty>();
        }
    });

    if (!hadExplicitTarget) {
        flecs::entity firstNav{};
        world.each<const Component::NavMesh>([&](flecs::entity nav, const Component::NavMesh&) {
            if (!firstNav) firstNav = nav;
        });
        if (firstNav && firstNav.is_alive()) {
            firstNav.add<Component::NavMeshDirty>();
        }
    }
}

inline NavBuildExtras collectNavBuildExtras(flecs::world& world, flecs::entity navEntity) {
    NavBuildExtras extras;
    flecs::entity firstNav{};
    world.each<const Component::NavMesh>([&](flecs::entity nav, const Component::NavMesh&) {
        if (!firstNav) firstNav = nav;
    });
    const bool isDefault = (firstNav && firstNav == navEntity);

    auto belongsToNav = [&](flecs::entity e) {
        if (e.has<Component::NavMemberOf>(navEntity)) return true;
        return isDefault && !e.has<Component::NavMemberOf>(flecs::Wildcard);
    };

    world.each<const Component::NavAreaVolume>([&](flecs::entity e, const Component::NavAreaVolume& vol) {
        if (!belongsToNav(e)) return;
        const glm::mat4 m = NavGeometryExtractor::resolveEntityWorldMatrix(e);
        const glm::vec3 center(m[3][0], m[3][1], m[3][2]);
        extras.areaVolumes.push_back({vol.shape, center, vol.halfExtents, vol.area});
    });

    world.each<const Component::NavOffMeshLink>([&](flecs::entity e, const Component::NavOffMeshLink& link) {
        if (!belongsToNav(e)) return;
        extras.offMeshLinks.push_back({
            link.start, link.end, link.radius, link.bidirectional, link.area,
            static_cast<uint32_t>(e.id() & 0xFFFFFFFFu)
        });
    });

    return extras;
}

inline void unregisterObstacleHandle(Component::NavObstacleHandle& h) {
    if (h.ref != 0) {
        if (auto rt = h.runtime.lock(); rt && rt->tileCache) {
            rt->tileCache->removeObstacle(h.ref);
        }
    }
    h.ref = 0;
    h.navMesh = flecs::entity{};
    h.navVersion = 0;
    h.runtime.reset();
    h.wasActive = false;
}

inline float extractYaw(const glm::quat& q) noexcept {
    // Forward is +Z rotated by q
    const glm::vec3 fwd = q * glm::vec3(0.0f, 0.0f, 1.0f);
    return std::atan2(fwd.x, fwd.z);
}

inline Component::NavQueryResult executeSingleNavQuery(
    const Component::NavMeshRuntime& rt,
    const Component::NavQueryRequest& req,
    const Component::NavQueryFilter* filter) {
    Component::NavQueryResult res{};
    if (!rt.valid()) return res;

    const dtQueryFilter dtFilter = NavPathfinder::buildFilter(filter);
    const float ext[3] = {
        std::max(req.halfExtents.x, 0.1f),
        std::max(req.halfExtents.y, 0.1f),
        std::max(req.halfExtents.z, 0.1f)
    };

    switch (req.kind) {
    case NavQueryKind::NearestPoint: {
        dtPolyRef ref = 0;
        float nearest[3]{};
        if (dtStatusSucceed(rt.query->findNearestPoly(&req.origin.x, ext, &dtFilter, &ref, nearest)) && ref) {
            res.valid = true;
            res.point = glm::vec3(nearest[0], nearest[1], nearest[2]);
        }
        break;
    }
    case NavQueryKind::Raycast: {
        dtPolyRef startRef = 0;
        float nearestStart[3]{};
        if (dtStatusFailed(rt.query->findNearestPoly(&req.origin.x, ext, &dtFilter, &startRef, nearestStart)) || !startRef) {
            break;
        }
        float t = 0.0f;
        float hitNormal[3]{};
        dtPolyRef polys[64]{};
        int polyCount = 0;
        const dtStatus st = rt.query->raycast(
            startRef, nearestStart, &req.target.x, &dtFilter, &t, hitNormal, polys, &polyCount, 64);
        if (dtStatusSucceed(st)) {
            res.valid = true;
            res.fraction = std::clamp(t, 0.0f, 1.0f);
            res.hit = (t < 1.0f);
            const glm::vec3 startPt(nearestStart[0], nearestStart[1], nearestStart[2]);
            res.point = glm::mix(startPt, req.target, res.fraction);
            res.normal = glm::vec3(hitNormal[0], hitNormal[1], hitNormal[2]);
        }
        break;
    }
    case NavQueryKind::RandomPointInRadius: {
        dtPolyRef startRef = 0;
        float nearestStart[3]{};
        if (dtStatusFailed(rt.query->findNearestPoly(&req.origin.x, ext, &dtFilter, &startRef, nearestStart)) || !startRef) {
            break;
        }
        static thread_local std::mt19937 rng{std::random_device{}()};
        auto frand = []() -> float {
            std::uniform_real_distribution<float> dist(0.0f, 1.0f);
            return dist(rng);
        };
        dtPolyRef randRef = 0;
        float randPt[3]{};
        const dtStatus st = rt.query->findRandomPointAroundCircle(
            startRef, nearestStart, std::max(req.radius, 0.5f), &dtFilter, frand, &randRef, randPt);
        if (dtStatusSucceed(st) && randRef) {
            res.valid = true;
            res.point = glm::vec3(randPt[0], randPt[1], randPt[2]);
        }
        break;
    }
    case NavQueryKind::PathCost: {
        NavPathResult path = NavPathfinder::findStraightPath(rt, req.origin, req.target, filter);
        if (!path.found || path.corners.empty()) break;
        res.valid = true;
        res.partial = path.partial;
        res.point = path.snappedEnd;

        float totalDist = 0.0f;
        float totalCost = 0.0f;
        glm::vec3 prev = req.origin;
        for (const glm::vec3& c : path.corners) {
            const float segLen = glm::length(c - prev);
            totalDist += segLen;
            const glm::vec3 mid = 0.5f * (prev + c);
            dtPolyRef midRef = 0;
            float dummy[3]{};
            float weight = 1.0f;
            if (dtStatusSucceed(rt.query->findNearestPoly(&mid.x, ext, &dtFilter, &midRef, dummy)) && midRef) {
                unsigned char area = 0;
                if (dtStatusSucceed(rt.navMesh->getPolyArea(midRef, &area))) {
                    weight = dtFilter.getAreaCost(area);
                }
            }
            totalCost += segLen * weight;
            prev = c;
        }
        res.pathDistance = totalDist;
        res.pathCost = totalCost;
        break;
    }
    }
    return res;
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
    const NavBuildExtras extras     = collectNavBuildExtras(world, navEntity);
    NavBuildResult built = NavBuilder::build(*cfg, geom, extras);

    if (built.valid()) {
        auto rt = std::make_shared<Component::NavMeshRuntime>();
        rt->navMesh          = std::move(built.navMesh);
        rt->query            = std::move(built.query);
        rt->crowd            = std::move(built.crowd);
        rt->tileCache        = std::move(built.tileCache);
        rt->tileCacheSupport = std::move(built.tileCacheSupport);
        rt->version          = nextVersion;
        rt->geometryVersion  = 1;
        rt->tileCount        = built.tileCount;
        rt->polyCount        = built.polyCount;
        rt->maxAgents        = built.maxAgents;
        rt->boundsMin        = built.boundsMin;
        rt->boundsMax        = built.boundsMax;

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
// dynamic obstacles (DetourTileCache), area volumes, off-mesh links, and spatial queries.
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
        world.component<NavObstacle>();
        world.component<NavObstacleHandle>();
        world.component<NavAreaVolume>();
        world.component<NavOffMeshLink>();
        world.component<NavQuery>();
        world.component<NavQueryRequest>();
        world.component<NavQueryResult>();

        world.component<NavObstacleHandle>().on_remove([](flecs::entity, NavObstacleHandle& h) {
            Navigation::unregisterObstacleHandle(h);
        });

        // ---- Declare ECS phases --------------------------------------------
        auto navPreUpdate = world.entity("NavPreUpdate")
            .add(flecs::Phase)
            .depends_on(flecs::PreUpdate);
        auto navObstacleSync = world.entity("NavObstacleSync")
            .add(flecs::Phase)
            .depends_on(navPreUpdate);
        auto navUpdate = world.entity("NavUpdate")
            .add(flecs::Phase)
            .depends_on(navObstacleSync);

        flecs::entity prePhysics  = world.lookup("PrePhysics");
        flecs::entity postPhysics = world.lookup("PostPhysics");

        if (prePhysics) {
            prePhysics.depends_on(navUpdate);
        }

        auto navPostUpdate = world.entity("NavPostUpdate")
            .add(flecs::Phase)
            .depends_on(postPhysics ? postPhysics : navUpdate);

        world.entity(flecs::OnUpdate).depends_on(navPostUpdate);

        world.use(navPreUpdate,  "NavPreUpdate");
        world.use(navUpdate,     "NavUpdate");
        world.use(navPostUpdate, "NavPostUpdate");

        // ---- Flecs 4.1 Dirty-Tag Observers ---------------------------------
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

        world.observer<const NavAreaVolume>("NavAreaVolumeMarkDirty")
            .event(flecs::OnAdd)
            .event(flecs::OnSet)
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const NavAreaVolume&) {
                Navigation::markAffectedNavMeshesDirty(e);
            });

        world.observer<const NavOffMeshLink>("NavOffMeshLinkMarkDirty")
            .event(flecs::OnAdd)
            .event(flecs::OnSet)
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const NavOffMeshLink&) {
                Navigation::markAffectedNavMeshesDirty(e);
            });

        world.observer<const NavObstacle>("NavObstacleCleanup")
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const NavObstacle&) {
                e.remove<NavObstacleHandle>();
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

        // ---- NavPreUpdate: Bake dirty NavMeshes ----------------------------
        world.system<const NavMesh>("BuildNavMeshes")
            .with<NavMeshDirty>()
            .kind(navPreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                std::vector<flecs::entity> dirtyNavs;
                while (it.next()) {
                    for (auto i : it) {
                        dirtyNavs.push_back(it.entity(i));
                    }
                }
                flecs::world w = it.world();
                for (flecs::entity navEntity : dirtyNavs) {
                    if (!navEntity.is_alive() || !navEntity.has<NavMesh>()) continue;
                    Navigation::rebuildNavMeshNow(w, navEntity);
                }
            });

        // ---- NavObstacleSync: Sync dynamic NavObstacles & flush dtTileCache ----
        world.system<const NavObstacle, const Lu::Component::Transform>("SyncNavObstacles")
            .kind(navObstacleSync)
            .immediate()
            .run([](flecs::iter& it) {
                std::vector<flecs::entity> obstacles;
                while (it.next()) {
                    for (auto i : it) {
                        obstacles.push_back(it.entity(i));
                    }
                }

                flecs::world w = it.world();
                std::unordered_set<NavMeshRuntime*> dirtyCaches;

                for (flecs::entity e : obstacles) {
                    if (!e.is_alive()) continue;
                    const auto* obs = e.try_get<NavObstacle>();
                    const auto* tf  = e.try_get<Lu::Component::Transform>();
                    if (!obs || !tf) continue;

                    NavObstacleHandle handle{};
                    if (const auto* existing = e.try_get<NavObstacleHandle>()) {
                        handle = *existing;
                    }

                    const flecs::entity navEntity = Navigation::resolveNavMeshTarget(w, e);
                    const auto* navState = navEntity ? navEntity.try_get<NavMeshState>() : nullptr;
                    if (!navState || !navState->runtime || !navState->runtime->tileCache) {
                        if (handle.ref != 0) {
                            Navigation::unregisterObstacleHandle(handle);
                            e.set<NavObstacleHandle>(handle);
                        }
                        continue;
                    }
                    const auto& rtPtr = navState->runtime;
                    const glm::vec3 pos = tf->position;
                    const float yaw = Navigation::extractYaw(tf->rotation);

                    const bool navChanged = (handle.navMesh != navEntity || handle.navVersion != rtPtr->version);
                    const bool moved      = glm::length(pos - handle.lastPos) > 0.05f || std::fabs(yaw - handle.lastYaw) > 0.05f;
                    const bool activeDiff = (obs->active != handle.wasActive);

                    if (navChanged || activeDiff || (obs->active && (handle.ref == 0 || moved))) {
                        if (auto oldRt = handle.runtime.lock(); oldRt && oldRt->tileCache && handle.ref != 0) {
                            oldRt->tileCache->removeObstacle(handle.ref);
                            dirtyCaches.insert(oldRt.get());
                        }
                        handle.ref = 0;
                        handle.navMesh = navEntity;
                        handle.navVersion = rtPtr->version;
                        handle.runtime = rtPtr;
                        handle.lastPos = pos;
                        handle.lastYaw = yaw;
                        handle.wasActive = obs->active;

                        if (obs->active) {
                            dtObstacleRef newRef = 0;
                            if (obs->shape == NavObstacleShape::Cylinder) {
                                const float basePos[3] = {pos.x, pos.y - obs->halfExtents.y, pos.z};
                                rtPtr->tileCache->addObstacle(
                                    basePos,
                                    std::max(obs->halfExtents.x, 0.05f),
                                    std::max(obs->halfExtents.y * 2.0f, 0.1f),
                                    &newRef);
                            } else {
                                const float center[3] = {pos.x, pos.y, pos.z};
                                const float halfExt[3] = {
                                    std::max(obs->halfExtents.x, 0.05f),
                                    std::max(obs->halfExtents.y, 0.05f),
                                    std::max(obs->halfExtents.z, 0.05f)
                                };
                                rtPtr->tileCache->addBoxObstacle(center, halfExt, yaw, &newRef);
                            }
                            handle.ref = newRef;
                            dirtyCaches.insert(rtPtr.get());
                        }
                        e.set<NavObstacleHandle>(handle);
                    }
                }

                // Flush pending dtTileCache obstacle rebuilds immediately
                w.each<const NavMeshState>([&](flecs::entity, const NavMeshState& st) {
                    if (!st.runtime || !st.runtime->tileCache || !st.runtime->navMesh) return;
                    bool upToDate = false;
                    bool didWork = dirtyCaches.contains(st.runtime.get());
                    for (int iter = 0; iter < 16; ++iter) {
                        st.runtime->tileCache->update(0.0f, st.runtime->navMesh.get(), &upToDate);
                        if (!upToDate) didWork = true;
                        if (upToDate) break;
                    }
                    if (didWork) {
                        ++st.runtime->geometryVersion;
                    }
                });
            });

        // ---- NavUpdate: Execute ECS NavQuery requests ----------------------
        world.system<const NavQueryRequest>("ExecuteNavQueries")
            .with<NavQuery>()
            .kind(navUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                std::vector<flecs::entity> queries;
                while (it.next()) {
                    for (auto i : it) {
                        queries.push_back(it.entity(i));
                    }
                }

                flecs::world w = it.world();
                for (flecs::entity e : queries) {
                    if (!e.is_alive()) continue;
                    const auto* req    = e.try_get<NavQueryRequest>();
                    const auto* filter = e.try_get<NavQueryFilter>();
                    if (!req) continue;
                    const bool isOneShot = req->oneShot;

                    NavQueryResult result{};
                    const flecs::entity navEntity = Navigation::resolveNavMeshTarget(w, e);
                    const auto* navState = navEntity ? navEntity.try_get<NavMeshState>() : nullptr;
                    if (navState && navState->runtime && navState->runtime->valid()) {
                        result = Navigation::executeSingleNavQuery(*navState->runtime, *req, filter);
                    }

                    e.set<NavQueryResult>(result);
                    if (isOneShot) {
                        e.remove<NavQuery>();
                    }
                }
            });
    }
};

} // namespace Lu::Module
