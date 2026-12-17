#ifndef _NEON_SCALE_CHECK_STATE_CALLS_H_
#define _NEON_SCALE_CHECK_STATE_CALLS_H_

namespace NeonScaleCheck
{
    /// `neon-scale-check state-calls`: how many fixed-function state calls
    /// (and state queries) one still frame and one hue frame make, per scene.
    /// Informational; always returns 0.
    int StateCallsCheck(int argc, char **argv);
}

#endif
