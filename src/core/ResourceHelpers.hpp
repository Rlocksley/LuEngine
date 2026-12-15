#pragma once

#include "Global.hpp"
#include "WorldRenderBridge.hpp"
#include "Vertex.hpp"
#include "PipelineConfig.hpp"
#include "Texture.hpp"
#include "FontAtlas.hpp"
#include "component/CpuMeshGeometry.hpp"
#include "flecs.h"

namespace Lu {
    namespace Assets {

        // =========================================================================
        //  Stateless, per-world EcsRequest resource registration & unregistration.
        //  Never touches Renderer directly — all GPU mutations go through Channel.
        // =========================================================================

        // Temporarily switches Flecs' active entity scope to root (0) so assets registered
        // inside a Flecs module constructor are always placed at the world root and can be
        // looked up by any other module via world.lookup("MeshPipe::...").
        struct ScopedRootScope {
            flecs::world& world;
            flecs::entity prev;
            explicit ScopedRootScope(flecs::world& w) : world(w), prev(w.set_scope(0)) {}
            ~ScopedRootScope() { world.set_scope(prev); }
            ScopedRootScope(const ScopedRootScope&) = delete;
            ScopedRootScope& operator=(const ScopedRootScope&) = delete;
        };

        inline flecs::entity registerMeshPipe(flecs::world& world, const GraphicsPipelineConfig& config) {
            ScopedRootScope root(world);
            LU_ASSERT(!config.name.empty() && config.capacity > 0,
                "Assets", "registerMeshPipe", "GraphicsPipelineConfig needs a name and capacity > 0.");
            if (const auto existing = world.lookup(config.name.c_str())) return existing;
            const flecs::entity pipe = world.entity(config.name.c_str());
            GetChannel(world).send(EcsRequest::RegisterMeshPipe{pipe.id(), config});
            return pipe;
        }

        inline flecs::entity registerTransparentMeshPipe(flecs::world& world, const TransparentGraphicsPipelineConfig& config) {
            ScopedRootScope root(world);
            LU_ASSERT(!config.name.empty() && config.capacity > 0,
                "Assets", "registerTransparentMeshPipe", "TransparentGraphicsPipelineConfig needs a name and capacity > 0.");
            if (const auto existing = world.lookup(config.name.c_str())) return existing;
            const flecs::entity pipe = world.entity(config.name.c_str());
            GetChannel(world).send(EcsRequest::RegisterTransparentMeshPipe{pipe.id(), config});
            return pipe;
        }

        inline void unregisterMeshPipe(flecs::world& world, const std::string& name) {
            ScopedRootScope root(world);
            const flecs::entity pipe = world.lookup(name.c_str());
            if (!pipe.is_valid()) return;
            GetChannel(world).send(EcsRequest::UnregisterMeshPipe{pipe.id()});
            pipe.destruct();
        }

        inline flecs::entity registerSkeletonPipe(flecs::world& world, const GraphicsPipelineConfig& config) {
            ScopedRootScope root(world);
            LU_ASSERT(!config.name.empty() && config.capacity > 0,
                "Assets", "registerSkeletonPipe", "GraphicsPipelineConfig needs a name and capacity > 0.");
            if (const auto existing = world.lookup(config.name.c_str())) return existing;
            const flecs::entity pipe = world.entity(config.name.c_str());
            GetChannel(world).send(EcsRequest::RegisterSkeletonPipe{pipe.id(), config});
            return pipe;
        }

        inline flecs::entity registerTransparentSkeletonPipe(flecs::world& world, const TransparentGraphicsPipelineConfig& config) {
            ScopedRootScope root(world);
            LU_ASSERT(!config.name.empty() && config.capacity > 0,
                "Assets", "registerTransparentSkeletonPipe", "TransparentGraphicsPipelineConfig needs a name and capacity > 0.");
            if (const auto existing = world.lookup(config.name.c_str())) return existing;
            const flecs::entity pipe = world.entity(config.name.c_str());
            GetChannel(world).send(EcsRequest::RegisterTransparentSkeletonPipe{pipe.id(), config});
            return pipe;
        }

        inline void unregisterSkeletonPipe(flecs::world& world, const std::string& name) {
            ScopedRootScope root(world);
            const flecs::entity pipe = world.lookup(name.c_str());
            if (!pipe.is_valid()) return;
            GetChannel(world).send(EcsRequest::UnregisterSkeletonPipe{pipe.id()});
            pipe.destruct();
        }

        inline flecs::entity registerMultiMeshPipe(flecs::world& world, const GraphicsPipelineConfig& config) {
            ScopedRootScope root(world);
            LU_ASSERT(!config.name.empty(), "Assets", "registerMultiMeshPipe", "GraphicsPipelineConfig needs a name.");
            if (const auto existing = world.lookup(config.name.c_str())) return existing;
            const flecs::entity pipe = world.entity(config.name.c_str());
            GetChannel(world).send(EcsRequest::RegisterMultiMeshPipe{pipe.id(), config});
            return pipe;
        }

        inline flecs::entity registerTransparentMultiMeshPipe(flecs::world& world, const TransparentGraphicsPipelineConfig& config) {
            ScopedRootScope root(world);
            LU_ASSERT(!config.name.empty(), "Assets", "registerTransparentMultiMeshPipe", "TransparentGraphicsPipelineConfig needs a name.");
            if (const auto existing = world.lookup(config.name.c_str())) return existing;
            const flecs::entity pipe = world.entity(config.name.c_str());
            GetChannel(world).send(EcsRequest::RegisterTransparentMultiMeshPipe{pipe.id(), config});
            return pipe;
        }

        inline flecs::entity registerVolumetricMultiMeshPipe(flecs::world& world, const VolumetricGraphicsPipelineConfig& config) {
            ScopedRootScope root(world);
            LU_ASSERT(!config.name.empty(), "Assets", "registerVolumetricMultiMeshPipe", "VolumetricGraphicsPipelineConfig needs a name.");
            if (const auto existing = world.lookup(config.name.c_str())) return existing;
            const flecs::entity pipe = world.entity(config.name.c_str());
            GetChannel(world).send(EcsRequest::RegisterVolumetricMultiMeshPipe{pipe.id(), config});
            return pipe;
        }

        inline void unregisterMultiMeshPipe(flecs::world& world, const std::string& name) {
            ScopedRootScope root(world);
            const flecs::entity pipe = world.lookup(name.c_str());
            if (!pipe.is_valid()) return;
            GetChannel(world).send(EcsRequest::UnregisterMultiMeshPipe{pipe.id()});
            pipe.destruct();
        }

        inline flecs::entity registerMultiMeshComputePipe(flecs::world& world, const ComputePipelineConfig& config) {
            ScopedRootScope root(world);
            LU_ASSERT(!config.name.empty(), "Assets", "registerMultiMeshComputePipe", "ComputePipelineConfig needs a name.");
            if (const auto existing = world.lookup(config.name.c_str())) return existing;
            const flecs::entity pipe = world.entity(config.name.c_str());
            GetChannel(world).send(EcsRequest::RegisterMultiMeshComputePipe{pipe.id(), config});
            return pipe;
        }

        inline void unregisterMultiMeshComputePipe(flecs::world& world, const std::string& name) {
            ScopedRootScope root(world);
            const flecs::entity pipe = world.lookup(name.c_str());
            if (!pipe.is_valid()) return;
            GetChannel(world).send(EcsRequest::UnregisterMultiMeshComputePipe{pipe.id()});
            pipe.destruct();
        }

        inline flecs::entity registerMesh2DPipe(flecs::world& world, const Graphics2DPipelineConfig& config) {
            ScopedRootScope root(world);
            LU_ASSERT(!config.name.empty() && config.capacity > 0,
                "Assets", "registerMesh2DPipe", "Graphics2DPipelineConfig needs a name and capacity > 0.");
            if (const auto existing = world.lookup(config.name.c_str())) return existing;
            const flecs::entity pipe = world.entity(config.name.c_str());
            GetChannel(world).send(EcsRequest::RegisterMesh2DPipe{pipe.id(), config});
            return pipe;
        }

        inline flecs::entity registerTransparentMesh2DPipe(flecs::world& world, const TransparentGraphics2DPipelineConfig& config) {
            ScopedRootScope root(world);
            LU_ASSERT(!config.name.empty() && config.capacity > 0,
                "Assets", "registerTransparentMesh2DPipe", "TransparentGraphics2DPipelineConfig needs a name and capacity > 0.");
            if (const auto existing = world.lookup(config.name.c_str())) return existing;
            const flecs::entity pipe = world.entity(config.name.c_str());
            GetChannel(world).send(EcsRequest::RegisterTransparentMesh2DPipe{pipe.id(), config});
            return pipe;
        }

        inline void unregisterMesh2DPipe(flecs::world& world, const std::string& name) {
            ScopedRootScope root(world);
            const flecs::entity pipe = world.lookup(name.c_str());
            if (!pipe.is_valid()) return;
            GetChannel(world).send(EcsRequest::UnregisterMesh2DPipe{pipe.id()});
            pipe.destruct();
        }

        inline flecs::entity registerFontPipe(flecs::world& world, const TransparentGraphics2DPipelineConfig& config) {
            ScopedRootScope root(world);
            LU_ASSERT(!config.name.empty() && config.capacity > 0,
                "Assets", "registerFontPipe", "TransparentGraphics2DPipelineConfig needs a name and capacity > 0.");
            if (const auto existing = world.lookup(config.name.c_str())) return existing;
            const flecs::entity pipe = world.entity(config.name.c_str());
            GetChannel(world).send(EcsRequest::RegisterFontPipe{pipe.id(), config});
            return pipe;
        }

        inline void unregisterFontPipe(flecs::world& world, const std::string& name) {
            ScopedRootScope root(world);
            const flecs::entity pipe = world.lookup(name.c_str());
            if (!pipe.is_valid()) return;
            GetChannel(world).send(EcsRequest::UnregisterFontPipe{pipe.id()});
            pipe.destruct();
        }

        inline flecs::entity registerFont(flecs::world& world, const FontConfig& config) {
            ScopedRootScope root(world);
            LU_ASSERT(!config.name.empty(), "Assets", "registerFont", "FontConfig needs a name.");
            if (const auto existing = world.lookup(config.name.c_str())) return existing;
            const std::string atlasName = config.name + "::Atlas";
            const flecs::entity fontEntity = world.entity(config.name.c_str());
            const flecs::entity atlasEntity = world.entity(atlasName.c_str());

            Core::FontAtlas atlas = Core::buildFontAtlas(config);
            Core::GetBridge(world).fontMetrics.registerFont(
                fontEntity.id(), std::make_shared<Core::FontData>(atlas.font));
            GetChannel(world).send(EcsRequest::RegisterFont{
                fontEntity.id(), atlasEntity.id(), std::move(atlas), config.name
            });
            return fontEntity;
        }

        inline flecs::entity registerFont(flecs::world& world, const std::string& name, const std::string& filePath,
                                          const uint32_t pixelSize = 48, const bool sdf = true) {
            FontConfig config;
            config.name = name;
            config.filePath = filePath;
            config.pixelSize = pixelSize;
            config.sdf = sdf;
            return registerFont(world, config);
        }

        inline void unregisterFont(flecs::world& world, const std::string& name) {
            ScopedRootScope root(world);
            const flecs::entity fontEntity = world.lookup(name.c_str());
            if (!fontEntity.is_valid()) return;
            const std::string atlasName = name + "::Atlas";
            const flecs::entity atlasEntity = world.lookup(atlasName.c_str());

            Core::GetBridge(world).fontMetrics.unregisterFont(fontEntity.id());
            GetChannel(world).send(EcsRequest::UnregisterFont{
                fontEntity.id(), atlasEntity.is_valid() ? atlasEntity.id() : 0u
            });
            fontEntity.destruct();
            if (atlasEntity.is_valid()) atlasEntity.destruct();
        }

        inline void updateLodConfig(flecs::world& world, const Core::LodConfig& config) {
            GetChannel(world).send(EcsRequest::UpdateLodConfig{config});
        }

        inline flecs::entity registerMeshGeometry(flecs::world& world, const std::string& name,
                                                  const std::vector<Vertex::Mesh>& vertices,
                                                  const std::vector<uint32_t>& indices,
                                                  const bool keepForNav = false,
                                                  const Core::LodBuildOptions& lodOptions = Core::LodBuildOptions{}) {
            ScopedRootScope root(world);
            LU_ASSERT(!name.empty(), "Assets", "registerMeshGeometry", "name must not be empty.");
            if (const auto existing = world.lookup(name.c_str())) {
                if (keepForNav && !existing.has<Component::CpuMeshGeometry>()) {
                    existing.set<Component::CpuMeshGeometry>({
                        Core::NavSourceMesh::fromVertices(vertices, indices),
                        /*isClockwise=*/true
                    });
                }
                return existing;
            }
            const flecs::entity geometry = world.entity(name.c_str());
            Core::MeshLodChainCpu lodChain = Core::LodBuilder::buildMeshLods(vertices, indices, lodOptions);
            GetChannel(world).send(EcsRequest::RegisterMeshGeometry{
                geometry.id(),
                std::move(lodChain.vertices),
                std::move(lodChain.indices),
                std::move(lodChain.slices)
            });
            if (keepForNav) {
                geometry.set<Component::CpuMeshGeometry>({
                    Core::NavSourceMesh::fromVertices(vertices, indices),
                    /*isClockwise=*/true
                });
            }
            return geometry;
        }

        template<typename Shape>
        inline flecs::entity registerShape(flecs::world& world, const std::string& name,
                                           const Shape& shape, const bool keepForNav = false) {
            return registerMeshGeometry(world, name, shape.getVertices(), shape.getIndices(), keepForNav);
        }

        inline void unregisterMeshGeometry(flecs::world& world, const std::string& name) {
            ScopedRootScope root(world);
            const flecs::entity geometry = world.lookup(name.c_str());
            if (!geometry.is_valid()) return;
            GetChannel(world).send(EcsRequest::UnregisterMeshGeometry{geometry.id()});
            geometry.destruct();
        }

        inline flecs::entity registerNavGeometry(flecs::world& world, const std::string& name,
                                                 std::vector<glm::vec3> positions,
                                                 std::vector<uint32_t> indices,
                                                 const bool isClockwise = false) {
            ScopedRootScope root(world);
            LU_ASSERT(!name.empty(), "Assets", "registerNavGeometry", "name must not be empty.");
            if (const auto existing = world.lookup(name.c_str())) return existing;
            const flecs::entity geometry = world.entity(name.c_str());
            geometry.set<Component::CpuMeshGeometry>({
                Core::NavSourceMesh::fromPositions(std::move(positions), std::move(indices)),
                isClockwise
            });
            return geometry;
        }

        template<typename Shape>
        inline flecs::entity registerNavShape(flecs::world& world, const std::string& name, const Shape& shape) {
            ScopedRootScope root(world);
            LU_ASSERT(!name.empty(), "Assets", "registerNavShape", "name must not be empty.");
            if (const auto existing = world.lookup(name.c_str())) return existing;
            const flecs::entity geometry = world.entity(name.c_str());
            geometry.set<Component::CpuMeshGeometry>({
                Core::NavSourceMesh::fromVertices(shape.getVertices(), shape.getIndices()),
                /*isClockwise=*/true
            });
            return geometry;
        }

        inline flecs::entity registerMesh2DGeometry(flecs::world& world, const std::string& name,
                                                    const std::vector<Vertex::Vertex2D>& vertices,
                                                    const std::vector<uint32_t>& indices) {
            ScopedRootScope root(world);
            LU_ASSERT(!name.empty(), "Assets", "registerMesh2DGeometry", "name must not be empty.");
            if (const auto existing = world.lookup(name.c_str())) return existing;
            const flecs::entity geometry = world.entity(name.c_str());
            GetChannel(world).send(EcsRequest::RegisterMesh2DGeometry{geometry.id(), vertices, indices});
            return geometry;
        }

        template<typename Shape>
        inline flecs::entity registerShape2D(flecs::world& world, const std::string& name, const Shape& shape) {
            return registerMesh2DGeometry(world, name, shape.getVertices(), shape.getIndices());
        }

        inline void unregisterMesh2DGeometry(flecs::world& world, const std::string& name) {
            ScopedRootScope root(world);
            const flecs::entity geometry = world.lookup(name.c_str());
            if (!geometry.is_valid()) return;
            GetChannel(world).send(EcsRequest::UnregisterMesh2DGeometry{geometry.id()});
            geometry.destruct();
        }

        inline flecs::entity registerTexture(flecs::world& world, const std::string& name, const std::string& filePath) {
            ScopedRootScope root(world);
            LU_ASSERT(!name.empty(), "Assets", "registerTexture", "name must not be empty.");
            if (const auto existing = world.lookup(name.c_str())) return existing;
            const flecs::entity tex = world.entity(name.c_str());
            Core::TextureCpu cpuTex(filePath);
            GetChannel(world).send(EcsRequest::RegisterTexture{tex.id(), std::move(cpuTex)});
            return tex;
        }

        inline flecs::entity registerTexture(flecs::world& world, const std::string& name, Core::TextureCpu&& cpuTexture) {
            ScopedRootScope root(world);
            LU_ASSERT(!name.empty(), "Assets", "registerTexture", "name must not be empty.");
            if (const auto existing = world.lookup(name.c_str())) return existing;
            const flecs::entity tex = world.entity(name.c_str());
            GetChannel(world).send(EcsRequest::RegisterTexture{tex.id(), std::move(cpuTexture)});
            return tex;
        }

        inline void unregisterTexture(flecs::world& world, const std::string& name) {
            ScopedRootScope root(world);
            const flecs::entity tex = world.lookup(name.c_str());
            if (!tex.is_valid()) return;
            GetChannel(world).send(EcsRequest::UnregisterTexture{tex.id()});
            tex.destruct();
        }

        // Node index of a skeleton asset by name (for SkeletonMesh::nodeIndex attachments).
        inline uint32_t skeletonNode(const flecs::world& world, const std::string& skeletonName, const std::string& nodeName) {
            const Core::SkeletonAsset* sk = Core::GetAnimationLibrary(world).findSkeleton(skeletonName);
            LU_ASSERT(sk, "Assets", "skeletonNode", "Unknown skeleton: " + skeletonName)
            const uint32_t node = sk->findNode(nodeName);
            LU_ASSERT(node != UINT32_MAX, "Assets", "skeletonNode", "Unknown node: " + nodeName)
            return node;
        }

    } // namespace Assets
} // namespace Lu
