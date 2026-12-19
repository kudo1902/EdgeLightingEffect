#ifndef _NEON_SCALE_CHECK_CONTEXT_LOSS_H_
#define _NEON_SCALE_CHECK_CONTEXT_LOSS_H_

namespace NeonScaleCheck
{
    /// `neon-scale-check context-loss [--only SCENE] [--verbose]`: a host whose GL
    /// context was lost, or destroyed and recreated, calls
    /// `EdgeLightingEffect::OnContextLost()` with no context current (or a dead
    /// one) and `OnContextRestored()` with the new one current. The frames after
    /// that must be exactly what a FRESH effect, created in the new context with
    /// the same config and clock time, draws.
    ///
    /// Per scene (a layer set and its config) and per way of losing the context:
    ///   - frames of the effect before the loss;
    ///   - OnContextLost with the context still current / already destroyed;
    ///   - optionally a frame (Update, Render both overloads) drawn while lost,
    ///     which must make no GL call;
    ///   - a new context, its names burned past the old context's (so a stale
    ///     number can never be a live name), OnContextRestored;
    ///   - the same again, when the scene loses it twice in a row;
    ///   - then frames of the restored effect against frames of a fresh effect
    ///     (and the neon's shared buffer through a host renderer's tap), byte
    ///     for byte.
    /// Through the whole run gl-tracker.h fails the scene on
    ///   (a) any glDelete* between OnContextLost and OnContextRestored;
    ///   (b) after the restore, a glDelete* of a name the new context never made;
    ///   (c) any GL call at all between OnContextLost and OnContextRestored
    ///       (what that covers is stated in gl-tracker.h).
    /// One scene destroys the effect after OnContextLost and never restores it:
    /// its destructor must make no GL call, and an effect living in the new
    /// context must be untouched by it.
    /// Returns the process exit code: non-zero on any failure.
    int ContextLossCheck(int argc, char **argv);
}

#endif
