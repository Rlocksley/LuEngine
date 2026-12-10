#include "App.hpp"
#include "ResourceHelpers.hpp"
#include "Shape.hpp"
#include "FlyingCamera.hpp"
#include "component/Material.hpp"
#include "component/Mesh.hpp"
#include "component/MultiMesh.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include <algorithm>
#include <cmath>
#include <random>

// Phase 3 demo: 50,000 realistic V-folded grass blades using compact 48-byte FoliageInstance
// (2.4 MB VRAM total, single Static GPU buffer, 0 compute pipelines) grouped in organic tufts
// with spatially correlated rolling wind gusts driven live via MultiMeshParams.
struct CompactFoliageModule {
    static constexpr uint32_t BLADE_COUNT = 50000;

    struct WindClock {
        float time{0.0f};
    };

    // Builds a realistic 6-segment grass blade with a V-shaped central midrib crease
    // (3 vertices per row: left edge, raised center rib, right edge) tapering to a fine tip.
    // The angled left/right normals give genuine 3D volume and crisp specular glints.
    static void buildGrassBladeMesh(std::vector<Lu::Vertex::Mesh>& verts, std::vector<uint32_t>& indices) {
        constexpr int segs = 6;
        verts.clear();
        indices.clear();

        for (int i = 0; i < segs; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(segs);
            // Organic blade silhouette: slight swell near base, smooth taper toward tip
            const float taper = std::pow(1.0f - t, 0.72f);
            const float halfW = 0.042f * (0.85f + 0.25f * std::sin(t * 3.14159f)) * taper;
            const float ribDepth = 0.011f * taper;
            const float y = t;

            const glm::vec3 nLeft  = glm::normalize(glm::vec3(-0.38f, 0.22f, 0.90f));
            const glm::vec3 nMid   = glm::normalize(glm::vec3( 0.00f, 0.25f, 0.97f));
            const glm::vec3 nRight = glm::normalize(glm::vec3( 0.38f, 0.22f, 0.90f));

            verts.push_back(Lu::Vertex::Mesh{{-halfW, y,  0.0f},     nLeft,  {1, 1, 1, 1}, {0.0f, t}});
            verts.push_back(Lu::Vertex::Mesh{{  0.0f, y, -ribDepth}, nMid,   {1, 1, 1, 1}, {0.5f, t}});
            verts.push_back(Lu::Vertex::Mesh{{ halfW, y,  0.0f},     nRight, {1, 1, 1, 1}, {1.0f, t}});
        }

        // Fine tapered tip vertex
        const uint32_t tipIndex = static_cast<uint32_t>(verts.size());
        verts.push_back(Lu::Vertex::Mesh{
            {0.0f, 1.0f, 0.0f},
            glm::normalize(glm::vec3(0.0f, 0.38f, 0.92f)),
            {1, 1, 1, 1},
            {0.5f, 1.0f}
        });

        for (int i = 0; i < segs - 1; ++i) {
            const uint32_t row0 = static_cast<uint32_t>(i * 3);
            const uint32_t row1 = static_cast<uint32_t>((i + 1) * 3);
            // Left half quad
            indices.push_back(row0 + 0); indices.push_back(row1 + 0); indices.push_back(row0 + 1);
            indices.push_back(row0 + 1); indices.push_back(row1 + 0); indices.push_back(row1 + 1);
            // Right half quad
            indices.push_back(row0 + 1); indices.push_back(row1 + 1); indices.push_back(row0 + 2);
            indices.push_back(row0 + 2); indices.push_back(row1 + 1); indices.push_back(row1 + 2);
        }

        // Top tip fan (left -> tip -> mid, mid -> tip -> right)
        const uint32_t lastRow = static_cast<uint32_t>((segs - 1) * 3);
        indices.push_back(lastRow + 0); indices.push_back(tipIndex); indices.push_back(lastRow + 1);
        indices.push_back(lastRow + 1); indices.push_back(tipIndex); indices.push_back(lastRow + 2);
    }

    // Simple smooth 2D field for spatially correlated meadow patches (height & dry/lush tint)
    static float patchNoise(float x, float z) {
        return 0.5f
            + 0.28f * std::sin(x * 0.22f + z * 0.17f)
            + 0.22f * std::cos(x * 0.13f - z * 0.31f + 1.4f);
    }

    explicit CompactFoliageModule(flecs::world& world) {
        world.import<Lu::Module::FlyingCamera>();
        world.set<WindClock>({});

        // Register pipelines & geometry on this world's channel via EcsRequests.
        const flecs::entity groundPipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
            .name = "MeshPipe::GroundBasic",
            .capacity = 16,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_basic.frag.spv"
        });

        const flecs::entity groundCube = Lu::Assets::registerShape(
            world,
            "Mesh::MeadowGround",
            Lu::Shape::Cube{
                .halfSize = glm::vec3(0.5f),
                .offset = glm::vec3(0.0f),
                .color = glm::vec4(1.0f)
            });

        const flecs::entity foliagePipe = Lu::Assets::registerMultiMeshPipe(world, Lu::GraphicsPipelineConfig{
            .name = "MultiMeshPipe::FoliageCompact",
            .capacity = Lu::Core::MAX_MULTI_MESH_INSTANCES,
            .vertexShader = "shader/multi_mesh_foliage_compact.vert.spv",
            .fragmentShader = "shader/multi_mesh_foliage_compact.frag.spv",
            .cullMode = VK_CULL_MODE_NONE
        });

        std::vector<Lu::Vertex::Mesh> bladeVerts;
        std::vector<uint32_t> bladeIndices;
        buildGrassBladeMesh(bladeVerts, bladeIndices);
        const flecs::entity bladeMesh = Lu::Assets::registerMeshGeometry(
            world, "Mesh::CompactGrassBlade", bladeVerts, bladeIndices);

        world.entity("Camera")
            .set(Lu::Component::FlyingCamera{
                .position = glm::vec3(0.0f, 2.4f, 12.0f),
                .angle = Lu::Component::FlyingCamera::lookAt(
                    glm::vec3(0.0f, 2.4f, 12.0f), glm::vec3(0.0f, 0.35f, 0.0f)),
                .speed = 7.0f,
                .rotationSpeed = 0.005f,
                .fov = glm::radians(60.0f),
                .nearClip = 0.1f,
                .farClip = 300.0f
            })
            .add<Lu::Component::Transform>();

        // Dark earthy ground plane beneath the grass so roots look grounded
        {
            Lu::Component::Transform gt{};
            gt.position = glm::vec3(0.0f, -0.05f, 0.0f);
            gt.scale = glm::vec3(32.0f, 0.1f, 32.0f);
            const auto ground = world.entity("Ground")
                .set(gt)
                .add<Lu::Component::TransformGpu>();
            world.entity("GroundMesh")
                .child_of(ground)
                .set(Lu::Component::Mesh{.mesh = groundCube, .pipeline = groundPipe})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(0.09f, 0.075f, 0.045f, 1.0f),
                    .ambient = glm::vec4(0.045f, 0.04f, 0.025f, 1.0f)
                });
        }

        const auto parent = world.entity("MeadowParent")
            .set(Lu::Component::Transform{})
            .add<Lu::Component::TransformGpu>();

        // Partition the meadow into 4x4 = 16 spatial Static chunks (3,200 blades/chunk = 51,200 total).
        // Each chunk's blades are shuffled once so multi_mesh_cull.comp can smoothly thin distant chunks
        // by scaling drawCmd.instanceCount with zero per-instance compute cost.
        constexpr int CHUNKS_PER_SIDE = 4;
        constexpr float CHUNK_SIZE = 7.0f;
        constexpr uint32_t BLADES_PER_CHUNK = 3200;
        std::mt19937 rng(42);
        std::uniform_real_distribution<float> dist01(0.0f, 1.0f);

        Lu::Component::MultiMeshParams initialParams{};
        // params[0] = (windDir.x, windDir.z, windStrength, windSpeed)
        // params[1] = (macroFreq, mesoFreq, microFlutter, bendStiffness)
        initialParams.params[0] = glm::vec4(0.92f, 0.38f, 0.58f, 1.65f);
        initialParams.params[1] = glm::vec4(0.11f, 0.34f, 0.06f, 1.0f);
        initialParams.setDistanceThinning(/*thinStartDist=*/10.0f, /*maxDrawDist=*/45.0f, /*minFraction=*/0.22f, /*minInstances=*/256u);

        for (int cz = 0; cz < CHUNKS_PER_SIDE; ++cz) {
            for (int cx = 0; cx < CHUNKS_PER_SIDE; ++cx) {
                const float minX = (static_cast<float>(cx) - CHUNKS_PER_SIDE * 0.5f) * CHUNK_SIZE;
                const float minZ = (static_cast<float>(cz) - CHUNKS_PER_SIDE * 0.5f) * CHUNK_SIZE;
                const float centerX = minX + CHUNK_SIZE * 0.5f;
                const float centerZ = minZ + CHUNK_SIZE * 0.5f;

                auto blades = std::make_shared<std::vector<Lu::Core::FoliageInstance>>();
                blades->reserve(BLADES_PER_CHUNK);

                while (blades->size() < BLADES_PER_CHUNK) {
                    const float clumpX = minX + dist01(rng) * CHUNK_SIZE;
                    const float clumpZ = minZ + dist01(rng) * CHUNK_SIZE;
                    const float patch = patchNoise(clumpX, clumpZ);
                    const float clumpHeight = 0.50f + 0.55f * patch + 0.20f * dist01(rng);
                    const float clumpPhase = dist01(rng) * 6.2831853f;
                    const int clumpSize = 5 + static_cast<int>(dist01(rng) * 7.0f);

                    for (int k = 0; k < clumpSize && blades->size() < BLADES_PER_CHUNK; ++k) {
                        const float angle = dist01(rng) * 6.2831853f;
                        const float r = 0.02f + 0.16f * std::sqrt(dist01(rng));
                        const float x = clumpX + std::cos(angle) * r;
                        const float z = clumpZ + std::sin(angle) * r;

                        const float outwardYaw = angle + (dist01(rng) - 0.5f) * 1.1f;
                        const float height = clumpHeight * (0.72f + 0.45f * dist01(rng));
                        const float arch = 0.25f + 0.55f * dist01(rng) + 0.25f * (r / 0.18f);

                        const float dryMix = std::clamp(1.0f - patch + (dist01(rng) - 0.5f) * 0.25f, 0.0f, 1.0f);
                        const glm::vec3 lushColor(0.18f, 0.52f, 0.12f);
                        const glm::vec3 warmColor(0.40f, 0.48f, 0.14f);
                        const glm::vec3 tint = glm::mix(lushColor, warmColor, dryMix) * (0.85f + 0.30f * dist01(rng));

                        Lu::Core::FoliageInstance b{};
                        b.posScale = glm::vec4(x, 0.0f, z, height);
                        b.rotBendPhase = glm::vec4(
                            outwardYaw,
                            arch,
                            0.75f + 0.55f * dist01(rng),
                            clumpPhase * 0.5f + dist01(rng) * 3.14159f
                        );
                        b.colorAoType = glm::vec4(tint, 0.22f + 0.10f * dist01(rng));
                        blades->push_back(b);
                    }
                }

                // Shuffle once so any prefix [0..activeCount) stays spatially uniform!
                std::shuffle(blades->begin(), blades->end(), rng);

                auto payload = Lu::Core::MultiMeshRawPayload::from(
                    std::move(blades), Lu::Core::MultiMeshInstanceFormat::Foliage48);

                const std::string chunkName = "MeadowChunk_" + std::to_string(cx) + "_" + std::to_string(cz);
                world.entity(chunkName.c_str())
                    .child_of(parent)
                    .set(Lu::Component::MultiMesh{
                        bladeMesh,
                        flecs::entity::null(),
                        foliagePipe,
                        std::move(payload),
                        glm::vec4(centerX, 0.6f, centerZ, CHUNK_SIZE * 0.80f),
                        Lu::Component::MultiMeshMode::Static
                    })
                    .set(initialParams);
            }
        }

        // Live runtime MultiMeshParams update: slowly shift wind direction & gust intensity across all chunks.
        world.system<Lu::Component::MultiMeshParams>("CompactFoliage::WindGust")
            .with<Lu::Component::MultiMesh>()
            .kind(flecs::OnUpdate)
            .run([](flecs::iter& it) {
                auto& clock = it.world().get_mut<WindClock>();
                clock.time += it.delta_time();
                const float t = clock.time;
                const float windAngle = 0.38f + 0.30f * std::sin(t * 0.18f);
                const float gust = 0.42f + 0.45f * (0.5f + 0.5f * std::sin(t * 0.55f + 0.4f * std::sin(t * 1.1f)));
                const float wx = std::cos(windAngle);
                const float wz = std::sin(windAngle);

                while (it.next()) {
                    auto params = it.field<Lu::Component::MultiMeshParams>(0);
                    for (int i = 0; i < it.count(); ++i) {
                        params[i].params[0].x = wx;
                        params[i].params[0].y = wz;
                        params[i].params[0].z = gust;
                        it.entity(i).modified<Lu::Component::MultiMeshParams>();
                    }
                }
            });
    }
};

int main() {
    Lu::App("LuEngine MultiMesh Phase 3 - Realistic Grass (50k Foliage48)", false, 1600, 1000)
        .importModule<CompactFoliageModule>()
        .run();
}
