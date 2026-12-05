#ifndef _NEON_SCALE_CHECK_ANIMATION_TARGET_H_
#define _NEON_SCALE_CHECK_ANIMATION_TARGET_H_

namespace NeonScaleCheck
{
    /// `neon-scale-check animation-target [--verbose]`: the animations' neon
    /// target (`Animation::SetNeonTarget`, step 5 of the multi-rect plan).
    /// CPU only - it needs no GL context.
    ///
    /// Builds a Config of three rects with distinct values and drives
    /// animations through `Animation::Apply`, asserting which rect each one
    /// writes: a preset (`IntensityPulse`) and a `FieldBoundAnimation`
    /// (scalar, segment, arc and preserved-segment bindings) targeted at rect 0,
    /// 1 and 2 each change that rect and no other; a target past the count, a
    /// negative one and an empty group write nothing and do not crash; the
    /// RESTORE end action writes the baseline back into the targeted rect only;
    /// an `AnimationGroup` forwards a set to the children it holds, while
    /// children added later keep their own; and the default target, 0, is the
    /// rect every animation wrote before the target existed. Returns the
    /// process exit code: non-zero on any failed assertion.
    int AnimationTargetCheck(int argc, char **argv);
}

#endif
