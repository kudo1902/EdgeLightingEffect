// A translation unit with the compile-time threshold raised to WARN, to prove
// a compiled-out LOG_x neither evaluates its arguments nor emits. Kept apart
// because the threshold is a per-TU macro; nothing here is shared with the
// other TUs (the macros expand inline, no function reads the macro).
#ifdef EDGE_LIGHTING_LOG_LEVEL
#undef EDGE_LIGHTING_LOG_LEVEL
#endif
#define EDGE_LIGHTING_LOG_LEVEL 2

#include "util/log-util.h"

namespace EdgeLightingTest
{
    // Runs one LOG_D, LOG_I, LOG_W and LOG_E whose arguments bump a counter;
    // returns how many arguments were evaluated.
    int CountEvaluatedLogArguments()
    {
        int evaluated = 0;
        LOG_D("%d", ++evaluated);
        LOG_I("%d", ++evaluated);
        LOG_W("%d", ++evaluated);
        LOG_E("%d", ++evaluated);
        return evaluated;
    }

    bool DebugAndInfoAreCompiledIn()
    {
        return EDGE_LIGHTING_LOG_COMPILED_IN(EdgeLighting::Util::Level::DEBUG) ||
               EDGE_LIGHTING_LOG_COMPILED_IN(EdgeLighting::Util::Level::INFO);
    }
} // namespace EdgeLightingTest
