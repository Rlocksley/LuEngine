// Crown & Bastion — LuEngine Strategy Game Demo
// Phase 3: Modular City Building, Construction Sites & Physics Demolition
#include "App.hpp"
#include "Shape.hpp"
#include "PhysicsModule.hpp"
#include "UITheme.hpp"

#include "strategy/StrategyCore.hpp"
#include "strategy/StrategyBattlefield.hpp"
#include "strategy/StrategyCamera.hpp"
#include "strategy/StrategyUnits.hpp"
#include "strategy/StrategyBuildings.hpp"
#include "strategy/StrategyPhase1Hud.hpp"

int main() {
    Lu::App("Crown & Bastion — LuEngine Strategy Demo (Phase 3)", false, 1440, 860)
        // 3D Pipelines (Solid PBR, OIT Transparent Ghosts/Markers, Skinned PBR Units)
        .registerMeshPipe(Lu::GraphicsPipelineConfig{
            .name           = Strategy::kPipeSolid,
            .capacity       = 16384,
            .vertexShader   = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv",
            .cullMode       = VK_CULL_MODE_NONE
        })
        .registerTransparentMeshPipe(Lu::TransparentGraphicsPipelineConfig{
            .name            = Strategy::kPipeGhost,
            .capacity        = 2048,
            .vertexShader    = "shader/mesh_basic.vert.spv",
            .fragmentShader  = "shader/mesh_basic_oit.frag.spv",
            .cullMode        = VK_CULL_MODE_BACK_BIT,
            .depthTestEnable = true,
            .depthCompareOp  = VK_COMPARE_OP_LESS
        })
        .registerSkeletonPipe(Lu::GraphicsPipelineConfig{
            .name           = Strategy::kPipeSkeleton,
            .capacity       = 1024 * 64,
            .vertexShader   = "shader/skeleton_basic.vert.spv",
            .fragmentShader = "shader/skeleton_pbr.frag.spv"
        })
        // Primitive Shapes (used for terrain, modular buildings, projectiles, markers)
        .registerShape(Strategy::kMeshCube,      Lu::Shape::Cube     {.halfSize = glm::vec3(1.0f), .offset = glm::vec3(0.0f), .color = glm::vec4(1.0f)})
        .registerShape(Strategy::kMeshSphere,    Lu::Shape::Sphere   {.radius = 1.0f, .latitudes = 18, .longitudes = 24, .offset = glm::vec3(0.0f), .color = glm::vec4(1.0f)})
        .registerShape(Strategy::kMeshGableRoof, Lu::Shape::GableRoof{.halfSize = glm::vec3(1.0f), .offset = glm::vec3(0.0f), .color = glm::vec4(1.0f)})
        .registerShape(Strategy::kMeshPyramid,   Lu::Shape::Pyramid  {.halfSize = glm::vec3(1.0f), .offset = glm::vec3(0.0f), .color = glm::vec4(1.0f)})
        .registerShape(Strategy::kMeshCylinder,  Lu::Shape::Cylinder {.radius = 1.0f, .halfHeight = 1.0f, .segments = 24, .offset = glm::vec3(0.0f), .color = glm::vec4(1.0f)})
        .registerShape(Strategy::kMeshCone,      Lu::Shape::Cone     {.radius = 1.0f, .halfHeight = 1.0f, .segments = 24, .offset = glm::vec3(0.0f), .color = glm::vec4(1.0f)})
        // Pre-load both character skeleton models (Adventurer & King) for Phase 2+
        .loadSkeletonModel(Strategy::kModelAdventurer, Strategy::kModelAdventurerFile, "Skeleton::", Strategy::kPipeSkeleton, 30.0f)
        .loadSkeletonModel(Strategy::kModelKing,       Strategy::kModelKingFile,       "Skeleton::", Strategy::kPipeSkeleton, 30.0f)
        // AAA 2-Pass SDF UI with ImperialGold Strategy Theme
        .useDefaultUI(Strategy::findSystemFont(), Lu::UI::Themes::ImperialGold())
        // Phase 1 + Phase 2 + Phase 3 Modules
        .importModule<Strategy::StrategyCoreModule>()
        .importModule<Strategy::StrategyBattlefieldModule>()
        .importModule<Strategy::StrategyCameraModule>()
        .importModule<Strategy::StrategyUnitModule>()
        .importModule<Strategy::StrategyBuildingModule>()
        .importModule<Strategy::StrategyPhase1HudModule>()
        .run();

    return 0;
}
