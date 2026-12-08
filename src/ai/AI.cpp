#include "AIBlackboard.hpp"
#include "AIComponents.hpp"
#include "AIModule.hpp"

namespace Lu::Core {

// Anchors the lu_ai static library compilation unit and ensures the key registry
// singleton is initialized cleanly.
AIKeyId ensureAIKeyRegistryInitialized() {
    return internAIKey("target");
}

} // namespace Lu::Core
