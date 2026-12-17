#ifndef _NEON_SCALE_CHECK_HOST_STATE_H_
#define _NEON_SCALE_CHECK_HOST_STATE_H_

#include <string>

namespace NeonScaleCheck
{
    /// The host-state cases of `neon-scale-check host` (D4): the effect drawn
    /// under hostile GL fixed-function state (blend, colour mask, culling,
    /// depth, stencil, scissor) against the same effect under GL's defaults;
    /// the host's state read back exactly after the frame; the same with
    /// EdgeLightingEffect::SetRestoreHostState(false), where the frame is
    /// still right and nothing is restored; and a host renderer that changes
    /// state behind the library's cache. Scenes are named `state-<scene>`.
    /// Adds the number of scenes run to @p run and returns how many failed.
    int HostStateCheck(const std::string &only, const std::string &dumpDir, bool verbose, int &run);
}

#endif
