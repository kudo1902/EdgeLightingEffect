// NeonInstance's offscreen phase: PrepareOffscreen makes every CPU decision of the
// frame (keys, schedules, regions) into mPlan, and RenderOffscreen runs one rect's
// stages in order.

#include "renderer/neon/neon-instance.h"
#include "renderer/neon/neon-inputs.h"
#include "renderer/neon/neon-batch-cells.h"
#include "renderer/neon/neon-formats.h"
#include "renderer/neon/neon-passes.h"
#include "renderer/neon/neon-rect-block.h"
#include "renderer/neon/neon-tuning.h"
#include "renderer/neon/mesh-upload.h"
#include "renderer/neon/neon-geometry.h"
#include "renderer/neon/neon-glow-cover-layout.h"
#include "animation/clock.h"
#include "buffer/format-tier-walk.h"
#include "util/geometry-utils.h"
#include "shaders.h"
#include "util/log-util.h"
#include "gl/gl-utils.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <cstdint>

namespace EdgeLighting
{
    namespace
    {
        using namespace NeonGeometry;
        using namespace NeonDetail;
    }

    // ===== The offscreen phase, one method per stage ===========================
    // Each stage is the rect's own, so NeonRenderer can run a stage on every rect
    // before the next.

    void NeonInstance::RenderOffscreen(const FrameContext &ctx)
    {
        // One rect's frame: the stages in order. NeonRenderer calls the same
        // stages on every rect, one stage at a time, instead.
        PrepareOffscreen(ctx);
        NeonPasses::RenderEmissionStage(*this, ctx);
        NeonPasses::RenderCoverStage(*this, ctx);
        NeonPasses::RenderGatherStage(*this, ctx);
        NeonPasses::RenderShadeStage(*this, ctx);
        NeonPasses::FinishOffscreen(*this, ctx);
    }

    void NeonInstance::PrepareOffscreen(const FrameContext &ctx)
    {
        mGL = ctx.glState;
        mPlan = OffscreenPlan{};
        const int viewportWidth = ctx.viewportSize.x;
        const int viewportHeight = ctx.viewportSize.y;
        const double time = ctx.clockTime;
        const InstanceConfig &config = mCurrentConfig;
        // A new frame. What Render reads of it is filled in at the end, and
        // stays empty - no blit, no ring - on every early return.
        mFrame = FrameState{};
        mFrame.prepared = true;
        mFrame.viewport = glm::ivec2(viewportWidth, viewportHeight);
        if (!config.neon.enable)
        {
            mScaled->MarkNotReady();
            return;
        }
        // Whether the intensity moved since the last frame, for the fields' gain
        // (LazyBake). Consumed here, so the first still frame finds it false and
        // bakes the field again exactly.
        const bool intensityMoving = mIntensityMoving;
        mIntensityMoving = false;
        // The hue's phase (mHuePhase): the only form in which time reaches a neon
        // program. Advanced in Update already; asked again for a host that renders
        // without updating.
        const float huePhase = mHuePhase.AdvanceCyclePhase(time, config.neon.hueRotationRate);
        mFrame.huePhase = huePhase;

        // TWO PHASES: everything that renders OFFSCREEN here (the emission and
        // coverage tables, the gather, pass 1b, the field bakes), then everything
        // that lands on the caller's framebuffer (the fill, the blit, the edge
        // ring) in Render. The effect runs this phase for every layer first, so the
        // caller's target is drawn in one unbroken run per frame: a tile-based GPU
        // stores and reloads its tiles at every switch away from it.
        //
        // ONE path at every resolution scale, 1.0 included.
        const float scale = GetClampedResolutionScale(config);

        // The rect centre in the caller's framebuffer, full-res px. Viewport y runs
        // down in Config but up in the projection, hence the mirror. The offscreen
        // passes draw through region projections in SCALED space; the passes on the
        // caller's framebuffer share one full-res transform.
        const float halfRectW = config.geometry.width * 0.5f;
        const float halfRectH = config.geometry.height * 0.5f;
        const glm::vec2 centerFull(config.geometry.position.x + halfRectW,
                                   static_cast<float>(viewportHeight) - config.geometry.position.y - halfRectH);

        // Debug: the fill and nothing else, to compare its silhouette against the
        // emission's. A mode of this renderer's pass schedule, so it is read here
        // although it lives in DebugConfig. Ahead of everything else, so fill-only
        // mode compiles no glow program and bakes no table.
        if (config.debug.opaqueOnly)
        {
            // No glow this frame, so nothing to share, and nothing offscreen to
            // draw.
            mScaled->MarkNotReady();
            return;
        }
        mPlan.active = true;
        mPlan.scale = scale;
        mPlan.huePhase = huePhase;
        mPlan.centerFull = centerFull;
        mPlan.viewport = glm::ivec2(viewportWidth, viewportHeight);

        // The programs the glow draws with, compiled on the first frame that needs
        // them. A failure is logged once and the frame degrades to the fill. The
        // coverage table's program and buffer only on a ring that reads the table.
        bool glowReady = mPrograms.EnsureGlowPrograms() &&
                         (glowCoverUnread(config) ||
                          (mPrograms.EnsureGlowCoverProgram() && ensureGlowCoverFillProgram() &&
                           ensureGlowCoverBuffer(!mCurrentConfig.neon.segmentBoosts.empty())));

        // Every pass that retargets puts back @p ctx's framebuffer and viewport
        // (RestoreTarget); nothing here asks GL what is bound. A frame that reuses
        // its offscreen buffers never leaves the caller's framebuffer.

        // What the offscreen phase has to draw this frame. The light blocks are
        // packed first, because the emission table's key reads their versions.
        if (glowReady)
        {
            NeonInputs::PackLightBlocks(*this, config);
        }
        // Pass 0 only when something it reads has moved - see isEmissionTableStale.
        const bool emissionStale =
            glowReady && (bypasses(NeonBypass::EMISSION) || isEmissionTableStale(huePhase, config));
        // NeonBypass::GLOW_COVER: every piece, on every frame that reads the
        // table.
        if (glowReady && bypasses(NeonBypass::GLOW_COVER))
        {
            mGlowCover.dirtyArcPieces = GLOW_COVER_ALL_PIECES;
            mGlowCover.dirtySegmentPieces = GLOW_COVER_ALL_PIECES;
        }
        // Pass 0b on a change to its inputs only, and not on a ring lit uniformly,
        // which never reads it: the flag stays set, so the first change that breaks
        // the uniformity bakes it.
        const bool glowCoverStale =
            glowReady && (mGlowCover.dirtyArcPieces | mGlowCover.dirtySegmentPieces) != 0 &&
            !glowCoverUnread(config);
        // The reduced buffer's layout first, since a re-laid-out buffer holds
        // nothing the old layout drew. The whole viewport with one rect (it is the
        // shared buffer); with several, the window of that grid the glow quad
        // writes, in whole texels, so every texel centre stays where it was.
        const BufferRegion scaledRegion = GetViewportRegion(centerFull, viewportWidth, viewportHeight, scale);
        const glm::ivec4 glowWindow = GetSubWindow(scaledRegion, mGlowBounds.outer);
        const BufferRegion fieldRegion = GetWindowRegion(scaledRegion, glowWindow);
        ReducedLayout layout;
        layout.grid = scaledRegion.texels;
        layout.texels = scaledRegion.texels;
        if (mRegionBuffers)
        {
            layout = GetRegionLayout(scaledRegion.texels, glowWindow);
        }
        const glm::ivec2 viewport(viewportWidth, viewportHeight);
        const glm::mat4 scaledProj = GetRegionProjection(scaledRegion, scale);
        // Pass 1b is held when its own key matches AND the gather would be. The
        // emission and coverage tables draw before pass 1b's key is read and the
        // gather after this decision, so what they would do is predicted rather
        // than named. The gather's own bypass is not asked: a held pass 1b needs no
        // gather.
        bool reuseOffscreen = false;
        // Whether mKeyScratch.gather holds this frame's gather key already: built
        // past the two staleness tests, it is the key the gather stage would build
        // again.
        bool gatherKeyBuilt = false;
        if (glowReady && !emissionStale && !glowCoverStale && mGather.buffer.IsValid() &&
            (gatherKeyBuilt = true) &&
            mGather.cache.key.Hit(makeGatherKey(config, viewportWidth, viewportHeight), false) &&
            AnnulusCovers(mGather.cache.bounds, mGatherBounds))
        {
            reuseOffscreen = mOffscreen.cache.Hit(
                makeShadeKey(scaledProj, scale, huePhase, layout, glowWindow,
                             GetRegionUVMap(mGather.cache.region, scale), viewport, config),
                bypasses(NeonBypass::OFFSCREEN));
        }
        // The shading factored into the hue-invariant field (1f) and its composite
        // (1c), in pass 1b's place where the config allows it, on LazyBake's
        // schedule. A frame whose key (makeFieldKey, makeRingFieldKey) moved waits
        // a frame for the config to hold before a field is baked again. Read on
        // every frame that can draw, so the schedule sees every change.
        const RingFieldLayout ringLayout =
            NeonGeometry::ComputeRingFieldLayout(mRingBounds, centerFull, viewportWidth, viewportHeight);
        if (glowReady)
        {
            const PassKey &fieldKey = makeFieldKey(scale, config);
            if (!mGlowField.keys.Hit(fieldKey, false))
            {
                mGlowField.schedule.Invalidate();
            }
            mGlowField.keys.Commit(fieldKey, true);
            if (ringLayout.atlas.x > 0 && ringLayout.atlas.y > 0)
            {
                const PassKey &ringKey = makeRingFieldKey(ringLayout, config);
                if (!mRingField.keys.Hit(ringKey, false))
                {
                    mRingField.schedule.Invalidate();
                }
                mRingField.keys.Commit(ringKey, true);
            }
        }
        LazyBake::Decision field;
        // The first-frame bake is THIS rect's: the programs are shared, so
        // whether they exist says only that another rect built them.
        const bool fieldProgramsBuilt = mFieldProgramsEnsured;
        if (glowReady && !mGlowField.schedule.unavailable && !bypasses(NeonBypass::GLOW_FIELD) &&
            IsFieldEligible(config, mGradientLUT.IsOpaque(), intensityMoving) &&
            FieldFillsRegion(GetAnnulusArea(mGlowBounds), fieldRegion, scale) && ensureFieldPrograms() &&
            (mFieldProgramsEnsured = true) && !reuseOffscreen)
        {
            field = mGlowField.schedule.Decide(viewport, mGradientLUT.GetVersion(), !fieldProgramsBuilt,
                                               config.neon.intensity, intensityMoving);
        }
        // The edge ring factored the same way (pass 1r bakes, pass 2r composites in
        // pass 2c's place), on a schedule of its own, and on still frames too: the
        // ring is re-shaded on every frame.
        LazyBake::Decision ringField;
        if (glowReady && mRingMesh.count > 0 && !mRingField.schedule.unavailable &&
            !bypasses(NeonBypass::RING_FIELD) && IsRingFieldEligible(config, mGradientLUT.IsOpaque()))
        {
            const RingFieldLayout &layout = ringLayout;
            const bool firstFrame = !mRingFieldProgramsEnsured;
            if (layout.atlas.x > 0 && layout.atlas.y > 0 && ensureRingFieldPrograms())
            {
                mRingFieldProgramsEnsured = true;
                ringField = mRingField.schedule.Decide(viewport, mGradientLUT.GetVersion(), firstFrame,
                                                       config.neon.intensity, intensityMoving);
                if (ringField.bake)
                {
                    mRingField.layout = layout;
                }
            }
        }

        // NeonBypass::FIELD_REBAKE: a field about to be composited from what it
        // holds is baked again first, at this frame's intensity, so `sequence` can
        // hold the reused field to a fresh bake byte for byte.
        if (bypasses(NeonBypass::FIELD_REBAKE))
        {
            if (field.use && !field.bake)
            {
                field.bake = true;
                field.gain = 1.0f;
            }
            if (ringField.use && !ringField.bake)
            {
                ringField.bake = true;
                ringField.gain = 1.0f;
                mRingField.layout = ringLayout;
            }
        }

        mPlan.glowReady = glowReady;
        mPlan.enteredGlow = glowReady;
        mPlan.emissionStale = emissionStale;
        mPlan.glowCoverStale = glowCoverStale;
        mPlan.gatherKeyBuilt = gatherKeyBuilt;
        mPlan.reuseOffscreen = reuseOffscreen;
        mPlan.scaledProj = scaledProj;
        mPlan.scaledRegion = scaledRegion;
        mPlan.fieldRegion = fieldRegion;
        mPlan.glowWindow = glowWindow;
        mPlan.layout = layout;
        mPlan.field = field;
        mPlan.ringField = ringField;
    }
}
