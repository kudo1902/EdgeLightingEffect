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
        void RenderCoverStage(NeonRectState &inst, const FrameContext &ctx)
        {
            // --- Pass 0b: the glow coverage table, when glowCoverStale says.
            if (inst.mPlan.active && inst.mPlan.glowReady && inst.mPlan.glowCoverStale)
            {
                // The bake reads the arc and segment blocks: rebound, as above.
                BindLightBlocks(inst);
                RenderGlowCoverPass(inst, ctx, inst.mCurrentConfig);
            }
        }

        void RenderGatherStage(NeonRectState &inst, const FrameContext &)
        {
            if (!inst.mPlan.active || !inst.mPlan.glowReady)
            {
                return;
            }
            const InstanceConfig &config = inst.mCurrentConfig;
            const float scale = inst.mPlan.scale;
            const int viewportWidth = inst.mPlan.viewport.x;
            const int viewportHeight = inst.mPlan.viewport.y;
            // The offscreen buffers cover a REGION of the frame (GetBufferRegion):
            // each pass draws through an ortho onto its region, in pass 1's scaled
            // rect-local space, and each reader maps its own rect-local px onto the
            // buffer's uv.
            //
            // --- Pass 1a: the gather, at its own coarse scale. Read by pass 1b from
            // scaled px and by the ring from full-res px.
            //
            // Not when what it last drew still answers this frame: the same key
            // (makeGatherKey) over a quad covering this frame's. Every reader then
            // reads it through the region it was drawn over. So an animation of the
            // glow's reach settles on the widest quad and stops gathering.
            const PassKey &gatherKey =
                (inst.mPlan.gatherKeyBuilt && !inst.mPlan.emissionStale && !inst.mPlan.glowCoverStale)
                    ? inst.mKeyScratch.gather
                    : inst.makeGatherKey(config, viewportWidth, viewportHeight);
            const bool gatherCurrent = inst.mGather.buffer.IsValid() &&
                                       inst.mGather.cache.key.Hit(gatherKey, inst.bypasses(NeonBypass::GATHER)) &&
                                       AnnulusCovers(inst.mGather.cache.bounds, inst.mGatherBounds);
            const BufferRegion gatherRegion =
                gatherCurrent ? inst.mGather.cache.region
                              : GetBufferRegion(inst.mGatherBounds.outer, inst.mPlan.centerFull, viewportWidth,
                                                viewportHeight, GetGatherScale(config, scale));
            // Scaled rect-local px -> gather buffer uv, for pass 1b, and the
            // full-res map for the ring.
            inst.mPlan.gatherUV = GetRegionUVMap(gatherRegion, scale);
            inst.mPlan.gatherUVFull = GetRegionUVMap(gatherRegion, 1.0f);
            if (!inst.mPlan.reuseOffscreen && !gatherCurrent)
            {
                BindLightBlocks(inst);
                inst.mPlan.glowReady =
                    RenderGatherPass(inst, GetRegionProjection(gatherRegion, scale), gatherRegion.texels, scale, config);
                inst.mGather.cache.key.Commit(gatherKey, inst.mPlan.glowReady);
                inst.mGather.cache.bounds = inst.mGatherBounds;
                inst.mGather.cache.region = gatherRegion;
            }
        }

        void RenderShadeStage(NeonRectState &inst, const FrameContext &)
        {
            if (!inst.mPlan.active || !inst.mPlan.glowReady)
            {
                return;
            }
            const InstanceConfig &config = inst.mCurrentConfig;
            const float scale = inst.mPlan.scale;
            // --- Pass 1b: the shading, at the reduced scale, into the reduced buffer,
            // from that gather. Unblended: the buffer was just cleared and the quad
            // covers each texel once. A failed allocation in either pass skips both
            // composites below, so a failed frame degrades to the fill.
            //
            // Or, where the field holds, pass 1c in its place: the field times this
            // frame's gathered hue, with pass 1f baking the field first where
            // needed. The field's region is a window of this buffer's texel grid
            // (GetFieldRegion) holding the whole glow quad.
            //
            // The blit reads the buffer through its own region: the grid, or the
            // window of it the buffer holds.
            const ReducedLayout &layout = inst.mPlan.layout;
            inst.mPlan.scaledUV = GetRegionUVMap(
                inst.mRegionBuffers
                    ? GetWindowRegion(inst.mPlan.scaledRegion,
                                      glm::ivec4(layout.origin, layout.origin + layout.texels))
                    : inst.mPlan.scaledRegion,
                1.0f);
            if (inst.mPlan.reuseOffscreen)
            {
                return;
            }
            // Unblended: each of these passes applies PipelineState::Opaque
            // itself, so none depends on pass 1a having run - it is skipped on a
            // frame its inputs held.
            BindLightBlocks(inst);
            if (inst.mPlan.field.bake)
            {
                // How pass 1f runs: over the field's own region, after the gather
                // it reads. It records how pass 1c finds a fragment's texel: the
                // region's origin and its texels per px, both in the composite's
                // vPos space (scaled px). A failed bake shades the frame directly.
                const BufferRegion &region = inst.mPlan.fieldRegion;
                const bool baked = RenderFieldPass(inst, GetRegionProjection(region, scale), region.texels,
                                                   inst.mPlan.gatherUV, scale, inst.mPlan.huePhase, config);
                inst.mPlan.field.use = inst.mPlan.field.use && baked;
                inst.mGlowField.schedule.OnBaked(baked, config.neon.intensity);
                inst.mGlowField.origin = region.origin * scale;
                inst.mGlowField.texelScale = glm::vec2(region.texels) / (region.size * scale);
            }
            if (inst.mPlan.field.use)
            {
                inst.mPlan.glowReady =
                    RenderFieldCompositePass(inst, inst.mPlan.scaledProj, inst.mPlan.layout, inst.mPlan.glowWindow,
                                             inst.mPlan.gatherUV, inst.mPlan.field.gain, scale, config);
            }
            else
            {
                inst.mPlan.glowReady = RenderShadePass(inst, inst.mPlan.scaledProj, inst.mPlan.layout,
                                                       inst.mPlan.glowWindow, inst.mPlan.gatherUV,
                                                       inst.mPlan.huePhase, config);
            }
        }

        void FinishOffscreen(NeonRectState &inst, const FrameContext &ctx)
        {
            if (!inst.mPlan.active)
            {
                return;
            }
            const InstanceConfig &config = inst.mCurrentConfig;
            if (inst.mPlan.enteredGlow)
            {
                // --- Pass 1r: the edge ring's field, after the gather it reads.
                if (inst.mPlan.ringField.bake && inst.mPlan.glowReady)
                {
                    BindLightBlocks(inst);
                    const bool baked = RenderRingFieldPass(inst, inst.mPlan.gatherUVFull, inst.mPlan.huePhase, config);
                    inst.mRingField.schedule.OnBaked(baked, config.neon.intensity);
                    inst.mPlan.ringField.use = inst.mPlan.ringField.use && baked;
                }

                if (!inst.mPlan.reuseOffscreen || inst.mPlan.field.bake || inst.mPlan.ringField.bake)
                {
                    // Unconditional: the pass may have bound its target before
                    // failing, and the caller's target has to come back either way.
                    RestoreTarget(ctx);
                }
            }
            // What the offscreen buffers hold from here on: this frame's passes 1a
            // and 1b, drawn or reused - unless a pass failed, or pass 1b's buffer
            // holds the field's composite rather than the shading, which is never
            // reused: the frame an intensity animation settles on redraws pass 1b
            // exactly.
            if (!inst.mPlan.reuseOffscreen)
            {
                if (inst.mPlan.glowReady && !inst.mPlan.field.use)
                {
                    const PassKey &shadeKey = inst.makeShadeKey(
                        inst.mPlan.scaledProj, inst.mPlan.scale, inst.mPlan.huePhase, inst.mPlan.layout,
                        inst.mPlan.glowWindow, inst.mPlan.gatherUV, inst.mPlan.viewport, config);
                    inst.mOffscreen.cache.Commit(shadeKey, true);
                }
                else
                {
                    inst.mOffscreen.cache.Invalidate();
                }
            }

            // The shared buffer holds this frame's image now - drawn, or reused,
            // which keeps its version - unless a pass failed. Every frame that has
            // it, read or not; the composites, this layer's blit and any other
            // renderer's, only READ it.
            if (inst.mPlan.glowReady)
            {
                inst.mScaled->MarkReady(inst.mPlan.viewport);
            }
            else
            {
                inst.mScaled->MarkNotReady();
            }

            // What Render needs of this phase.
            inst.mFrame.glowReady = inst.mPlan.glowReady;
            inst.mFrame.linear = inst.mPlan.glowReady && inst.mLinearWanted && inst.mScaled->HoldsSubLevels();
            inst.mFrame.gridUV = GetRegionUVMap(inst.mPlan.scaledRegion, 1.0f);
            inst.mFrame.scaledUV = inst.mPlan.scaledUV;
            inst.mFrame.gatherUVFull = inst.mPlan.gatherUVFull;
            inst.mFrame.ringField = inst.mPlan.ringField;
            inst.mPlan.active = false;
        }
    }
}
