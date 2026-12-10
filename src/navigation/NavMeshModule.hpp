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
#include <chrono>
#include <cmath>
#include <future>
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

// ---- Phase 7: Async Bake & Streaming Internal States -----------------------

struct NavAsyncBakeJob {
    struct Shared {
        std::future<NavBuildResult> future;
        uint64_t configHash{0};
        uint64_t targetVersion{1};
        std::string cacheSavePath;
    };
    std::shared_ptr<Shared> job;
};

struct NavStreamingState {
    struct CompletedTile {
        int tx{0};
        int ty{0};
        unsigned char* data{nullptr};
        int dataSize{0};
        uint32_t polyCount{0};
    };

    struct Shared {
        std::shared_ptr<const NavExtractedGeometry> geometry;
        std::shared_ptr<const NavBuildExtras> extras;
        Component::NavMesh config{};
        int tilesX{0};
        int tilesY{0};
        float tileWorldSize{8.0f};
        float scanTimer{999.0f}; // trigger immediate scan on first frame
        std::unordered_set<int64_t> loadedTiles;
        std::unordered_set<int64_t> pendingTiles;
        std::vector<std::future<CompletedTile>> inflight;

        static int64_t tileKey(int tx, int ty) noexcept {
            return (static_cast<int64_t>(tx) << 32) ^ static_cast<int64_t>(static_cast<uint32_t>(ty));
        }

        ~Shared() {
            for (auto& f : inflight) {
                if (f.valid()) {
                    CompletedTile ct = f.get();
                    if (ct.data) dtFree(ct.data);
                }
            }
        }
    };
    std::shared_ptr<Shared> state;
};

inline void installBuildResult(
    flecs::entity navEntity,
    NavBuildResult&& built,
    uint64_t version,
    const std::string& cacheSavePath = {},
    uint64_t configHash = 0) {
    if (built.valid()) {
        auto rt = std::make_shared<Component::NavMeshRuntime>();
        rt->navMesh          = std::move(built.navMesh);
        rt->query            = std::move(built.query);
        rt->crowd            = std::move(built.crowd);
        rt->tileCache        = std::move(built.tileCache);
        rt->tileCacheSupport = std::move(built.tileCacheSupport);
        rt->version          = version;
        rt->geometryVersion  = 1;
        rt->tileCount        = built.tileCount;
        rt->polyCount        = built.polyCount;
        rt->maxAgents        = built.maxAgents;
        rt->boundsMin        = built.boundsMin;
        rt->boundsMax        = built.boundsMax;

        if (!cacheSavePath.empty()) {
            NavBuilder::saveBinary(cacheSavePath, *rt, configHash);
        }

        navEntity.set<Component::NavMeshState>({std::move(rt)});
        navEntity.add<Component::NavMeshReady>();
        navEntity.remove<Component::NavMeshDirty>();
        navEntity.remove<Component::NavBakePending>();
        return;
    }

    navEntity.remove<Component::NavMeshReady>();
    navEntity.remove<Component::NavMeshState>();
    navEntity.remove<Component::NavMeshDirty>();
    navEntity.remove<Component::NavBakePending>();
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
    const uint64_t hash             = NavBuilder::computeConfigHash(*cfg, geom, extras);

    // 1. Try loading from .lunav binary cache if configured
    const auto* cacheCfg = navEntity.try_get<Component::NavCacheFile>();
    if (cacheCfg && cacheCfg->autoLoad && !cacheCfg->path.empty()) {
        NavBuildResult cached = NavBuilder::loadBinary(cacheCfg->path, *cfg, hash);
        if (cached.valid()) {
            installBuildResult(navEntity, std::move(cached), nextVersion);
            return true;
        }
    }

    // 2. Otherwise bake fresh
    NavBuildResult built = NavBuilder::build(*cfg, geom, extras);
    const std::string savePath = (cacheCfg && cacheCfg->autoSave) ? cacheCfg->path : std::string{};
    const bool ok = built.valid();
    installBuildResult(navEntity, std::move(built), nextVersion, savePath, hash);
    return ok;
}

inline void initStreamingNavMesh(flecs::world& world, flecs::entity navEntity) {
    if (!navEntity || !navEntity.is_alive()) return;
    const auto* cfg = navEntity.try_get<Component::NavMesh>();
    if (!cfg) return;

    uint64_t nextVersion = 1;
    if (const auto* prev = navEntity.try_get<Component::NavMeshState>(); prev && prev->runtime) {
        nextVersion = prev->runtime->version + 1;
    }

    auto geomPtr   = std::make_shared<NavExtractedGeometry>(NavGeometryExtractor::extractForNavMesh(world, navEntity));
    auto extrasPtr = std::make_shared<NavBuildExtras>(collectNavBuildExtras(world, navEntity));
    if (geomPtr->empty()) {
        navEntity.remove<Component::NavMeshDirty>();
        return;
    }

    int tilesX = 0, tilesY = 0;
    float tileWorldSize = 8.0f;
    NavBuildResult emptyTiled = NavBuilder::initEmptyTiled(
        *cfg, geomPtr->boundsMin, geomPtr->boundsMax, tilesX, tilesY, tileWorldSize);
    if (!emptyTiled.navMesh || !emptyTiled.query) {
        navEntity.remove<Component::NavMeshDirty>();
        return;
    }

    auto rt = std::make_shared<Component::NavMeshRuntime>();
    rt->navMesh         = std::move(emptyTiled.navMesh);
    rt->query           = std::move(emptyTiled.query);
    rt->crowd           = std::move(emptyTiled.crowd);
    rt->version         = nextVersion;
    rt->geometryVersion = 1;
    rt->tileCount       = 0;
    rt->polyCount       = 0;
    rt->maxAgents       = emptyTiled.maxAgents;
    rt->boundsMin       = emptyTiled.boundsMin;
    rt->boundsMax       = emptyTiled.boundsMax;

    auto stream = std::make_shared<NavStreamingState::Shared>();
    stream->geometry      = std::move(geomPtr);
    stream->extras        = std::move(extrasPtr);
    stream->config        = *cfg;
    stream->tilesX        = tilesX;
    stream->tilesY        = tilesY;
    stream->tileWorldSize = tileWorldSize;

    navEntity.set<Component::NavMeshState>({std::move(rt)});
    navEntity.set<NavStreamingState>({std::move(stream)});
    navEntity.add<Component::NavMeshReady>();
    navEntity.remove<Component::NavMeshDirty>();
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
        world.component<NavBakePending>();
        world.component<NavFocus>();
        world.component<NavStreaming>();
        world.component<NavCacheFile>();
        world.component<NavMeshState>();
        world.component<Navigation::NavAsyncBakeJob>();
        world.component<Navigation::NavStreamingState>();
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

        world.use(navPreUpdate,    "NavPreUpdate");
        world.use(navObstacleSync, "NavObstacleSync");
        world.use(navUpdate,       "NavUpdate");
        world.use(navPostUpdate,   "NavPostUpdate");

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
                e.remove<NavBakePending>();
                e.remove<Navigation::NavAsyncBakeJob>();
                e.remove<Navigation::NavStreamingState>();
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

        // ---- NavPreUpdate: Bake dirty NavMeshes (sync, async, cache, or streaming init) ----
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
                    if (!navEntity.is_alive()) continue;
                    const auto* cfg = navEntity.try_get<NavMesh>();
                    if (!cfg) continue;

                    // Mode 1: Open-world NavFocus streaming
                    if (navEntity.has<NavStreaming>()) {
                        Navigation::initStreamingNavMesh(w, navEntity);
                        continue;
                    }

                    // Mode 2: Asynchronous full-mesh bake (with instant .lunav cache check first)
                    if (cfg->asyncBake) {
                        uint64_t nextVersion = 1;
                        if (const auto* prev = navEntity.try_get<NavMeshState>(); prev && prev->runtime) {
                            nextVersion = prev->runtime->version + 1;
                        }
                        auto geom   = std::make_shared<Navigation::NavExtractedGeometry>(
                            Navigation::NavGeometryExtractor::extractForNavMesh(w, navEntity));
                        auto extras = std::make_shared<Navigation::NavBuildExtras>(
                            Navigation::collectNavBuildExtras(w, navEntity));
                        const uint64_t hash = Navigation::NavBuilder::computeConfigHash(*cfg, *geom, *extras);

                        const auto* cacheCfg = navEntity.try_get<NavCacheFile>();
                        if (cacheCfg && cacheCfg->autoLoad && !cacheCfg->path.empty()) {
                            Navigation::NavBuildResult cached = Navigation::NavBuilder::loadBinary(cacheCfg->path, *cfg, hash);
                            if (cached.valid()) {
                                Navigation::installBuildResult(navEntity, std::move(cached), nextVersion);
                                continue;
                            }
                        }

                        NavMesh cfgCopy = *cfg;
                        auto job = std::make_shared<Navigation::NavAsyncBakeJob::Shared>();
                        job->configHash    = hash;
                        job->targetVersion = nextVersion;
                        job->cacheSavePath = (cacheCfg && cacheCfg->autoSave) ? cacheCfg->path : std::string{};
                        job->future = std::async(std::launch::async, [cfgCopy, geom, extras]() {
                            return Navigation::NavBuilder::build(cfgCopy, *geom, *extras);
                        });
                        navEntity.set<Navigation::NavAsyncBakeJob>({std::move(job)});
                        navEntity.add<NavBakePending>();
                        navEntity.remove<NavMeshDirty>();
                        continue;
                    }

                    // Mode 3: Synchronous bake (with .lunav cache load/save)
                    Navigation::rebuildNavMeshNow(w, navEntity);
                }
            });

        // ---- NavPreUpdate: Poll completed async bake jobs ------------------
        world.system<const Navigation::NavAsyncBakeJob>("PollAsyncNavBakes")
            .with<NavBakePending>()
            .kind(navPreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                std::vector<flecs::entity> readyEntities;
                while (it.next()) {
                    auto jobs = it.field<const Navigation::NavAsyncBakeJob>(0);
                    for (auto i : it) {
                        if (jobs[i].job && jobs[i].job->future.valid() &&
                            jobs[i].job->future.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                            readyEntities.push_back(it.entity(i));
                        }
                    }
                }
                for (flecs::entity navEntity : readyEntities) {
                    if (!navEntity.is_alive()) continue;
                    std::shared_ptr<Navigation::NavAsyncBakeJob::Shared> job;
                    if (const auto* comp = navEntity.try_get<Navigation::NavAsyncBakeJob>()) {
                        job = comp->job;
                    }
                    navEntity.remove<Navigation::NavAsyncBakeJob>();
                    if (!job || !job->future.valid()) continue;

                    Navigation::NavBuildResult built = job->future.get();
                    Navigation::installBuildResult(
                        navEntity, std::move(built), job->targetVersion, job->cacheSavePath, job->configHash);
                }
            });

        // ---- NavPreUpdate: Open-World NavFocus Tile Streaming --------------
        world.system<const NavStreaming, const NavMeshState, const Navigation::NavStreamingState>("UpdateNavStreaming")
            .kind(navPreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                const float dt = std::min(std::max(it.delta_time(), 0.0f), 0.1f);
                struct StreamEntry {
                    flecs::entity entity;
                    NavStreaming cfg;
                    std::shared_ptr<NavMeshRuntime> rt;
                    std::shared_ptr<Navigation::NavStreamingState::Shared> stream;
                };
                std::vector<StreamEntry> entries;
                while (it.next()) {
                    auto cfgs    = it.field<const NavStreaming>(0);
                    auto states  = it.field<const NavMeshState>(1);
                    auto streams = it.field<const Navigation::NavStreamingState>(2);
                    for (auto i : it) {
                        if (states[i].runtime && states[i].runtime->navMesh && streams[i].state) {
                            entries.push_back({it.entity(i), cfgs[i], states[i].runtime, streams[i].state});
                        }
                    }
                }
                if (entries.empty()) return;

                // Collect all NavFocus world positions
                flecs::world w = it.world();
                std::vector<glm::vec3> foci;
                w.each<const NavFocus>([&](flecs::entity fe, const NavFocus&) {
                    if (const auto* wt = fe.try_get<Lu::Component::WorldTransform>()) {
                        foci.push_back(wt->position);
                    } else if (const auto* tf = fe.try_get<Lu::Component::Transform>()) {
                        foci.push_back(tf->position);
                    }
                });

                for (auto& entry : entries) {
                    auto& rt = *entry.rt;
                    auto& st = *entry.stream;
                    bool modified = false;

                    // 1. Drain up to maxTilesPerFrame completed background tiles
                    uint32_t swapped = 0;
                    for (auto fit = st.inflight.begin(); fit != st.inflight.end() && swapped < entry.cfg.maxTilesPerFrame; ) {
                        if (fit->valid() && fit->wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                            auto ct = fit->get();
                            fit = st.inflight.erase(fit);
                            const int64_t key = Navigation::NavStreamingState::Shared::tileKey(ct.tx, ct.ty);
                            st.pendingTiles.erase(key);
                            if (ct.data && ct.dataSize > 0) {
                                rt.navMesh->removeTile(rt.navMesh->getTileRefAt(ct.tx, ct.ty, 0), nullptr, nullptr);
                                if (dtStatusSucceed(rt.navMesh->addTile(ct.data, ct.dataSize, DT_TILE_FREE_DATA, 0, nullptr))) {
                                    st.loadedTiles.insert(key);
                                    modified = true;
                                } else {
                                    dtFree(ct.data);
                                }
                            }
                            ++swapped;
                        } else {
                            ++fit;
                        }
                    }

                    // 2. Periodically scan tile grid against NavFocus positions (with hysteresis)
                    st.scanTimer += dt;
                    if (!foci.empty() && st.scanTimer >= std::max(entry.cfg.updateInterval, 0.02f)) {
                        st.scanTimer = 0.0f;
                        const float s = st.tileWorldSize;
                        const float actR   = std::max(entry.cfg.activateRadius, s);
                        const float deactR = std::max(entry.cfg.deactivateRadius, actR + s * 0.5f);

                        for (int ty = 0; ty < st.tilesY; ++ty) {
                            for (int tx = 0; tx < st.tilesX; ++tx) {
                                const glm::vec2 mn(
                                    rt.boundsMin.x + static_cast<float>(tx) * s,
                                    rt.boundsMin.z + static_cast<float>(ty) * s);
                                const glm::vec2 mx = mn + glm::vec2(s);

                                float bestDist = FLT_MAX;
                                for (const auto& f : foci) {
                                    const glm::vec2 p(f.x, f.z);
                                    bestDist = std::min(bestDist, glm::length(p - glm::clamp(p, mn, mx)));
                                }

                                const int64_t key   = Navigation::NavStreamingState::Shared::tileKey(tx, ty);
                                const bool isLoaded = st.loadedTiles.contains(key);
                                const bool isPend   = st.pendingTiles.contains(key);

                                if (!isLoaded && !isPend && bestDist <= actR) {
                                    st.pendingTiles.insert(key);
                                    auto geomPtr   = st.geometry;
                                    auto extrasPtr = st.extras;
                                    Component::NavMesh cfgCopy = st.config;
                                    st.inflight.push_back(std::async(std::launch::async,
                                        [cfgCopy, geomPtr, extrasPtr, tx, ty, s]() {
                                            Navigation::NavStreamingState::CompletedTile ct{};
                                            ct.tx = tx;
                                            ct.ty = ty;
                                            ct.data = Navigation::NavBuilder::buildSingleTileBlob(
                                                cfgCopy, *geomPtr, *extrasPtr, tx, ty, s, ct.dataSize, ct.polyCount);
                                            return ct;
                                        }));
                                } else if (isLoaded && bestDist > deactR) {
                                    rt.navMesh->removeTile(rt.navMesh->getTileRefAt(tx, ty, 0), nullptr, nullptr);
                                    st.loadedTiles.erase(key);
                                    modified = true;
                                }
                            }
                        }
                    }

                    if (modified) {
                        // Recompute active tile & polygon counts
                        const dtNavMesh* cm = rt.navMesh.get();
                        uint32_t tiles = 0, polys = 0;
                        for (int i = 0; i < cm->getMaxTiles(); ++i) {
                            const dtMeshTile* t = cm->getTile(i);
                            if (t && t->header) {
                                ++tiles;
                                polys += static_cast<uint32_t>(t->header->polyCount);
                            }
                        }
                        rt.tileCount = tiles;
                        rt.polyCount = polys;
                        ++rt.geometryVersion;
                    }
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

namespace Lu::Navigation {

// Cleans up all Detour dtNavMesh / dtNavMeshQuery / dtTileCache / dtCrowd runtime
// state in `world` (typically called during explicit level teardown).
// When `destructNavMeshEntities` is true (default), all NavMesh entities are also
// destructed; when false, their runtimes/pending jobs are cleared in place.
inline void clearAll(flecs::world& world, bool destructNavMeshEntities = true) {
    using namespace Lu::Component;

    // 1. Detach all crowd agents cleanly from their dtCrowd instances
    world.each<NavCrowdAgent>([](flecs::entity, NavCrowdAgent& ca) {
        if (ca.index >= 0) {
            if (auto rt = ca.runtime.lock(); rt && rt->crowd) {
                rt->crowd->removeAgent(ca.index);
            }
        }
        ca.index = -1;
        ca.navMesh = flecs::entity{};
        ca.navVersion = 0;
        ca.runtime.reset();
        ca.hasMoveTarget = false;
    });

    // 2. Unregister all dynamic dtTileCache obstacle handles
    world.each<NavObstacleHandle>([](flecs::entity, NavObstacleHandle& h) {
        unregisterObstacleHandle(h);
    });

    // 3. Collect all NavMesh entities and clear/destruct their Detour runtimes & async jobs
    std::vector<flecs::entity> navEntities;
    world.each<const NavMesh>([&](flecs::entity e, const NavMesh&) {
        navEntities.push_back(e);
    });

    for (flecs::entity nav : navEntities) {
        if (!nav.is_alive()) continue;
        nav.remove<NavAsyncBakeJob>();
        nav.remove<NavMeshState>();
        nav.remove<NavBakePending>();
        nav.remove<NavMeshReady>();
        nav.remove<NavMeshDirty>();
        if (destructNavMeshEntities) {
            nav.destruct();
        }
    }
}

} // namespace Lu::Navigation
