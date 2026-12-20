#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "WorldRenderBridge.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include "component/WorldUI.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Lu {
    namespace Module {

        namespace WorldUIAnimDetail {

            // Analytical response of a damped harmonic oscillator starting at 0 approaching 1.
            // Under-damped parameters (default stiffness=220, damping=14) produce a juicy overshoot!
            inline float evalDampedSpring(const float t, const float stiffness, const float damping) {
                if (t <= 0.0f) return 0.0f;
                const float omega0 = std::sqrt(std::max(stiffness, 1.0f));
                const float zeta = std::clamp(damping / (2.0f * omega0), 0.05f, 2.0f);
                if (zeta < 1.0f) {
                    const float omegaD = omega0 * std::sqrt(1.0f - zeta * zeta);
                    const float env = std::exp(-zeta * omega0 * t);
                    const float c = std::cos(omegaD * t);
                    const float s = std::sin(omegaD * t);
                    return 1.0f - env * (c + (zeta / std::sqrt(1.0f - zeta * zeta)) * s);
                }
                const float env = std::exp(-omega0 * t);
                return 1.0f - env * (1.0f + omega0 * t);
            }

            inline float clamp01(const float v) {
                return std::clamp(v, 0.0f, 1.0f);
            }

            inline float easeOutCubic(const float u) {
                const float inv = 1.0f - clamp01(u);
                return 1.0f - inv * inv * inv;
            }

            inline float easeInCubic(const float u) {
                const float c = clamp01(u);
                return c * c * c;
            }

            inline void markDirty(flecs::entity e) {
                if (e.has<Component::WorldSprite3D>()) e.add<Component::WorldSpriteGpuDirty>();
                if (e.has<Component::WorldText3D>())   e.add<Component::WorldTextGpuDirty>();
            }

            inline void evaluateAnim(const Component::WorldPopupAnim& anim,
                                     Component::WorldUIAnimRuntime& rt,
                                     const float dt,
                                     const bool hasText,
                                     const uint32_t textLen,
                                     Component::WorldPopupAnim& mutableAnim) {
                // Reset runtime if triggerCounter incremented (zero-respawn replay)
                if (anim.triggerCounter != rt.lastTrigger) {
                    rt.lastTrigger = anim.triggerCounter;
                    mutableAnim.elapsed = 0.0f;
                    mutableAnim.state = WorldAnimState::Entering;
                }

                // Nothing to do when idle/finished/hidden
                if (mutableAnim.state == WorldAnimState::Hidden) {
                    if (rt.alphaMul != 0.0f) {
                        rt.alphaMul = 0.0f;
                        rt.scaleMul = {0.0f, 0.0f};
                        rt.dirty = true;
                    }
                    return;
                }
                if (mutableAnim.state == WorldAnimState::Finished) {
                    return;
                }

                mutableAnim.elapsed += std::max(dt, 0.0f);
                const float t = mutableAnim.elapsed;
                const float enterDur = std::max(mutableAnim.enterDuration, 0.001f);
                const float exitDur  = std::max(mutableAnim.exitDuration, 0.001f);

                // Reset frame deltas before applying current preset
                glm::vec2 scaleMul{1.0f, 1.0f};
                float rotOffset = 0.0f;
                glm::vec3 offsetDelta{0.0f, 0.0f, 0.0f};
                glm::vec2 screenOffsetDelta{0.0f, 0.0f};
                float alphaMul = 1.0f;
                uint32_t revealCount = UINT32_MAX;

                if (mutableAnim.state == WorldAnimState::Entering) {
                    const float u = clamp01(t / enterDur);
                    switch (mutableAnim.preset) {
                        case WorldAnimPreset::None:
                            break;

                        case WorldAnimPreset::PopWobble: {
                            // Juicy spring scale overshoot + decaying pendulum wobble (ideal for '?' / '!')
                            const float s = evalDampedSpring(t, mutableAnim.springStiffness, mutableAnim.springDamping);
                            scaleMul = {std::max(s, 0.0f), std::max(s, 0.0f)};
                            const float wobbleDecay = std::exp(-5.5f * t);
                            rotOffset = std::sin(mutableAnim.frequency * t) * wobbleDecay * mutableAnim.amplitude;
                            alphaMul = clamp01(u * 4.0f);
                            break;
                        }

                        case WorldAnimPreset::PopBounce: {
                            // Squash-and-stretch elastic pop-in
                            const float s = evalDampedSpring(t, mutableAnim.springStiffness, mutableAnim.springDamping * 0.8f);
                            const float squash = std::sin(u * 3.14159265f * 2.0f) * (1.0f - u) * 0.25f;
                            scaleMul = {std::max(s + squash, 0.0f), std::max(s - squash, 0.0f)};
                            alphaMul = clamp01(u * 5.0f);
                            break;
                        }

                        case WorldAnimPreset::DamageNumberArc: {
                            const float gravity = 7.5f;
                            offsetDelta.x = mutableAnim.arcVelocity.x * t;
                            offsetDelta.y = mutableAnim.arcVelocity.y * t - 0.5f * gravity * t * t;
                            // Crisp punch scale on spawn settling to 1.0
                            const float punch = 1.0f + 0.55f * std::exp(-10.0f * t);
                            scaleMul = {punch, punch};
                            // Smooth fade during the last 35% of enterDuration
                            alphaMul = (u < 0.65f) ? 1.0f : clamp01(1.0f - (u - 0.65f) / 0.35f);
                            break;
                        }

                        case WorldAnimPreset::PulseAlert: {
                            const float s = evalDampedSpring(t, mutableAnim.springStiffness, mutableAnim.springDamping);
                            scaleMul = {std::max(s, 0.0f), std::max(s, 0.0f)};
                            alphaMul = clamp01(u * 3.0f);
                            break;
                        }

                        case WorldAnimPreset::FloatBob: {
                            const float ease = easeOutCubic(u);
                            offsetDelta.y = std::sin(mutableAnim.frequency * t) * mutableAnim.amplitude * ease;
                            alphaMul = ease;
                            break;
                        }

                        case WorldAnimPreset::Shake: {
                            const float decay = std::exp(-6.0f * t);
                            screenOffsetDelta.x = std::sin(mutableAnim.frequency * 2.5f * t) * mutableAnim.amplitude * 14.0f * decay;
                            rotOffset = std::cos(mutableAnim.frequency * 2.1f * t) * mutableAnim.amplitude * 0.18f * decay;
                            break;
                        }

                        case WorldAnimPreset::Typewriter: {
                            if (hasText) {
                                const float charsPerSec = std::max(mutableAnim.frequency, 1.0f);
                                const uint32_t count = static_cast<uint32_t>(std::floor(t * charsPerSec));
                                revealCount = std::min(count, textLen);
                            }
                            break;
                        }

                        case WorldAnimPreset::SlideFadeIn: {
                            const float ease = easeOutCubic(u);
                            screenOffsetDelta.y = (1.0f - ease) * 28.0f * mutableAnim.amplitude;
                            alphaMul = ease;
                            break;
                        }

                        case WorldAnimPreset::ShrinkPopOut: {
                            // Brief anticipation swell then fast shrink
                            if (u < 0.28f) {
                                const float k = u / 0.28f;
                                const float s = 1.0f + 0.14f * std::sin(k * 3.14159265f * 0.5f);
                                scaleMul = {s, s};
                            } else {
                                const float k = (u - 0.28f) / 0.72f;
                                const float s = std::max(1.14f * (1.0f - easeInCubic(k)), 0.0f);
                                scaleMul = {s, s};
                                alphaMul = clamp01(1.0f - k);
                            }
                            break;
                        }
                    }

                    // Advance Entering -> Active / Exiting
                    bool enterDone = (t >= enterDur);
                    if (mutableAnim.preset == WorldAnimPreset::Typewriter && hasText) {
                        enterDone = (revealCount >= textLen);
                    }
                    if (enterDone) {
                        mutableAnim.elapsed = 0.0f;
                        if (mutableAnim.preset == WorldAnimPreset::DamageNumberArc ||
                            mutableAnim.preset == WorldAnimPreset::ShrinkPopOut) {
                            mutableAnim.state = WorldAnimState::Finished;
                            alphaMul = 0.0f;
                            scaleMul = {0.0f, 0.0f};
                        } else {
                            mutableAnim.state = WorldAnimState::Active;
                        }
                    }
                } else if (mutableAnim.state == WorldAnimState::Active) {
                    // Looping idle motion for certain presets while Active
                    if (mutableAnim.preset == WorldAnimPreset::PulseAlert) {
                        const float p = 1.0f + 0.08f * mutableAnim.amplitude * std::sin(t * mutableAnim.frequency * 0.5f);
                        scaleMul = {p, p};
                    } else if (mutableAnim.preset == WorldAnimPreset::FloatBob) {
                        offsetDelta.y = std::sin(t * mutableAnim.frequency) * mutableAnim.amplitude;
                    } else if (mutableAnim.preset == WorldAnimPreset::PopWobble) {
                        // Continue decaying subtle tail wobble smoothly if hold time allows
                        const float tail = std::exp(-5.5f * (enterDur + t));
                        rotOffset = std::sin(mutableAnim.frequency * (enterDur + t)) * tail * mutableAnim.amplitude;
                    }

                    if (mutableAnim.holdDuration > 0.0f && t >= mutableAnim.holdDuration) {
                        mutableAnim.elapsed = 0.0f;
                        mutableAnim.state = WorldAnimState::Exiting;
                    }
                } else if (mutableAnim.state == WorldAnimState::Exiting) {
                    const float u = clamp01(t / exitDur);
                    const float shrink = std::max(1.0f - easeInCubic(u), 0.0f);
                    scaleMul = {shrink, shrink};
                    alphaMul = clamp01(1.0f - u);
                    if (u >= 1.0f) {
                        mutableAnim.state = WorldAnimState::Finished;
                        alphaMul = 0.0f;
                        scaleMul = {0.0f, 0.0f};
                    }
                }

                // Zero-overhead steady state: only flag dirty if output actually changed
                const bool changed =
                    rt.scaleMul != scaleMul ||
                    rt.rotationOffset != rotOffset ||
                    rt.offsetDelta != offsetDelta ||
                    rt.screenOffsetDelta != screenOffsetDelta ||
                    rt.alphaMul != alphaMul ||
                    rt.revealCount != revealCount;

                if (changed) {
                    rt.scaleMul = scaleMul;
                    rt.rotationOffset = rotOffset;
                    rt.offsetDelta = offsetDelta;
                    rt.screenOffsetDelta = screenOffsetDelta;
                    rt.alphaMul = alphaMul;
                    rt.revealCount = revealCount;
                    rt.dirty = true;
                }
            }

        } // namespace WorldUIAnimDetail

        // Bridges World-Space 2D UI ECS components to EcsRequest::UpsertWorldSprite / UpsertWorldText,
        // drives WorldPopupAnim spring/wobble/arc/typewriter evaluators, decays trailing health bars,
        // and reclaims finished transient entities cleanly.
        // MANDATORY TransformGpu: every WorldSprite3D / WorldText3D resolves its ownerTransformEntity
        // from itself or its nearest ancestor carrying BOTH Component::Transform and Component::TransformGpu.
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

                world.observer<const Component::WorldPopupAnim>()
                    .event(flecs::OnAdd)
                    .each([](flecs::entity e, const Component::WorldPopupAnim& anim) {
                        if (!e.has<Component::WorldUIAnimRuntime>()) {
                            Component::WorldUIAnimRuntime rt{};
                            rt.lastTrigger = anim.triggerCounter;
                            e.set<Component::WorldUIAnimRuntime>(rt);
                        }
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

                // Phase 5.1 & 5.2: Evaluate WorldPopupAnim state machine & spring/wobble curves
                world.system<Component::WorldPopupAnim, Component::WorldUIAnimRuntime>("WorldUI::PopupAnimTick")
                    .kind(flecs::OnUpdate)
                    .run([](flecs::iter& it) {
                        std::vector<flecs::entity> toDestroy;
                        const float dt = std::min(it.delta_time(), 0.1f);
                        while (it.next()) {
                            auto anims = it.field<Component::WorldPopupAnim>(0);
                            auto runtimes = it.field<Component::WorldUIAnimRuntime>(1);
                            for (size_t i = 0; i < it.count(); ++i) {
                                flecs::entity e = it.entity(i);
                                const auto* textComp = e.try_get<Component::WorldText3D>();
                                const bool hasText = (textComp != nullptr);
                                const uint32_t textLen = hasText ? static_cast<uint32_t>(textComp->text.size()) : 0u;

                                WorldUIAnimDetail::evaluateAnim(
                                    anims[i], runtimes[i], dt, hasText, textLen, anims[i]
                                );

                                if (runtimes[i].dirty) {
                                    WorldUIAnimDetail::markDirty(e);
                                    runtimes[i].dirty = false;
                                }

                                if (anims[i].state == WorldAnimState::Finished && anims[i].autoDestroyOnFinish) {
                                    toDestroy.push_back(e);
                                }
                            }
                        }
                        for (flecs::entity e : toDestroy) {
                            if (e.is_valid()) {
                                e.destruct();
                            }
                        }
                    });

                // Phase 5.3: Smooth trailing damage drain on SdfProgressBar sprites
                world.system<Component::WorldSprite3D>("WorldUI::TrailingBarDecay")
                    .kind(flecs::OnUpdate)
                    .each([](flecs::entity e, Component::WorldSprite3D& sprite) {
                        if (sprite.kind != WorldSpriteKind::SdfProgressBar) return;
                        if (sprite.delayedFillAmount > sprite.fillAmount + 0.001f) {
                            const float drainSpeed = 0.45f; // full bar drains in ~2.2s
                            const float dt = std::min(e.world().delta_time(), 0.1f);
                            sprite.delayedFillAmount = std::max(
                                sprite.fillAmount,
                                sprite.delayedFillAmount - drainSpeed * dt
                            );
                            e.add<Component::WorldSpriteGpuDirty>();
                        } else if (sprite.delayedFillAmount < sprite.fillAmount) {
                            sprite.delayedFillAmount = sprite.fillAmount;
                            e.add<Component::WorldSpriteGpuDirty>();
                        }
                    });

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
