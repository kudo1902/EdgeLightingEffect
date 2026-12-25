#include "renderer/neon/neon-passes.h"
#include "renderer/neon/neon-batch-cells.h"
#include "renderer/neon/neon-formats.h"
#include "renderer/neon/neon-rect-block.h"
#include "renderer/neon/neon-tuning.h"
#include "renderer/neon/mesh-upload.h"
#include "renderer/neon/neon-geometry.h"
#include "renderer/neon/neon-glow-cover-layout.h"
#include "util/geometry-utils.h"
#include "gl/gl-utils.h"
#include "util/log-util.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>

namespace EdgeLighting
{
    namespace
    {
        using namespace NeonGeometry;
        using namespace NeonDetail;
    }

    namespace NeonPasses
    {
        void UploadEdgeMaskUniforms(NeonUniforms::EdgeMask &mask, float scale, const InstanceConfig &config)
        {
            const EdgeMaskValues v = GetEdgeMaskValues(scale, config);
            mask.glowSide.Set(v.glowSide);
            mask.glowSideSoftness.Set(v.glowSideSoftness);
            mask.insideCutoff.Set(v.insideCutoff);
            mask.insideCutoffSoftness.Set(v.insideCutoffSoftness);
            mask.outsideCutoff.Set(v.outsideCutoff);
            mask.outsideCutoffSoftness.Set(v.outsideCutoffSoftness);
        }

        void UploadShapeUniforms(NeonUniforms::Shape &shape, const glm::mat4 &mvp, float scale,
                                 const InstanceConfig &config)
        {
            // Every pixel-valued uniform here and in UploadNeonUniforms is
            // multiplied by `scale` (1.0 for the edge ring); the shader converts
            // neon-tuning.h's full-res px constants with uResolutionScale.
            shape.mvp.Set(mvp);
            shape.rectSize.Set(glm::vec2(config.geometry.width * scale,
                                         config.geometry.height * scale));
            shape.cornerRadius.Set(GeometryUtils::GetEffectiveCornerRadius(config.geometry) * scale);
        }

        void UploadNeonUniforms(NeonRectState &inst, NeonUniforms::Shade &u, UniformBuffer &rectBlock,
                                const glm::mat4 &mvp,
                                float scale, float huePhase, const ShadeLimits &limits, bool blitOwnsCut,
                                const InstanceConfig &config)
        {
            const NeonShadeUniforms v = inst.makeShadeUniforms(mvp, scale, huePhase, limits, blitOwnsCut, config);
            u.mvp.Set(v.mvp);
            u.resolutionScale.Set(v.resolutionScale);
            u.blitOwnsCut.Set(v.blitOwnsCut);
            // Every other value is the rect's: one block, one upload, skipped when
            // its bytes are the ones already there.
            const NeonRectBlockData block = PackNeonRect(v);
            rectBlock.SetData(&block, sizeof(block));
            rectBlock.BindBase(RECT_BLOCK_BINDING);

            // The gather no longer reads these (the emission pre-pass does), but
            // the pointwise path still samples them for the colour-stop alpha.
            inst.mGradientLUT.Bind(0);
            u.gradientLUT.Set(0);
            inst.mSegmentLUT.Bind(1);
            u.segmentLUT.Set(1);
            inst.mArcLUT.Bind(2);
            u.arcLUT.Set(2);
            // The glow coverage table, on its own unit. On a ring lit uniformly it
            // may never have been allocated, and the shader then never reads it
            // (IsGlowCoverUnread). The unit still gets a COMPLETE texture, the
            // gradient ring: Apple's driver logs a sampler bound to an unloadable
            // texture whether or not it is read.
            if (inst.mGlowCover.buffer.IsValid())
            {
                inst.mGlowCover.buffer.BindTexture(5);
            }
            else
            {
                inst.mGradientLUT.Bind(5);
            }
            u.glowCover.Set(5);
        }

        void UploadGatherRect(UniformBuffer &rectBlock, float scale, const InstanceConfig &config)
        {
            // The gather reads the rect's size and corner radius, in the same
            // scaled space as every other pass (see makeShadeUniforms).
            NeonShadeUniforms u;
            u.rectSize = glm::vec2(config.geometry.width * scale, config.geometry.height * scale);
            u.cornerRadius = GeometryUtils::GetEffectiveCornerRadius(config.geometry) * scale;
            const NeonRectBlockData block = PackNeonRect(u);
            rectBlock.SetData(&block, sizeof(block));
            rectBlock.BindBase(RECT_BLOCK_BINDING);
        }

        void BindGatherInputs(NeonRectState &inst, NeonUniforms::Gather &u, const InstanceConfig &config)
        {
            // Loop sample positions come from the LoopSamplesBlock UBO (see
            // neon-gather.frag) - raw float32 vec4[N], .xy holds the perimeter point in
            // the same scaled space as the transform.
            inst.mLoopSamplesBlock.BindBase(LOOP_SAMPLES_BLOCK_BINDING);
            u.numSamples.Set(GetClampedNumSamples(config));
            // Emission table from pass 0 on unit 3; the gather texelFetches both
            // of its rows per sample.
            inst.mAtlas.buffer.BindTexture(3);
            u.emission.Set(3);
            u.emissionRow.Set(EMISSION_ROWS_PER_RECT * inst.mIndex);
        }

        void BindGatherBuffer(NeonRectState &inst, NeonUniforms::GatherRead &u, const UVMap &gatherUV)
        {
            // Attachment 1 exists only with segments. Without them the shader never
            // reads uGatherSeg, but the unit still gets a COMPLETE texture,
            // attachment 0 again, for the reason unit 5 has a stand-in above.
            inst.mGather.buffer.BindTexture(3, 0);
            u.gather.Set(3);
            inst.mGather.buffer.BindTexture(4, inst.mGather.buffer.GetAttachmentCount() > 1 ? 1 : 0);
            u.gatherSeg.Set(4);
            u.uvScale.Set(gatherUV.scale);
            u.uvOffset.Set(gatherUV.offset);
        }

        void BindLightBlocks(NeonRectState &inst)
        {
            inst.mLightBlocks.segment.BindBase(SEGMENT_BLOCK_BINDING);
            inst.mLightBlocks.arc.BindBase(ARC_BLOCK_BINDING);
        }
    }
}
