#pragma once

#include "component/Transform2D.hpp"
#include "component/Clip2D.hpp"
#include "UICore.hpp"
#include <cstdint>
#include <functional>
#include <string>

namespace Lu {
    namespace Component {

        // Single line text field. Same strategy as UIButton / UIScrollList / UIScrollMatrix: put the component on an
        // entity that has a Transform2D (+ Transform2DGpu); the module (Module::UITextInput, src/module/TextInputModule.hpp)
        // builds the children:
        //
        //      textInput (Transform2D, UITextInput)
        //       |- glow        (optional Mesh2D "background background": a larger SDF layer, visible while focused)
        //       |- background  (Mesh2D, the body of the field)
        //       |- hit         (ClickBox2D: a click on it gives the field the keyboard focus)
        //       |- clip        (Clip2D: the text never leaves the field)
        //           `- text    (Transform2D -> Text2D)
        //
        // The text shows a caret character at the cursor position (only while focused):
        //      empty                         "|"
        //      cursor at the end             "mytext|"
        //      cursor after 'm'              "m|ytext"
        // The caret blinks: the "|" is replaced by a space (so the other characters do not move) and back again every
        // `blinkInterval` seconds. Every edit / cursor move makes the caret visible and restarts the blink.
        //
        // Editing keys while focused: typed characters (any keyboard layout, UTF-8), Backspace, Delete, Left, Right,
        // Home, End, Enter (-> onSubmit), Escape (-> loses the focus). A click anywhere else removes the focus.
        //
        // `text`, `cursor` and `focused` are updated by the module every frame without rebuilding the children, so you
        // can read them any time:  entity.get<Component::UITextInput>().text
        // To change the text from code write `text` (and optionally `cursor`) and set the component again, the module
        // rebuilds the children (see UITextInputState::textLeaf for a rebuild-free alternative).
        //
        // Note: the width of the text is not measured on the ECS side. Text that is wider than the field is clipped on
        // the right (use a font pipeline with clipping, e.g. shader/font_clip.*) - use `maxCharacters` to prevent that.
        struct UITextInput {
            flecs::entity mesh;             // unit square for the body
            flecs::entity meshPipeline;
            flecs::entity mesh2;            // unit square for the glow layer ("background background"), optional
            flecs::entity meshPipeline2;
            flecs::entity font;
            flecs::entity fontPipeline;
            flecs::entity texture;
            glm::vec4 uvRect{0.f, 0.f, 1.f, 1.f};

            std::string text;
            size_t cursor{static_cast<size_t>(-1)};   // BYTE offset into `text` (always on a character boundary); -1 = end
            size_t maxCharacters{0};                  // in characters (codepoints), 0 = unlimited

            glm::vec4 color{1.f, 1.f, 1.f, 1.f};          // body color
            glm::vec4 focusedColor{0.f, 0.f, 0.f, 0.f};   // body color while focused, alpha 0 = same as `color`
            glm::vec4 textColor{1.f, 1.f, 1.f, 1.f};
            float fontSize{-1.0f};
            float lineSpacing{0.f};
            glm::vec4 meshParams{0.f, 0.f, 0.f, 0.f};
            glm::vec4 mesh2Param{0.f, 0.f, 0.f, 0.f};
            glm::vec4 mesh2Color{0.f, 0.f, 0.f, 0.f};     // glow color shown while focused (alpha 0 = no glow)
            float glowMargin{12.f};                       // how far the glow layer reaches over the body on each side

            Transform2D textTransform{.position={10.f, 10.f}, .positionZ=2};   // relative to the field
            float clipInset{4.f};                         // the text is clipped to the field rectangle shrunk by this

            glm::vec2 size{240.f, 40.f};
            bool enabled{true};

            float blinkInterval{0.53f};                   // seconds the caret is visible / hidden

            // state, written by the module
            bool focused{false};
            bool caretVisible{true};
            float blinkTimer{0.f};

            std::function<void(flecs::entity, const std::string&)> onChanged{};   // text changed (typing / deleting)
            std::function<void(flecs::entity, const std::string&)> onSubmit{};    // Enter
            std::function<void(flecs::entity)> onFocus{};
            std::function<void(flecs::entity)> onBlur{};

            // Text that is shown by the Text2D for the current state.
            std::string displayText() const {
                const size_t at = std::min(cursor, text.size());
                if (!focused) return text.empty() ? std::string(" ") : text;   // a Text2D is never empty
                return text.substr(0, at) + (caretVisible ? "|" : " ") + text.substr(at);
            }
        };

        // Written by the module (like the children of a UIButton): entities of the built hierarchy.
        struct UITextInputState {
            flecs::entity glowMesh;     // leaf with the glow Mesh2D (invalid without glow layer)
            flecs::entity bodyMesh;     // leaf with the body Mesh2D
            flecs::entity hit;          // ClickBox2D entity
            flecs::entity clip;         // has the Clip2D
            flecs::entity textLeaf;     // leaf with the Text2D
            std::string appliedText;
            bool appliedFocused{false};
            Clip2D appliedClip{};
        };
    }
}
