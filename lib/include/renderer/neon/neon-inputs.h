#ifndef _EDGE_LIGHTING_NEON_INPUTS_H_
#define _EDGE_LIGHTING_NEON_INPUTS_H_

#include "renderer/neon/neon-rect-state.h"

namespace EdgeLighting
{
    /// What the CPU builds for one rect's passes: the inputs (LUTs, loop samples,
    /// light blocks) and the geometry, into its @ref NeonRectState.
    /// @ref NeonInstance decides when each is rebuilt.
    namespace NeonInputs
    {
        // --- CPU-side inputs: rebuilt on a config change ---------------------
        /// Place @c NeonRectConfig::numSamples points (clamped) evenly by arc length
        /// round the perimeter, in scaled rect-local px, and upload them to
        /// @c mLoopSamplesBlock. Fewer samples spread out; they do not cut the walk
        /// short. For a change to the geometry, the scale or the count.
        void RebuildLoopSamples(NeonRectState &inst, const InstanceConfig &config);

        /// Re-bake the three colour LUTs: the gradient ring, the segment atlas and the
        /// arc atlas. Each guards itself, so this runs on every config change; what an
        /// animation rewrites every frame (a segment's position, an arc's span) rides
        /// the light blocks and dirties none.
        void BakeLUTs(NeonRectState &inst, const InstanceConfig &config);

        /// Show the base ring through its cross-fade at @c mClockTime.
        void ShowGradientRing(NeonRectState &inst, const InstanceConfig &config);

        /// Pack the segment and arc blocks and bind them, every frame: an unchanged
        /// pack uploads nothing. Before the emission pre-pass, which reads them too.
        void PackLightBlocks(NeonRectState &inst, const InstanceConfig &config);

        /// The pack half of @ref PackLightBlocks (NeonGeometry's PackSegmentBlock and
        /// PackArcBlock). An upload of equal bytes moves no version.
        void PackLightBlockData(NeonRectState &inst, const InstanceConfig &config);

        // --- Geometry: the meshes the passes draw ----------------------------
        /// Build @c mGlowMesh, pass 1b's quad - the rect plus the glow's reach, in
        /// scaled rect-local px, with a hole where the glow cannot reach - and what
        /// goes with it: @c mGlowBounds, @c mGlowInnerReach, and the margins and corner
        /// skips of @c mGlowLimits and @c mRingLimits.
        void SetupGeometry(NeonRectState &inst, const InstanceConfig &config);

        /// Build @c mFillMesh, the annulus that bounds the opaque fill, in full-res
        /// rect-local px, so the fill costs its band and not the viewport. Empty when
        /// the fill covers every pixel (@c FillsWholeViewport):
        /// @ref NeonPasses::RenderFillPass clears for those.
        void SetupFillGeometry(NeonRectState &inst, const InstanceConfig &config);

        /// Build the two full-res partition meshes: @c mRingMesh, the edge ring clipped
        /// to the band the glow can be lit in, which pass 2c shades at full resolution;
        /// and @c mBlitMesh, the rest of that band, which pass 2b composites the
        /// reduced buffer over and which may be empty.
        ///
        /// The two share their boundary vertices bit for bit, so no pixel is drawn by
        /// both: both blend premultiplied, and a pixel drawn twice would show. Also
        /// builds the gather's quad (@c mGatherMesh) and records @c mRingBounds and
        /// @c mGatherBounds.
        /// @pre @ref SetupGeometry, whose @c mGlowLimits.quadMargin this reads.
        void SetupRingGeometry(NeonRectState &inst, const InstanceConfig &config);
    } // namespace NeonInputs
}

#endif
