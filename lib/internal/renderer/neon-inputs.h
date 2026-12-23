#ifndef _EDGE_LIGHTING_NEON_INPUTS_H_
#define _EDGE_LIGHTING_NEON_INPUTS_H_

#include "renderer/neon-rect-state.h"

namespace EdgeLighting
{
    /// What the neon's passes read of one rect and the CPU builds: the inputs
    /// (LUTs, loop samples, light blocks) and the geometry, over one rect's
    /// state (@ref NeonRectState). @ref NeonInstance decides when each is
    /// rebuilt.
    namespace NeonInputs
    {
        // --- CPU-side inputs: rebuilt on a config change ---------------------
        /// Place @c NeonRectConfig::numSamples points (clamped) evenly by arc
        /// length round the perimeter, from @c t = 0, in scaled rect-local px,
        /// and upload them to @c mLoopSamplesBlock as @c vec4(x, y, 0, 0).
        /// Entries past the count stay 0 and are never read - the gather's
        /// loop stops at the same count - so lowering the count spreads the
        /// samples rather than cutting the walk short. An upload that repeats
        /// the last bytes moves no upload count (@ref NeonRectState::makeGatherKey). Called by
        /// @ref NeonInstance::Initialize, and by
        /// @ref NeonInstance::OnConfigChanged when the geometry, the
        /// resolution scale or the sample count moves.
        void RebuildLoopSamples(NeonRectState &inst, const InstanceConfig &config);

        /// Re-bake the three colour LUTs: the gradient ring (@c mGradientLUT,
        /// from the colour stops, shown through the config's cross-fade overlay,
        /// which snaps when the effect stamped none), the segment atlas (@c mSegmentLUT) and the
        /// arc atlas (@c mArcLUT). Each wrapper self-guards, re-baking only
        /// when what it reads moved, so this is called unconditionally on
        /// every config change; the fields an animation rewrites every frame
        /// (a segment's position, an arc's span) ride the light blocks and
        /// dirty no LUT. See the note at the definition.
        void BakeLUTs(NeonRectState &inst, const InstanceConfig &config);

        /// Show the base ring through its cross-fade (@c config.neon.colorTransition,
        /// stamped by the effect) at @c mClockTime. A pure function of the
        /// config and the clock: nothing here advances by a frame step.
        void ShowGradientRing(NeonRectState &inst, const InstanceConfig &config);

        /// Make the segment + arc UBOs current and bind them. Called before the
        /// emission pre-pass because BOTH passes read them: the pre-pass to
        /// bake the per-sample emission, the main pass for the continuous
        /// filament gate.
        ///
        /// Packs every frame - an unchanged pack uploads nothing - and binds
        /// unconditionally; see the definition.
        void PackLightBlocks(NeonRectState &inst, const InstanceConfig &config);

        /// The pack half of @ref PackLightBlocks, split out so the gate reads
        /// as one branch rather than wrapping forty lines of std140 packing:
        /// @c NeonRectConfig::segmentBoosts into @c mLightBlocks.segment, one
        /// @c vec4(position, invSigma, boost, hasStops) per segment, and
        /// @c NeonRectConfig::arcs into @c mLightBlocks.arc, @c .w the PackArcFlags
        /// bitmask. An upload that repeats the last bytes is skipped and
        /// moves no version (@ref NeonRectState::makeEmissionKey).
        void PackLightBlockData(NeonRectState &inst, const InstanceConfig &config);
    } // namespace NeonInputs
}

#endif
