// Crown & Bastion — LuEngine Strategy Game Demo
// Phase 8: Tech Tree, Policy Cards & Empire Command Suite
#include "App.hpp"
#include "Shape.hpp"
#include "PhysicsModule.hpp"
#include "AIModule.hpp"
#include "NavDebugModule.hpp"
#include "AIDebugModule.hpp"
#include "UITheme.hpp"

#include "strategy/StrategyCore.hpp"
#include "strategy/StrategyBattlefield.hpp"
#include "strategy/StrategyCamera.hpp"
#include "strategy/StrategyUnits.hpp"
#include "strategy/StrategyBuildings.hpp"
#include "strategy/StrategyEconomy.hpp"
#include "strategy/StrategyCombat.hpp"
#include "strategy/StrategyProgression.hpp"
#include "strategy/StrategyHud.hpp"

int main() {
    // Lift NavDebug wireframes cleanly above base plazas (y = 0.08)
    Lu::GetNavDebugConfig().yOffset     = 0.14f;
    Lu::GetNavDebugConfig().pathYOffset = 0.24f;
    Lu::GetNavDebugConfig().capacity    = 65536u;

    Lu::App("Crown & Bastion — LuEngine Strategy Demo (Phase 8)", false, 1440, 860)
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
        // Primitive Shapes (keepForNav = true so Recast/Detour can bake NavSurfaces from them!)
        .registerShape(Strategy::kMeshCube,      Lu::Shape::Cube     {.halfSize = glm::vec3(1.0f), .offset = glm::vec3(0.0f), .color = glm::vec4(1.0f)}, true)
        .registerShape(Strategy::kMeshSphere,    Lu::Shape::Sphere   {.radius = 1.0f, .latitudes = 18, .longitudes = 24, .offset = glm::vec3(0.0f), .color = glm::vec4(1.0f)}, true)
        .registerShape(Strategy::kMeshGableRoof, Lu::Shape::GableRoof{.halfSize = glm::vec3(1.0f), .offset = glm::vec3(0.0f), .color = glm::vec4(1.0f)}, true)
        .registerShape(Strategy::kMeshPyramid,   Lu::Shape::Pyramid  {.halfSize = glm::vec3(1.0f), .offset = glm::vec3(0.0f), .color = glm::vec4(1.0f)}, true)
        .registerShape(Strategy::kMeshCylinder,  Lu::Shape::Cylinder {.radius = 1.0f, .halfHeight = 1.0f, .segments = 24, .offset = glm::vec3(0.0f), .color = glm::vec4(1.0f)}, true)
        .registerShape(Strategy::kMeshCone,      Lu::Shape::Cone     {.radius = 1.0f, .halfHeight = 1.0f, .segments = 24, .offset = glm::vec3(0.0f), .color = glm::vec4(1.0f)}, true)
        // Pre-load both character skeleton models (Adventurer & King) for Phase 2+
        .loadSkeletonModel(Strategy::kModelAdventurer, Strategy::kModelAdventurerFile, "Skeleton::", Strategy::kPipeSkeleton, 30.0f)
        .loadSkeletonModel(Strategy::kModelKing,       Strategy::kModelKingFile,       "Skeleton::", Strategy::kPipeSkeleton, 30.0f)
        // AAA 2-Pass SDF UI with ImperialGold Strategy Theme
        .useDefaultUI(Strategy::findSystemFont(), Lu::UI::Themes::ImperialGold())
        // Engine Navigation + Game AI Stack
        .importModule<Lu::Module::AIModule>()
        .importModule<Lu::Module::NavDebugModule>()
        .importModule<Lu::Module::AIDebugModule>()
        // Phase 1-8 Strategy Modules
        .importModule<Strategy::StrategyCoreModule>()
        .importModule<Strategy::StrategyBattlefieldModule>()
        .importModule<Strategy::StrategyCameraModule>()
        .importModule<Strategy::StrategyUnitModule>()
        .importModule<Strategy::StrategyBuildingModule>()
        .importModule<Strategy::StrategyEconomyModule>()
        .importModule<Strategy::StrategyCombatModule>()
        .importModule<Strategy::StrategyProgressionModule>()
        .importModule<Strategy::StrategyHudModule>()
        .run();

    return 0;
}
