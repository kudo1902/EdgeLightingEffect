#include "renderer/neon/neon-inputs.h"
#include "renderer/neon/neon-passes.h"
#include "renderer/neon/neon-rect-block.h"
#include "renderer/neon/neon-tuning.h"
#include "renderer/neon/neon-geometry.h"
#include "renderer/neon/neon-glow-cover-layout.h"
#include "util/geometry-utils.h"
#include <glm/glm.hpp>

namespace EdgeLighting
{
    namespace
    {
        using namespace NeonGeometry;
        using namespace NeonDetail;

        /// Width of each segment's row in the segment gradient atlas. A segment's
        /// visible span is short and does not wrap, so half the base LUT is enough.
        constexpr int SEGMENT_LUT_WIDTH = 128;

        /// Width of each arc's row in the arc gradient atlas, as SEGMENT_LUT_WIDTH.
        constexpr int ARC_LUT_WIDTH = 128;
    }

    namespace NeonInputs
    {
        void RebuildLoopSamples(NeonRectState &inst, const InstanceConfig &config)
        {
            // Evenly spaced points (by arc length) round the rounded-rect
            // perimeter, for the gather: std140 vec4[N], .xy the position in SCALED
            // px, .zw 0.
            //
            // Only the first `n` entries are written; the shader's loop bound is
            // the same `n`. The spacing is 1/n of the perimeter, so a lower count
            // spreads the samples rather than truncating the walk.
            const float scale = GetClampedResolutionScale(config);
            const int n = GetClampedNumSamples(config);

            LoopSamplesBlockData block = {};
            for (int i = 0; i < n; ++i)
            {
                float t = static_cast<float>(i) / static_cast<float>(n);
                glm::vec2 p = GeometryUtils::GetPointOnRectangle(t, config.geometry) * scale;
                block.samples[i] = glm::vec4(p, 0.0f, 0.0f);
            }
            inst.mLoopSamplesBlock.SetData(&block, sizeof(block));
        }

        void BakeLUTs(NeonRectState &inst, const InstanceConfig &config)
        {
            // All three LUT wrappers re-bake only when the inputs they read have
            // moved, so no dirty flag lives here. The fields an animation rewrites
            // every frame ride the UBOs and never dirty a LUT.
            //
            // A change to the ring's width makes GradientRingLUT SNAP rather than
            // fade: two rings of different length cannot be blended.
            ShowGradientRing(inst, config);
            inst.mSegmentLUT.Bake(config.neon.segmentBoosts, SEGMENT_LUT_WIDTH, MAX_SEGMENT_BOOSTS);
            inst.mArcLUT.Bake(config.neon.arcs, ARC_LUT_WIDTH, MAX_ARCS);
        }

        void ShowGradientRing(NeonRectState &inst, const InstanceConfig &config)
        {
            inst.mGradientLUT.Show(config.neon.colorStops, config.neon.blendSpace, config.neon.gradientLutSize,
                                   config.neon.colorTransition, inst.mClockTime);
        }

        void PackLightBlocks(NeonRectState &inst, const InstanceConfig &config)
        {
            // Packed on EVERY frame, ungated: UniformBuffer::SetData skips an
            // upload whose bytes did not change, where a gate on a list of inputs
            // can miss one. The binding is unconditional too: it is global context
            // state a host can repoint between frames.
            PackLightBlockData(inst, config);
            NeonPasses::BindLightBlocks(inst);
        }

        void PackLightBlockData(NeonRectState &inst, const InstanceConfig &config)
        {
            // The segments as vec4(position, invSigma, boost, hasStops) into the
            // std140 SegmentBlock. An empty vector gives uSegmentCount 0, and both
            // shaders skip the feature.
            const SegmentBlockData segBlock = PackSegmentBlock(config.neon.segmentBoosts);
            inst.mLightBlocks.segment.SetData(&segBlock, sizeof(segBlock));

            // The arcs, with .w the PackArcFlags bitmask: it picks between the
            // winner arc's own atlas row and the base gradient in the shader's
            // winner-take-all branch, and carries the abut bits.
            const ArcBlockData arcBlock = PackArcBlock(config.neon.arcs, GetPerimeter(config));
            inst.mLightBlocks.arc.SetData(&arcBlock, sizeof(arcBlock));
        }
    } // namespace NeonInputs
}
