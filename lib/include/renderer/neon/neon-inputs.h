#ifndef _EDGE_LIGHTING_NEON_INPUTS_H_
#define _EDGE_LIGHTING_NEON_INPUTS_H_

#include "renderer/neon/neon-rect-state.h"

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
        /// length round the perimeter, from @c t = 0, in scaled rect-local px, and
        /// upload them to @c mLoopSamplesBlock as @c vec4(x, y, 0, 0). Entries past
        /// the count stay 0 and are never read - the gather's loop stops at the
        /// same count - so lowering the count spreads the samples rather than
        /// cutting the walk short. An upload that repeats the last bytes moves no
        /// upload count (@ref NeonRectState::makeGatherKey). Called by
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

        // --- Geometry: the meshes the passes draw ----------------------------
        /// Build @c mGlowMesh, pass 1b's quad - the rect plus the glow's reach,
        /// in scaled rect-local px, with a hole where the glow cannot reach -
        /// and the margins, corner skips and inner reach the shading fades and
        /// skips against (@c mGlowLimits.quadMargin, @c mRingLimits.quadMargin, @c mGlowLimits.cornerSkip,
        /// @c mRingLimits.cornerSkip, @c mGlowInnerReach), plus @c mGlowBounds.
        void SetupGeometry(NeonRectState &inst, const InstanceConfig &config);

        /// Build @c mFillMesh: the geometry that BOUNDS the opaque
        /// fill, as a rectangular annulus in full-resolution rect-local pixels.
        ///
        /// The fill used to rasterise the whole viewport and let the fragment
        /// shader @c discard everything outside the band. That is the pattern
        /// @ref SetupGeometry exists to avoid ("geometry bounds the far region
        /// instead of a per-fragment discard"), and it cost the same whether
        /// the band was 20 px or the entire screen - measurably, a fixed
        /// full-viewport charge on every frame with @c opaqueMode set.
        ///
        /// Builds nothing (@c mFillMesh count 0) whenever the fill's coverage
        /// is 1 at every pixel - @c ALL by definition, and @c BOTH with both
        /// of the fill's cutoffs (@c NeonRectConfig::opaqueInsideCutoff /
        /// @c opaqueOutsideCutoff) disabled by arithmetic (their default state,
        /// so the common way in). Those modes need no bounding geometry either way:
        /// @ref NeonPasses::RenderFillPass clears for them, and on the rare state
        /// where a clear would not clip like a draw it falls back to the static
        /// fullscreen quad, never to a ring. Both passes ask one shared predicate
        /// so they cannot disagree; see @c FillsWholeViewport.
        void SetupFillGeometry(NeonRectState &inst, const InstanceConfig &config);

        /// Build the two FULL-RES partition meshes, from one set
        /// of box coordinates: @c mRingMesh, a rectangular annulus over
        /// the edge ring (GetRingWidth either side of the edge, clipped to the
        /// band the glow can still be lit in), which pass 2c re-shades at full
        /// resolution; and @c mBlitMesh, which pass 2b composites the
        /// reduced buffer over - the ring's complement, bounded to where the
        /// glow can be non-zero (its lit band and its fade margin), and so
        /// possibly empty.
        ///
        /// The two share their boundary vertices bit for bit, so the rasteriser
        /// gives every pixel to at most one of them - both composite
        /// premultiplied-over, and a pixel drawn by both would composite twice.
        /// It also builds the gather pass's quad (@c mGatherMesh), and records
        /// the ring's and the gather quad's boxes (@c mRingBounds,
        /// @c mGatherBounds). Reads
        /// @c mGlowLimits.quadMargin, so it runs after @ref SetupGeometry.
        void SetupRingGeometry(NeonRectState &inst, const InstanceConfig &config);
    } // namespace NeonInputs
}

#endif
