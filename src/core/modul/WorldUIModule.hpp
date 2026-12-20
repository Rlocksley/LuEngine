#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "WorldRenderBridge.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include "component/WorldUI.hpp"

namespace Lu {
    namespace Module {

        // Bridges World-Space 2D UI ECS components to EcsRequest::UpsertWorldSprite / UpsertWorldText.
        // MANDATORY TransformGpu: every WorldSprite3D / WorldText3D resolves its ownerTransformEntity
        // from itself or its nearest ancestor carrying BOTH Component::Transform and Component::TransformGpu.
        // There is NO inline worldPos fallback path.
        struct WorldUI {
            explicit WorldUI(flecs::world& world) {
                world.component<Component::WorldAnchor3D>();
                world.component<Component::WorldSprite3D>();
                world.component<Component::WorldText3D>();
                world.component<Component::WorldPopupAnim>();
                world.component<Component::WorldUIAnimRuntime>();
                world.component<Component::WorldSpriteGpuDirty>();
                world.component<Component::WorldTextGpuDirty>();

                // Mark sprite dirty whenever its component or anchor changes.
                world.observer<const Component::WorldSprite3D>()
                    .event(flecs::OnAdd)
                    .event(flecs::OnSet)
                    .each([](flecs::entity e, const Component::WorldSprite3D&) {
                        e.add<Component::WorldSpriteGpuDirty>();
                    });

                world.observer<const Component::WorldText3D>()
                    .event(flecs::OnAdd)
                    .event(flecs::OnSet)
                    .each([](flecs::entity e, const Component::WorldText3D&) {
                        e.add<Component::WorldTextGpuDirty>();
                    });

                world.observer<const Component::WorldAnchor3D>()
                    .event(flecs::OnAdd)
                    .event(flecs::OnSet)
                    .each([](flecs::entity e, const Component::WorldAnchor3D&) {
                        if (e.has<Component::WorldSprite3D>()) e.add<Component::WorldSpriteGpuDirty>();
                        if (e.has<Component::WorldText3D>())   e.add<Component::WorldTextGpuDirty>();
                    });

                // Emit destroy requests on removal.
                world.observer<const Component::WorldSprite3D>()
                    .event(flecs::OnRemove)
                    .each([](flecs::entity e, const Component::WorldSprite3D&) {
                        GetChannel(e.world()).send(EcsRequest::DestroyWorldSprite{e.id()});
                    });

                world.observer<const Component::WorldText3D>()
                    .event(flecs::OnRemove)
                    .each([](flecs::entity e, const Component::WorldText3D&) {
                        GetChannel(e.world()).send(EcsRequest::DestroyWorldText{e.id()});
                    });

                const auto requestPhase = world.lookup("Lu::Module::EcsRequestPhases::EcsRequestObjects3D");

                // Resolve owner entity that holds Transform + TransformGpu (mandatory).
                auto findTransformGpuOwner = [](flecs::entity e) -> flecs::entity {
                    flecs::entity cur = e;
                    while (cur.is_valid()) {
                        if (cur.has<Component::Transform>() && cur.has<Component::TransformGpu>()) {
                            return cur;
                        }
                        cur = cur.parent();
                    }
                    return flecs::entity{};
                };

                // Resolve WorldAnchor3D from self or nearest ancestor (default-initialized if omitted).
                auto findAnchor = [](flecs::entity e) -> Component::WorldAnchor3D {
                    flecs::entity cur = e;
                    while (cur.is_valid()) {
                        if (const auto* a = cur.try_get<Component::WorldAnchor3D>()) {
                            return *a;
                        }
                        cur = cur.parent();
                    }
                    return Component::WorldAnchor3D{};
                };

                world.system<const Component::WorldSprite3D>("EcsRequest::UpsertWorldSprite System")
                    .with<Component::WorldSpriteGpuDirty>()
                    .kind(requestPhase)
                    .run([findTransformGpuOwner, findAnchor](flecs::iter& it) {
                        std::vector<EcsRequest::EcsRequest> requests;
                        while (it.next()) {
                            auto sprites = it.field<const Component::WorldSprite3D>(0);
                            for (size_t i = 0; i < it.count(); ++i) {
                                flecs::entity e = it.entity(i);
                                const flecs::entity owner = findTransformGpuOwner(e);
                                LU_ASSERT(owner.is_valid(),
                                          "WorldUIModule",
                                          "UpsertWorldSprite",
                                          "WorldSprite3D entity (or ancestor) MUST have Component::Transform and Component::TransformGpu.");

                                const auto anchor = findAnchor(e);
                                const auto* rt = e.try_get<Component::WorldUIAnimRuntime>();
                                EcsRequest::UpsertWorldSprite req{};
                                req.entity = e.id();
                                req.ownerTransformEntity = owner.id();
                                req.anchor = anchor;
                                req.sprite = sprites[i];
                                req.texture = sprites[i].texture.id();
                                if (rt != nullptr) {
                                    req.animOffsetDelta = rt->offsetDelta;
                                    req.animScreenOffsetDelta = rt->screenOffsetDelta;
                                    req.animScaleMul = rt->scaleMul;
                                    req.animRotationOffset = rt->rotationOffset;
                                    req.animAlphaMul = rt->alphaMul;
                                }
                                requests.push_back(std::move(req));
                                e.remove<Component::WorldSpriteGpuDirty>();
                            }
                        }
                        if (!requests.empty()) {
                            GetChannel(it.world()).send(std::move(requests));
                        }
                    });

                world.system<const Component::WorldText3D>("EcsRequest::UpsertWorldText System")
                    .with<Component::WorldTextGpuDirty>()
                    .kind(requestPhase)
                    .run([findTransformGpuOwner, findAnchor](flecs::iter& it) {
                        std::vector<EcsRequest::EcsRequest> requests;
                        while (it.next()) {
                            auto texts = it.field<const Component::WorldText3D>(0);
                            for (size_t i = 0; i < it.count(); ++i) {
                                flecs::entity e = it.entity(i);
                                const flecs::entity owner = findTransformGpuOwner(e);
                                LU_ASSERT(owner.is_valid(),
                                          "WorldUIModule",
                                          "UpsertWorldText",
                                          "WorldText3D entity (or ancestor) MUST have Component::Transform and Component::TransformGpu.");

                                if (!texts[i].font.is_valid()) {
                                    e.remove<Component::WorldTextGpuDirty>();
                                    continue;
                                }

                                const auto anchor = findAnchor(e);
                                const auto* rt = e.try_get<Component::WorldUIAnimRuntime>();
                                EcsRequest::UpsertWorldText req{};
                                req.entity = e.id();
                                req.ownerTransformEntity = owner.id();
                                req.anchor = anchor;
                                req.text = texts[i];
                                req.font = texts[i].font.id();
                                if (rt != nullptr) {
                                    req.animOffsetDelta = rt->offsetDelta;
                                    req.animScreenOffsetDelta = rt->screenOffsetDelta;
                                    req.animScaleMul = rt->scaleMul;
                                    req.animRotationOffset = rt->rotationOffset;
                                    req.animAlphaMul = rt->alphaMul;
                                    req.revealCount = rt->revealCount;
                                }
                                requests.push_back(std::move(req));
                                e.remove<Component::WorldTextGpuDirty>();
                            }
                        }
                        if (!requests.empty()) {
                            GetChannel(it.world()).send(std::move(requests));
                        }
                    });
            }
        };

    } // namespace Module
} // namespace Lu
