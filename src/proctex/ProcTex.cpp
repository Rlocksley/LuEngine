#include "ProcTex.hpp"

namespace Lu {
namespace ProcTex {

    // Compilation anchor ensuring all ProcTex headers compile cleanly in isolation.
    uint32_t presetCount() {
        return static_cast<uint32_t>(PresetId::Count);
    }

} // namespace ProcTex
} // namespace Lu
