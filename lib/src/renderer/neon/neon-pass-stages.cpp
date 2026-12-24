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
            // The offscreen buffers cover a REGION of the frame, not the
            // viewport (GetBufferRegion): each pass draws through an ortho
            // onto its region, in pass 1's scaled rect-local space - where
            // every scaled quad lives - and each reader maps its own
            // rect-local px onto the buffer's uv.
            //
            // --- Pass 1a: the gather, at its own coarse scale, into the
            // gather buffer. Unblended: the buffer is data. Read by pass 1b
            // from scaled px and by the ring from full-res px.
            //
            // Not when what it last drew still answers this frame: the same
            // key (makeGatherKey - the table's stamp among them, so pass 0
            // above has had its say) over a quad covering this frame's. Then
            // every reader reads the buffer through the region it was drawn
            // over (mGather.cache). A config change that moves only the glow's
            // reach - an intensity or bloom pulse - moves the quad every frame
            // and no texel of it: the quad settles on the widest one the
            // animation reaches, and the gather stops running.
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
            // Scaled rect-local px -> gather buffer uv, for pass 1b; and the
            // full-res map for the passes on the caller's framebuffer (the ring's
            // onto the gather buffer). Computed either way: they read through it.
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
            // --- Pass 1b: the shading, at the reduced scale, into the
            // reduced buffer, from that gather. Still unblended: the buffer
            // was just cleared and the quad covers each texel once, so
            // premultiplied-over would only add zero, at the price of a
            // destination read per texel. A failed allocation in either
            // pass skips both composites below, so a failed frame degrades
            // to the fill rather than compositing a stale buffer from an
            // earlier frame. Read by the blit, from full-res px.
            //
            // Or, where the field holds - under a rotating hue or a moving
            // intensity, once the config has held for a frame - pass 1c in its
            // place, into the same buffer: the field times this frame's gathered hue, with
            // pass 1f baking the field first on the frame that needs it.
            // The field's region is a window of this buffer's texel grid
            // (GetFieldRegion) holding the whole glow quad, so each composite
            // fragment reads the field texel under it. The buffer itself is
            // the whole viewport (GetViewportRegion): it is the neon's shared
            // buffer, read wherever a reader's pixel falls.
            //
            // The blit reads the buffer through its own region: the grid,
            // or the window of it the buffer holds.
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
                // How pass 1f runs: bake the field over the field's own region - a
                // window of the reduced buffer's grid - through that region's
                // projection at this frame's scale, after the gather it reads.
                // Unblended: the buffer is data. Records how pass 1c finds a
                // fragment's texel: the region's origin and its texels per px,
                // both in the composite's vPos space (scaled px). A failed bake
                // composites nothing: the frame shades directly.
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
                    // Back to the caller's target and viewport, both at once.
                    // Unconditional: the pass may have bound its target before
                    // failing, and leaving the caller on our buffer would silently
                    // redirect every renderer after this one.
                    RestoreTarget(ctx);
                }
            }
            // What the offscreen buffers hold from here on: this frame's passes 1a
            // and 1b, drawn or reused - unless a pass failed, or pass 1b's buffer
            // holds the field's composite rather than the shading. Under a
            // rotating hue nothing is reused anyway; otherwise the composite is
            // there only because the intensity moved (I56) - scaled, or within a
            // level of the shading - and the frame it settles on redraws pass 1b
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
