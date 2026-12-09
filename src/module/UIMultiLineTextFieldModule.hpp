#pragma once

#include "flecs.h"
#include "UIMultiLineTextField.hpp"
#include "UIWindow.hpp"
#include "UITheme.hpp"
#include "ClickBox2D.hpp"
#include "WorldRenderBridge.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include "component/Clip2D.hpp"
#include "component/InputState.hpp"
#include <GLFW/glfw3.h>
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace Lu {
namespace Module {

namespace UIMultiLineDetail {
    inline void destroyEntity(flecs::entity& e) {
        if (e.id() != 0 && e.is_alive()) e.destruct();
        e = flecs::entity{};
    }

    inline void destroyEntries(Component::UIMultiLineTextFieldState& s) {
        for (auto& e : s.entryEntities) destroyEntity(e);
        s.entryEntities.clear();
        destroyEntity(s.editTextT);
        s.editTextLeaf = flecs::entity{};
    }

    inline void destroyParts(Component::UIMultiLineTextFieldState& s) {
        destroyEntries(s);
        destroyEntity(s.backgroundT); s.backgroundM = flecs::entity{};
        destroyEntity(s.viewport);    s.content = flecs::entity{};
        destroyEntity(s.scrollHit);
        destroyEntity(s.trackT);      s.trackM = flecs::entity{};
        destroyEntity(s.thumbT);      s.thumbVisualT = flecs::entity{}; s.thumbM = flecs::entity{}; s.thumbHit = flecs::entity{};
    }

    inline size_t prevUtf8(const std::string& s, size_t pos) {
        if (pos == 0) return 0;
        --pos;
        while (pos > 0 && (static_cast<unsigned char>(s[pos]) & 0xC0) == 0x80) --pos;
        return pos;
    }

    inline size_t nextUtf8(const std::string& s, size_t pos) {
        if (pos >= s.size()) return s.size();
        ++pos;
        while (pos < s.size() && (static_cast<unsigned char>(s[pos]) & 0xC0) == 0x80) ++pos;
        return pos;
    }

    inline std::string encodeUtf8(uint32_t cp) {
        std::string out;
        if (cp < 0x80u) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800u) {
            out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp < 0x10000u) {
            out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else {
            out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
        return out;
    }

    struct VisualLine {
        size_t startByte{0};
        size_t endByte{0};        // exclusive; excludes trailing '\n'
        bool endsWithNewline{false};
    };

    // Builds the exact wrapped visual line ranges matching TextLayout.hpp's word-wrap logic.
    inline std::vector<VisualLine> computeVisualLines(flecs::entity font, const std::string& text,
                                                      const float fontSize, const float lineSpacing,
                                                      const float maxWidth) {
        std::vector<VisualLine> lines;
        const auto& fm = (font.is_valid() ? Core::GetBridge(font.world()) : Core::GetCurrentBridge()).fontMetrics;
        const size_t n = text.size();
        size_t lineStart = 0;

        while (lineStart <= n) {
            // Find hard newline boundary
            size_t nl = text.find('\n', lineStart);
            const bool hasNl = (nl != std::string::npos);
            const size_t segEnd = hasNl ? nl : n;

            // Word-wrap [lineStart, segEnd) against maxWidth
            size_t curStart = lineStart;
            if (curStart == segEnd) {
                lines.push_back({curStart, segEnd, hasNl});
            } else {
                while (curStart < segEnd) {
                    if (maxWidth <= 0.f ||
                        fm.measureText(font.id(), text.substr(curStart, segEnd - curStart), fontSize, lineSpacing, 0.f).size.x <= maxWidth) {
                        lines.push_back({curStart, segEnd, hasNl});
                        break;
                    }
                    // Find furthest UTF-8 character that fits within maxWidth
                    size_t fitEnd = curStart;
                    size_t lastBreak = std::string::npos;
                    size_t p = curStart;
                    while (p < segEnd) {
                        const size_t next = nextUtf8(text, p);
                        const bool isSpace = (text[p] == ' ' || text[p] == '\t');
                        const float w = fm.measureText(font.id(), text.substr(curStart, next - curStart), fontSize, lineSpacing, 0.f).size.x;
                        if (!isSpace && fitEnd > curStart && w > maxWidth) {
                            break;
                        }
                        fitEnd = next;
                        if (isSpace) lastBreak = next;
                        p = next;
                    }
                    if (fitEnd <= curStart) fitEnd = nextUtf8(text, curStart);
                    const size_t split = (lastBreak != std::string::npos && lastBreak > curStart && lastBreak < segEnd)
                        ? lastBreak : fitEnd;
                    lines.push_back({curStart, split, false});
                    curStart = split;
                }
            }

            if (!hasNl) break;
            lineStart = nl + 1;
        }

        if (lines.empty()) lines.push_back({0, 0, false});
        return lines;
    }

    // Finds the closest UTF-8 byte offset on a visual line to a target horizontal pixel offset.
    inline size_t closestByteOnLine(flecs::entity font, const std::string& text,
                                    const VisualLine& line, const float targetX,
                                    const float fontSize, const float lineSpacing) {
        if (targetX <= 0.f || line.startByte >= line.endByte) return line.startByte;
        const auto& fm = (font.is_valid() ? Core::GetBridge(font.world()) : Core::GetCurrentBridge()).fontMetrics;
        size_t bestByte = line.startByte;
        float bestDist = targetX;
        size_t p = line.startByte;
        while (p < line.endByte) {
            const size_t next = nextUtf8(text, p);
            const float w = fm.measureText(font.id(), text.substr(line.startByte, next - line.startByte), fontSize, lineSpacing, 0.f).size.x;
            const float dist = std::fabs(w - targetX);
            if (dist <= bestDist) {
                bestDist = dist;
                bestByte = next;
            } else {
                break;
            }
            p = next;
        }
        return bestByte;
    }

    inline size_t findVisualLineOfCursor(const std::vector<VisualLine>& lines, const size_t cursor) {
        for (size_t i = 0; i < lines.size(); ++i) {
            if (cursor >= lines[i].startByte && cursor <= lines[i].endByte) {
                // If cursor is on a wrap boundary between line i and line i+1, prefer the start of line i+1 only if not ending with '\n'
                if (cursor == lines[i].endByte && !lines[i].endsWithNewline && i + 1 < lines.size() && lines[i + 1].startByte == cursor) {
                    return i + 1;
                }
                return i;
            }
        }
        return lines.empty() ? 0u : (lines.size() - 1u);
    }

    inline size_t hitTestCaretByte(flecs::entity font, const std::string& text,
                                   const float fontSize, const float lineSpacing, const float maxWidth,
                                   const glm::vec2 localInContent) {
        const auto& fm = (font.is_valid() ? Core::GetBridge(font.world()) : Core::GetCurrentBridge()).fontMetrics;
        const auto m = fm.measureText(font.id(), "Ag", fontSize, lineSpacing, 0.f);
        const float lineH = std::max(fontSize * lineSpacing, m.lineHeight);
        const auto lines = computeVisualLines(font, text, fontSize, lineSpacing, maxWidth);
        const int idx = std::clamp(static_cast<int>(std::floor(localInContent.y / std::max(1.f, lineH))),
                                   0, static_cast<int>(lines.size()) - 1);
        return closestByteOnLine(font, text, lines[static_cast<size_t>(idx)], localInContent.x, fontSize, lineSpacing);
    }

    inline std::string buildEditDisplay(const Component::UIMultiLineTextField& tf) {
        if (!tf.focused && tf.text.empty() && !tf.placeholder.empty()) {
            return tf.placeholder;
        }
        if (!tf.focused) {
            return tf.text.empty() ? std::string(" ") : tf.text;
        }
        const size_t at = std::min(tf.cursor, tf.text.size());
        return tf.text.substr(0, at) + (tf.caretVisible ? "|" : " ") + tf.text.substr(at);
    }

    inline float maxScrollOf(const Component::UIMultiLineTextField& tf, const Component::UIMultiLineTextFieldState& state) {
        return std::max(0.f, state.contentHeight - tf.size.y);
    }

    inline void syncScrollbarGeometry(const Component::UIMultiLineTextField& tf,
                                      Component::UIMultiLineTextFieldState& state) {
        const float maxS = maxScrollOf(tf, state);
        const bool showBar = tf.scrollbar && maxS > 0.5f;
        const float barW = showBar ? tf.scrollbarWidth : 0.f;
        const float x = tf.size.x - tf.scrollbarWidth - 2.f;

        if (state.trackT.is_alive()) {
            if (auto* t = state.trackT.try_get_mut<Component::Transform2D>()) {
                t->position = {x, 4.f};
                t->scale = showBar ? glm::vec2(barW, std::max(0.f, tf.size.y - 8.f)) : glm::vec2(0.f);
            }
        }

        const float trackH = std::max(0.f, tf.size.y - 8.f);
        state.thumbHeight = (showBar && state.contentHeight > 1.f)
            ? std::clamp(trackH * tf.size.y / state.contentHeight, tf.minThumbHeight, trackH)
            : 0.f;
        const float travel = std::max(0.f, trackH - state.thumbHeight);
        const float thumbY = (showBar && maxS > 0.f) ? (4.f + travel * (state.appliedScroll / maxS)) : 4.f;

        if (state.thumbT.is_alive()) {
            if (auto* t = state.thumbT.try_get_mut<Component::Transform2D>()) {
                t->position = {x, thumbY};
            }
        }
        if (state.thumbVisualT.is_alive()) {
            if (auto* t = state.thumbVisualT.try_get_mut<Component::Transform2D>()) {
                t->scale = showBar ? glm::vec2(barW, state.thumbHeight) : glm::vec2(0.f);
            }
        }
        if (state.thumbHit.is_alive()) {
            if (auto* cb = state.thumbHit.try_get_mut<Component::ClickBox2D>()) {
                cb->size = showBar ? glm::vec2(barW + 4.f, state.thumbHeight) : glm::vec2(0.f);
                cb->enabled = tf.enabled && showBar;
            }
        }
    }

    inline void rebuildEntries(flecs::world w, const Component::UIMultiLineTextField& tf,
                               Component::UIMultiLineTextFieldState& state) {
        destroyEntries(state);
        if (!state.content.is_alive()) return;

        const auto* th = UI::Style::tryGetTheme(w);
        const flecs::entity font = UI::Style::resolveFont(w, {});
        const flecs::entity fontPipe = UI::Style::resolveFontPipeline(w, {});
        if (font.id() == 0 || fontPipe.id() == 0) return;

        const float usableW = std::max(40.f, tf.size.x - 2.f * tf.padding.x - (tf.scrollbar ? tf.scrollbarWidth + 8.f : 0.f));

        if (tf.readOnly) {
            float y = 0.f;
            const glm::vec4 defaultText = th ? th->textPrimary : UI::srgb(0.90f, 0.94f, 0.98f, 1.f);
            const glm::vec4 mutedText = th ? th->textMuted : UI::srgb(0.55f, 0.62f, 0.72f, 1.f);
            const glm::vec4 defaultAccent = th ? th->accent : UI::srgb(0.24f, 0.76f, 0.98f, 1.f);

            state.entryEntities.reserve(tf.entries.size() * 3u);
            for (const auto& entry : tf.entries) {
                float x = 0.f;
                float rowH = tf.fontSize * tf.lineSpacing;

                if (!entry.timestamp.empty()) {
                    const auto tm = MeasureText(w, font, entry.timestamp, tf.fontSize - 1.f, 1.0f, 0.f);
                    auto tsT = w.entity().set(flecs::Parent{state.content})
                        .set<Component::Transform2D>({.position = {x, y + 1.f}, .positionZ = 1u})
                        .add<Component::Transform2DGpu>();
                    w.entity().set(flecs::Parent{tsT}).set(Component::Text2D{
                        .text = entry.timestamp, .font = font, .pipeline = fontPipe,
                        .color = mutedText, .size = tf.fontSize - 1.f, .lineSpacing = 1.0f,
                        .align = Lu::TextAlign::Left
                    });
                    state.entryEntities.push_back(tsT);
                    x += tm.size.x + 6.f;
                }

                if (!entry.prefix.empty()) {
                    const auto pm = MeasureText(w, font, entry.prefix, tf.fontSize, 1.0f, 0.f);
                    const glm::vec4 pCol = entry.prefixColor.a > 0.01f ? entry.prefixColor : defaultAccent;
                    auto pT = w.entity().set(flecs::Parent{state.content})
                        .set<Component::Transform2D>({.position = {x, y}, .positionZ = 1u})
                        .add<Component::Transform2DGpu>();
                    w.entity().set(flecs::Parent{pT}).set(Component::Text2D{
                        .text = entry.prefix, .font = font, .pipeline = fontPipe,
                        .color = pCol, .size = tf.fontSize, .lineSpacing = 1.0f,
                        .align = Lu::TextAlign::Left
                    });
                    state.entryEntities.push_back(pT);
                    x += pm.size.x + 6.f;
                }

                const float bodyW = std::max(40.f, usableW - x);
                const auto bm = MeasureText(w, font, entry.text.empty() ? " " : entry.text, tf.fontSize, tf.lineSpacing, bodyW);
                const glm::vec4 bCol = entry.textColor.a > 0.01f ? entry.textColor : defaultText;
                auto bT = w.entity().set(flecs::Parent{state.content})
                    .set<Component::Transform2D>({.position = {x, y}, .positionZ = 1u})
                    .add<Component::Transform2DGpu>();
                w.entity().set(flecs::Parent{bT}).set(Component::Text2D{
                    .text = entry.text.empty() ? " " : entry.text, .font = font, .pipeline = fontPipe,
                    .color = bCol, .size = tf.fontSize, .lineSpacing = tf.lineSpacing,
                    .align = Lu::TextAlign::Left, .maxWidth = bodyW
                });
                state.entryEntities.push_back(bT);

                rowH = std::max(rowH, bm.size.y);
                y += rowH + tf.entrySpacing;
            }
            state.contentHeight = 2.f * tf.padding.y + y;
        } else {
            const std::string disp = buildEditDisplay(tf);
            const bool isPlaceholder = (!tf.focused && tf.text.empty() && !tf.placeholder.empty());
            const glm::vec4 col = isPlaceholder
                ? (th ? th->textMuted : UI::srgb(0.55f, 0.62f, 0.72f, 1.f))
                : (th ? th->textPrimary : UI::srgb(0.90f, 0.94f, 0.98f, 1.f));
            const auto bm = MeasureText(w, font, disp, tf.fontSize, tf.lineSpacing, usableW);

            state.editTextT = w.entity().set(flecs::Parent{state.content})
                .set<Component::Transform2D>({.position = {0.f, 0.f}, .positionZ = 1u})
                .add<Component::Transform2DGpu>();
            state.editTextLeaf = w.entity().set(flecs::Parent{state.editTextT})
                .set(Component::Text2D{
                    .text = disp, .font = font, .pipeline = fontPipe,
                    .color = col, .size = tf.fontSize, .lineSpacing = tf.lineSpacing,
                    .align = Lu::TextAlign::Left, .maxWidth = usableW
                });
            state.appliedEditDisplay = disp;
            state.contentHeight = 2.f * tf.padding.y + bm.size.y + tf.fontSize;
        }

        state.appliedEntriesVersion = tf.entriesVersion;
        syncScrollbarGeometry(tf, state);
    }

    inline void buildParts(flecs::entity e, const Component::UIMultiLineTextField& tf,
                           const Component::Transform2D& tr, Component::UIMultiLineTextFieldState& state) {
        flecs::world w = e.world();
        const auto* th = UI::Style::tryGetTheme(w);
        state.appliedThemeVersion = th ? th->version : 0u;
        state.appliedSize = tf.size;
        state.appliedFocused = tf.focused;

        const flecs::entity quad = UI::Style::resolveMesh(w, {});
        const Component::UISurface surf = th ? (tf.glass ? th->panelGlass : th->panel) : Component::UISurface{};
        const flecs::entity pipe = UI::Style::resolveSurfacePipeline(w, {}, surf.fill.a);
        const flecs::entity glassPipe = UI::Style::resolveSurfacePipeline(w, {}, 0.5f);

        if (tf.showBackground && quad.id() != 0 && pipe.id() != 0) {
            Component::UISurface bg = surf;
            bg.gradient = -0.05f;
            state.backgroundT = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.positionZ = 0u, .scale = tf.size})
                .add<Component::Transform2DGpu>();
            state.backgroundM = w.entity().set(flecs::Parent{state.backgroundT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = pipe, .color = bg.fill,
                    .params = UI::Style::encodeSurfaceParams(bg), .extra = bg.border
                });
        }

        glm::vec2 worldPos = tr.position;
        glm::vec2 worldScale = tr.scale;
        if (const auto* wt = e.try_get<Component::WorldTransform2D>()) {
            worldPos = wt->position;
            worldScale = wt->scale;
        }
        state.appliedClip = Component::Clip2D{worldPos, tf.size * worldScale, Component::Clip2DMode::Intersect};
        state.viewport = w.entity().set(flecs::Parent{e}).set<Component::Clip2D>(state.appliedClip);

        state.content = w.entity().set(flecs::Parent{state.viewport})
            .set<Component::Transform2D>({.position = {tf.padding.x, tf.padding.y - tf.scroll}, .positionZ = 2u})
            .add<Component::Transform2DGpu>();

        state.scrollHit = w.entity().set(flecs::Parent{e})
            .set<Component::ClickBox2D>({
                .size = tf.size, .enabled = tf.enabled,
                .blockPointer = !tf.readOnly,
                .passThroughHover = tf.readOnly,
                .isScrollTarget = true
            });

        // Scrollbar track + thumb (theme-styled)
        if (quad.id() != 0 && (glassPipe.id() != 0 || pipe.id() != 0)) {
            const Component::UISurface trackSurf = th ? th->scrollTrack : Component::UISurface{};
            const Component::UISurface thumbSurf = th ? th->scrollThumb.idle : Component::UISurface{};
            const flecs::entity trackPipe = UI::Style::resolveSurfacePipeline(w, {}, trackSurf.fill.a);
            const flecs::entity thumbPipe = UI::Style::resolveSurfacePipeline(w, {}, thumbSurf.fill.a);

            state.trackT = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {tf.size.x - tf.scrollbarWidth - 2.f, 4.f}, .positionZ = 40u, .scale = {0.f, 0.f}})
                .add<Component::Transform2DGpu>();
            state.trackM = w.entity().set(flecs::Parent{state.trackT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = trackPipe.id() != 0 ? trackPipe : glassPipe,
                    .color = trackSurf.fill, .params = {tf.scrollbarWidth * 0.5f, 0.f, 0.f, 0.f}
                });

            state.thumbT = w.entity().set(flecs::Parent{e})
                .set<Component::Transform2D>({.position = {tf.size.x - tf.scrollbarWidth - 2.f, 4.f}, .positionZ = 41u})
                .add<Component::Transform2DGpu>();
            state.thumbVisualT = w.entity().set(flecs::Parent{state.thumbT})
                .set<Component::Transform2D>({.scale = {0.f, 0.f}})
                .add<Component::Transform2DGpu>();
            state.thumbM = w.entity().set(flecs::Parent{state.thumbVisualT})
                .set(Component::Mesh2D{
                    .mesh = quad, .pipeline = thumbPipe.id() != 0 ? thumbPipe : glassPipe,
                    .color = thumbSurf.fill, .params = {tf.scrollbarWidth * 0.5f, 0.f, 0.f, 0.f}
                });
            state.thumbHit = w.entity().set(flecs::Parent{state.thumbT})
                .set<Component::ClickBox2D>({.position = {-2.f, 0.f}, .size = {0.f, 0.f}, .enabled = false});
        }

        rebuildEntries(w, tf, state);

        if (tf.readOnly && tf.autoScrollToBottom) {
            const float maxS = maxScrollOf(tf, state);
            state.appliedScroll = maxS;
            if (state.content.is_alive()) {
                if (auto* ct = state.content.try_get_mut<Component::Transform2D>()) {
                    ct->position.y = tf.padding.y - maxS;
                }
            }
            syncScrollbarGeometry(tf, state);
        }

        e.set<Component::UIRect>({tf.size});
    }
} // namespace UIMultiLineDetail

struct UIMultiLineTextField {
    explicit UIMultiLineTextField(flecs::world& world) {
        world.component<Component::UIMultiLineTextField>();
        world.component<Component::UIMultiLineTextFieldState>();
        world.component<Component::UIMultiLineTextFieldDirty>();
        world.import<ClickBox2D>();

        world.observer<const Component::UIMultiLineTextField>().with<Component::Transform2D>().filter().event(flecs::OnSet)
            .each([](flecs::entity e, const Component::UIMultiLineTextField&) { e.add<Component::UIMultiLineTextFieldDirty>(); });
        world.observer().with<Component::UIMultiLineTextField>().filter().with<Component::Transform2D>().event(flecs::OnAdd)
            .each([](flecs::entity e) { e.add<Component::UIMultiLineTextFieldDirty>(); });

        world.system<const Component::UIMultiLineTextField, const Component::Transform2D>("Build UIMultiLineTextField")
            .with<Component::UIMultiLineTextFieldDirty>()
            .kind(flecs::PreUpdate)
            .immediate()
            .run([](flecs::iter& it) {
                struct Pending { flecs::entity e; Component::UIMultiLineTextField tf; Component::Transform2D tr; };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto tfs = it.field<const Component::UIMultiLineTextField>(0);
                    auto trs = it.field<const Component::Transform2D>(1);
                    for (size_t i = 0; i < it.count(); ++i) batch.push_back({it.entity(i), tfs[i], trs[i]});
                }
                for (auto& item : batch) {
                    if (!item.e.is_alive()) continue;
                    Component::UIMultiLineTextFieldState state;
                    if (auto* prev = item.e.try_get_mut<Component::UIMultiLineTextFieldState>()) {
                        UIMultiLineDetail::destroyParts(*prev);
                    }
                    UIMultiLineDetail::buildParts(item.e, item.tf, item.tr, state);
                    item.e.set<Component::UIMultiLineTextFieldState>(state);
                    item.e.remove<Component::UIMultiLineTextFieldDirty>();
                }
            });

        world.observer<const Component::Transform2D, const Component::UIMultiLineTextField>().event(flecs::OnRemove)
            .each([](flecs::entity e, const Component::Transform2D&, const Component::UIMultiLineTextField&) {
                if (auto* st = e.try_get_mut<Component::UIMultiLineTextFieldState>()) UIMultiLineDetail::destroyParts(*st);
                e.remove<Component::UIMultiLineTextFieldState>();
                e.remove<Component::UIMultiLineTextFieldDirty>();
            });

        world.system<const Component::WorldTransform2D, Component::UIMultiLineTextField,
                     Component::UIMultiLineTextFieldState, const Component::InputState>("UIMultiLineTextField Update")
            .each([](flecs::iter& it, size_t row,
                     const Component::WorldTransform2D& wt,
                     Component::UIMultiLineTextField& tf,
                     Component::UIMultiLineTextFieldState& state,
                     const Component::InputState& input) {
                flecs::entity e = it.entity(row);
                flecs::world w = e.world();
                const auto* th = UI::Style::tryGetTheme(w);
                auto* uiCtx = w.try_get_mut<Component::UIInputContext>();

                // 1. UIFillParent auto-sizing
                if (const auto* fill = e.try_get<Component::UIFillParent>()) {
                    if (flecs::entity p = e.parent(); p.is_valid()) {
                        if (const auto* pr = p.try_get<Component::UIRect>()) {
                            const glm::vec2 target = glm::max(pr->size - fill->inset * 2.f, glm::vec2(60.f, 40.f));
                            if (target != tf.size) tf.size = target;
                        }
                    }
                }

                // 2. Live resize or theme/entries refresh
                const uint32_t themeVer = th ? th->version : 0u;
                const bool sizeChanged = (tf.size != state.appliedSize);
                const bool entriesChanged = tf.readOnly && (tf.entriesVersion != state.appliedEntriesVersion);
                const bool themeChanged = (themeVer != state.appliedThemeVersion);

                if (sizeChanged) {
                    state.appliedSize = tf.size;
                    if (state.backgroundT.is_alive()) {
                        if (auto* t = state.backgroundT.try_get_mut<Component::Transform2D>()) t->scale = tf.size;
                    }
                    if (state.scrollHit.is_alive()) {
                        if (auto* cb = state.scrollHit.try_get_mut<Component::ClickBox2D>()) cb->size = tf.size;
                    }
                    e.set<Component::UIRect>({tf.size});
                }

                if (entriesChanged || sizeChanged || themeChanged) {
                    const float prevMax = UIMultiLineDetail::maxScrollOf(tf, state);
                    const bool wasNearBottom = (prevMax <= 1.f) || (tf.scroll >= prevMax - 12.f);
                    state.appliedThemeVersion = themeVer;
                    UIMultiLineDetail::rebuildEntries(w, tf, state);
                    if (tf.readOnly && tf.autoScrollToBottom && wasNearBottom) {
                        tf.scroll = UIMultiLineDetail::maxScrollOf(tf, state);
                    }
                }

                // 3. Editable multi-line text input handling (with click-to-caret, Up/Down arrows & caret scroll)
                if (!tf.readOnly && tf.enabled) {
                    const flecs::entity font = UI::Style::resolveFont(w, {});
                    const float usableW = std::max(40.f, tf.size.x - 2.f * tf.padding.x - (tf.scrollbar ? tf.scrollbarWidth + 8.f : 0.f));
                    bool caretMovedByUser = false;

                    if (state.scrollHit.is_alive() && state.scrollHit.has<Component::ClickBox2DClicked>()) {
                        tf.focused = true;
                        tf.selectAllActive = false;
                        if (font.id() != 0) {
                            const glm::vec2 local = glm::vec2(glm::inverse(wt.getMatrix()) *
                                glm::vec4(input.getCursorPosition(), 0.f, 1.f));
                            const glm::vec2 localInContent = local - glm::vec2(tf.padding.x, tf.padding.y - state.appliedScroll);
                            tf.cursor = UIMultiLineDetail::hitTestCaretByte(font, tf.text, tf.fontSize, tf.lineSpacing, usableW, localInContent);
                        } else {
                            tf.cursor = std::min(tf.cursor, tf.text.size());
                        }
                        tf.caretVisible = true;
                        tf.blinkTimer = 0.f;
                        caretMovedByUser = true;
                    } else if (tf.focused && input.wasMouseButtonPressedThisFrame(MouseButton::mouseLeft)) {
                        const bool clickedSelf = (state.scrollHit.is_alive() && state.scrollHit.has<Component::ClickBox2DClicked>()) ||
                                                 (state.thumbHit.is_alive() && state.thumbHit.has<Component::ClickBox2DClicked>());
                        if (!clickedSelf) tf.focused = false;
                    }

                    if (tf.focused) {
                        if (uiCtx) uiCtx->keyboardCapturedByUI = true;
                        tf.cursor = std::min(tf.cursor, tf.text.size());

                        bool mutated = false;
                        const bool ctrl = uiCtx && uiCtx->modifiers.ctrl;

                        if (input.wasKeyPressedThisFrame(KeyCode::keyEsc)) {
                            tf.focused = false;
                        } else {
                            if (ctrl && input.wasKeyPressedThisFrame(KeyCode::keyA)) {
                                tf.selectAllActive = true;
                            } else if (ctrl && input.wasKeyPressedThisFrame(KeyCode::keyC)) {
                                if (GLFWwindow* win = glfwGetCurrentContext()) {
                                    glfwSetClipboardString(win, tf.text.c_str());
                                }
                            } else if (ctrl && input.wasKeyPressedThisFrame(KeyCode::keyV)) {
                                if (GLFWwindow* win = glfwGetCurrentContext()) {
                                    if (const char* clip = glfwGetClipboardString(win)) {
                                        if (tf.selectAllActive) { tf.text.clear(); tf.cursor = 0; tf.selectAllActive = false; }
                                        std::string paste(clip);
                                        paste.erase(std::remove(paste.begin(), paste.end(), '\r'), paste.end());
                                        tf.text.insert(tf.cursor, paste);
                                        tf.cursor += paste.size();
                                        mutated = true;
                                    }
                                }
                            }

                            if (input.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyEnter)) {
                                if (tf.selectAllActive) { tf.text.clear(); tf.cursor = 0; tf.selectAllActive = false; }
                                tf.text.insert(tf.cursor, 1, '\n');
                                ++tf.cursor;
                                mutated = true;
                            }
                            if (input.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyBackspace)) {
                                if (tf.selectAllActive) {
                                    tf.text.clear(); tf.cursor = 0; tf.selectAllActive = false; mutated = true;
                                } else if (tf.cursor > 0) {
                                    const size_t prev = UIMultiLineDetail::prevUtf8(tf.text, tf.cursor);
                                    tf.text.erase(prev, tf.cursor - prev);
                                    tf.cursor = prev;
                                    mutated = true;
                                }
                            }
                            if (input.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyDelete)) {
                                if (tf.selectAllActive) {
                                    tf.text.clear(); tf.cursor = 0; tf.selectAllActive = false; mutated = true;
                                } else if (tf.cursor < tf.text.size()) {
                                    const size_t next = UIMultiLineDetail::nextUtf8(tf.text, tf.cursor);
                                    tf.text.erase(tf.cursor, next - tf.cursor);
                                    mutated = true;
                                }
                            }
                            if (input.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyLeft)) {
                                tf.selectAllActive = false;
                                tf.cursor = UIMultiLineDetail::prevUtf8(tf.text, tf.cursor);
                                tf.caretVisible = true; tf.blinkTimer = 0.f;
                                caretMovedByUser = true;
                            }
                            if (input.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyRight)) {
                                tf.selectAllActive = false;
                                tf.cursor = UIMultiLineDetail::nextUtf8(tf.text, tf.cursor);
                                tf.caretVisible = true; tf.blinkTimer = 0.f;
                                caretMovedByUser = true;
                            }
                            if ((input.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyUp) ||
                                 input.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyDown)) && font.id() != 0) {
                                const bool up = input.wasKeyPressedOrRepeatedThisFrame(KeyCode::keyUp);
                                tf.selectAllActive = false;
                                const auto lines = UIMultiLineDetail::computeVisualLines(font, tf.text, tf.fontSize, tf.lineSpacing, usableW);
                                const size_t curLine = UIMultiLineDetail::findVisualLineOfCursor(lines, tf.cursor);
                                const float curX = MeasureText(w,
                                    font, tf.text.substr(lines[curLine].startByte, tf.cursor - lines[curLine].startByte),
                                    tf.fontSize, tf.lineSpacing, 0.f).size.x;
                                if (up && curLine > 0) {
                                    tf.cursor = UIMultiLineDetail::closestByteOnLine(font, tf.text, lines[curLine - 1], curX, tf.fontSize, tf.lineSpacing);
                                } else if (!up && curLine + 1 < lines.size()) {
                                    tf.cursor = UIMultiLineDetail::closestByteOnLine(font, tf.text, lines[curLine + 1], curX, tf.fontSize, tf.lineSpacing);
                                }
                                tf.caretVisible = true; tf.blinkTimer = 0.f;
                                caretMovedByUser = true;
                            }
                            if (input.wasKeyPressedThisFrame(KeyCode::keyHome)) {
                                tf.selectAllActive = false;
                                size_t nl = tf.text.rfind('\n', tf.cursor > 0 ? tf.cursor - 1 : 0);
                                tf.cursor = (nl == std::string::npos || tf.cursor == 0) ? 0 : (nl + 1);
                                caretMovedByUser = true;
                            }
                            if (input.wasKeyPressedThisFrame(KeyCode::keyEnd)) {
                                tf.selectAllActive = false;
                                size_t nl = tf.text.find('\n', tf.cursor);
                                tf.cursor = (nl == std::string::npos) ? tf.text.size() : nl;
                                caretMovedByUser = true;
                            }

                            if (!input.typedText.empty()) {
                                if (tf.selectAllActive) { tf.text.clear(); tf.cursor = 0; tf.selectAllActive = false; }
                                tf.text.insert(tf.cursor, input.typedText);
                                tf.cursor += input.typedText.size();
                                mutated = true;
                            }
                        }

                        tf.blinkTimer += it.delta_time();
                        if (tf.blinkTimer >= tf.blinkInterval) {
                            tf.blinkTimer = 0.f;
                            tf.caretVisible = !tf.caretVisible;
                        }
                        if (mutated) {
                            tf.caretVisible = true;
                            tf.blinkTimer = 0.f;
                            caretMovedByUser = true;
                            if (tf.onChanged) tf.onChanged(e, tf.text);
                        }

                        // Keep caret line scrolled into view whenever user edits or navigates
                        if (caretMovedByUser && font.id() != 0) {
                            const auto lines = UIMultiLineDetail::computeVisualLines(font, tf.text, tf.fontSize, tf.lineSpacing, usableW);
                            const size_t curLine = UIMultiLineDetail::findVisualLineOfCursor(lines, tf.cursor);
                            const auto m = MeasureText(w, font, "Ag", tf.fontSize, tf.lineSpacing, 0.f);
                            const float lineH = std::max(tf.fontSize * tf.lineSpacing, m.lineHeight);
                            const float caretTop = static_cast<float>(curLine) * lineH;
                            const float caretBot = caretTop + lineH;
                            const float viewH = std::max(lineH, tf.size.y - 2.f * tf.padding.y);
                            if (caretTop < tf.scroll) tf.scroll = caretTop;
                            else if (caretBot > tf.scroll + viewH) tf.scroll = caretBot - viewH;
                        }
                    }

                    const std::string disp = UIMultiLineDetail::buildEditDisplay(tf);
                    if (disp != state.appliedEditDisplay || tf.focused != state.appliedFocused) {
                        state.appliedEditDisplay = disp;
                        state.appliedFocused = tf.focused;
                        if (state.editTextLeaf.is_alive()) {
                            if (const auto* cur = state.editTextLeaf.try_get<Component::Text2D>()) {
                                const bool isPh = (!tf.focused && tf.text.empty() && !tf.placeholder.empty());
                                Component::Text2D nt = *cur;
                                nt.text = disp;
                                nt.color = isPh
                                    ? (th ? th->textMuted : UI::srgb(0.55f, 0.62f, 0.72f, 1.f))
                                    : (th ? th->textPrimary : UI::srgb(0.90f, 0.94f, 0.98f, 1.f));
                                state.editTextLeaf.set<Component::Text2D>(nt);
                                const auto bm = MeasureText(w, nt.font, disp, nt.size, nt.lineSpacing, nt.maxWidth);
                                state.contentHeight = 2.f * tf.padding.y + bm.size.y + tf.fontSize;
                                UIMultiLineDetail::syncScrollbarGeometry(tf, state);
                            }
                        }
                    }
                }

                // 4. Wheel & thumb scroll (respects UIInputContext::topScrollTarget)
                const float maxS = UIMultiLineDetail::maxScrollOf(tf, state);
                float scroll = tf.scroll;
                if (tf.enabled) {
                    const float wheel = input.scroll.deltaScroll.y;
                    if (wheel != 0.f && uiCtx && uiCtx->topScrollTarget == state.scrollHit) {
                        scroll -= wheel * tf.wheelSpeed;
                    }
                    const auto* thit = state.thumbHit.is_alive() ? state.thumbHit.try_get<Component::ClickBox2D>() : nullptr;
                    const float trackH = std::max(0.f, tf.size.y - 8.f);
                    const float travel = std::max(0.f, trackH - state.thumbHeight);
                    state.draggingThumb = thit && thit->pressed;
                    if (state.draggingThumb && travel > 0.f) {
                        const float dy = input.getCursorDeltaPosition().y / std::max(wt.scale.y, 1e-4f);
                        scroll += dy * maxS / travel;
                    }
                }
                scroll = std::clamp(scroll, 0.f, maxS);
                tf.scroll = scroll;

                float visualScroll = scroll;
                if (!state.draggingThumb && tf.scrollSmoothTime > 0.f) {
                    const float dt = std::clamp(it.delta_time(), 0.f, 0.1f);
                    const float alpha = 1.f - std::exp(-dt / tf.scrollSmoothTime);
                    visualScroll = state.appliedScroll + (scroll - state.appliedScroll) * alpha;
                }
                visualScroll = std::clamp(visualScroll, 0.f, maxS);
                if (std::fabs(visualScroll - state.appliedScroll) > 0.05f || (visualScroll == 0.f && state.appliedScroll != 0.f)) {
                    state.appliedScroll = (std::fabs(scroll - visualScroll) < 0.25f) ? scroll : visualScroll;
                    if (state.content.is_alive()) {
                        if (auto* ct = state.content.try_get_mut<Component::Transform2D>()) {
                            ct->position.y = tf.padding.y - state.appliedScroll;
                        }
                    }
                    UIMultiLineDetail::syncScrollbarGeometry(tf, state);
                }

                // 5. Clip2D sync
                const Component::Clip2D clip{wt.position, tf.size * wt.scale, Component::Clip2DMode::Intersect};
                if (state.viewport.is_alive() && (clip.position != state.appliedClip.position || clip.size != state.appliedClip.size)) {
                    state.appliedClip = clip;
                    state.viewport.set<Component::Clip2D>(clip);
                }
            });
    }
};

} // namespace Module
} // namespace Lu
