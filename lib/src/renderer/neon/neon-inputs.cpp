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

        /// Width of each segment's row in the segment gradient atlas. Half
        /// the base LUT is enough - a segment's visible span is short so
        /// higher resolution wouldn't be visible; segments also don't wrap
        /// (CLAMP on X), so the extra texels would only pad head/tail.
        constexpr int SEGMENT_LUT_WIDTH = 128;

        /// Width of each arc's row in the arc gradient atlas. Same rationale
        /// as SEGMENT_LUT_WIDTH: an arc's LUT is sampled over the perimeter
        /// hue coordinate (shifted by the hue phase) which cycles slowly, so 128 texels
        /// look identical to 256.
        constexpr int ARC_LUT_WIDTH = 128;
    }

    namespace NeonInputs
    {
        void RebuildLoopSamples(NeonRectState &inst, const InstanceConfig &config)
        {
            // Evenly spaced points (by arc length) around the rounded-rect perimeter.
            // Drives the additive halo/spill/colour gather in the fragment shader.
            // Uploaded directly to the std140 UBO: vec4[N] where .xy holds the
            // position in SCALED px - raw float32 through the constant cache, no
            // decode step in the shader. (.zw stays 0 - the shader recovers a
            // fragment's continuous perimeter position geometrically from vPos, so
            // the per-sample phase pairs are no longer needed.)
            //
            // Only the first `n` entries are written; the rest of the block stays
            // (0,0,0,0) and is never read, because the shader's loop bound is the
            // same `n`. The spacing is 1/n of the perimeter, so lowering the count
            // spreads the samples rather than truncating the walk partway round.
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
            // All three LUT wrappers self-guard: each re-bakes only when the inputs
            // it actually reads have moved, so this is called unconditionally and
            // no dirty flag lives at the call site. The live fields an animation
            // rewrites every frame (a segment's position / length / boost, an arc's
            // start / length / intensity) ride the UBOs and never dirty a LUT.
            //
            // The ring width is a runtime knob; a change to it makes GradientRingLUT
            // SNAP rather than fade, since two rings of different length cannot be
            // blended element-wise. The two atlases below keep fixed widths - a
            // segment or arc span is short and does not wrap, so extra texels would
            // only pad head and tail.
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
            // Both the emission pre-pass and the main pass read these, so they are
            // current before either draws.
            //
            // Packed on EVERY frame, ungated: the contents are a pure function of
            // the config, so a frame that changed nothing reproduces the bytes and
            // UniformBuffer::SetData skips the upload (moving no upload count, so
            // nothing downstream re-bakes). The cost is PackArcFlags' 8 x 8 loop
            // and two 144-byte compares; a gate on a list of inputs missed the
            // perimeter once (V28). The binding is unconditional too:
            // glBindBufferBase writes global context state that a host (or a
            // future pass) can repoint between frames, and re-asserting it costs
            // two calls against a whole frame's worth of drawing, so it stays
            // unconditional rather than being inferred from a flag this class
            // owns.
            PackLightBlockData(inst, config);
            NeonPasses::BindLightBlocks(inst);
        }

        void PackLightBlockData(NeonRectState &inst, const InstanceConfig &config)
        {
            // Pack the segment vector as vec4(position, invSigma, boost, hasStops)
            // into the std140 SegmentBlock UBO (DALi-compatible pattern - see
            // neon.frag). Empty vector -> uSegmentCount=0 and both shaders skip the
            // whole feature.
            // Read from @p config as it stands: the renderer keeps no copy of the
            // segment list, so there is nothing to refill and nothing to go stale.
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
