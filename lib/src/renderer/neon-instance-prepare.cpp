#include "renderer/neon-instance.h"
#include "renderer/neon-batch-cells.h"
#include "renderer/neon-formats.h"
#include "renderer/neon-passes.h"
#include "renderer/neon-rect-block.h"
#include "renderer/neon-tuning.h"
#include "renderer/mesh-upload.h"
#include "neon/neon-geometry.h"
#include "neon/neon-glow-cover-layout.h"
#include "animation/clock.h"
#include "core/format-tier-walk.h"
#include "util/geometry-utils.h"
#include "shaders.h"
#include "util/log-util.h"
#include "util/gl-utils.h"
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
        // Whether the intensity moved since the last frame - the fields' gain
        // (LazyBake). Consumed here, so a frame that changes nothing finds it
        // false: that is the frame a scaled field is baked again exactly.
        const bool intensityMoving = mIntensityMoving;
        mIntensityMoving = false;
        // The hue's phase, the rate integrated over the clock in double
        // (mHuePhase): the only form in which time reaches a neon program
        // (uHuePhase). Advanced in Update already; asked again here for a host
        // that renders without updating.
        const float huePhase = mHuePhase.AdvanceCyclePhase(time, config.neon.hueRotationRate);
        mFrame.huePhase = huePhase;

        // The frame is a pass schedule and nothing else: derive the transform,
        // then one call per pass. Each pass owns its own shader and, where it
        // retargets, its own framebuffer restore. Blend state is owned by the
        // two phase methods.
        //
        // TWO PHASES, in this order: everything that renders OFFSCREEN first
        // (the emission and coverage tables, the gather, pass 1b and the field
        // bakes) - this method - then everything that lands on the caller's
        // framebuffer (the fill, the blit, the edge ring) - Render. The effect
        // runs this phase for every layer before any layer's Render, so the
        // caller's target is drawn in one unbroken run per frame. On a tile-based GPU every switch away
        // from it and back stores its tiles out and loads them in again, and
        // the fill used to go first and force exactly that whenever an
        // offscreen pass followed it. The fill depends on nothing offscreen
        // and only has to land under the glow, so moving it costs nothing.
        // ONE path at every resolution scale, 1.0 included: the glow is
        // shaded into a reduced buffer - full size at 1.0 - blitted back, and
        // the edge ring re-shaded at full resolution. (There used to be a
        // direct path at 1.0 that shaded straight onto the target; no shipped
        // config uses 1.0, and it went with I57.)
        const float scale = GetClampedResolutionScale(config);

        // The rect centre in the caller's framebuffer, full-res px. Viewport y
        // runs down in Config but up in the projection, so the centre is
        // mirrored about the viewport height. The offscreen passes draw
        // through their own region projections (GetBufferRegion,
        // GetRegionProjection) in SCALED space, so the quads, the rect size and
        // the loop samples all agree; the passes on the caller's framebuffer
        // share one full-res transform, built below.
        const float halfRectW = config.geometry.width * 0.5f;
        const float halfRectH = config.geometry.height * 0.5f;
        const glm::vec2 centerFull(config.geometry.position.x + halfRectW,
                                   static_cast<float>(viewportHeight) - config.geometry.position.y - halfRectH);

        // Debug: the fill and nothing else. What lands on
        // screen is the opaque silhouette by itself - which is how the fill's
        // square corner at cornerRadius 0 gets compared against the emission's
        // round one. DebugRenderer honours the same flag, so the overlays do
        // not reappear over a fill-only frame.
        //
        // The one field this renderer reads out of DebugConfig. It lives there
        // because it is a debug control, and it is read HERE because it is a
        // mode of this renderer's pass schedule rather than something another
        // layer can draw - no other renderer can decline to run these passes.
        // Ahead of everything else, so fill-only mode compiles no neon program,
        // uploads no UBO and bakes no table it would never sample.
        if (config.debug.opaqueOnly)
        {
            // No glow this frame, so nothing to share - what the buffer holds
            // is an earlier frame's - and nothing offscreen to draw: Render
            // draws the fill alone.
            mScaled->MarkNotReady();
            return;
        }
        mPlan.active = true;
        mPlan.scale = scale;
        mPlan.huePhase = huePhase;
        mPlan.centerFull = centerFull;
        mPlan.viewport = glm::ivec2(viewportWidth, viewportHeight);

        // The programs the glow draws with, compiled on the first frame -
        // see ensureGlowPrograms. A failure is logged once and the
        // frame degrades to the fill: no glow, nothing stale. The glow
        // coverage table's program and buffer likewise, but only on a ring
        // that reads the table. The gather is its own pass at every scale.
        bool glowReady = mPrograms.EnsureGlowPrograms() &&
                         (glowCoverUnread(config) ||
                          (mPrograms.EnsureGlowCoverProgram() && ensureGlowCoverFillProgram() &&
                           ensureGlowCoverBuffer(!mCurrentConfig.neon.segmentBoosts.empty())));

        // The render target this renderer was handed - framebuffer AND
        // viewport - is @p ctx's, and every pass that retargets puts both back
        // from it (RestoreTarget); nothing here asks GL what is bound. It is
        // the caller's target, not always the window's: an offscreen frame
        // capture (@ref OffscreenCapture) binds a real FBO.
        //
        // The restore is only needed on a frame whose offscreen phase draws
        // anything: one that reuses its offscreen buffers (mOffscreen.cache hit)
        // and bakes no field never leaves the caller's framebuffer.

        // What the offscreen phase has to draw this frame. The light blocks
        // are packed first, because the emission table's staleness reads
        // their upload counts - the pack touches no framebuffer state, so the
        // target is still the caller's at the restore below.
        if (glowReady)
        {
            packLightBlocks(config);
        }
        // Pass 0 only when something it reads has actually moved - see
        // isEmissionTableStale. A still ring therefore costs one FBO bind,
        // eight uniform sets, three texture binds and a draw on the frame its
        // inputs change, and nothing on the frames after.
        const bool emissionStale =
            glowReady && (bypasses(NeonBypass::EMISSION) || isEmissionTableStale(huePhase, config));
        // NeonBypass::GLOW_COVER: every piece, on every frame that reads the
        // table.
        if (glowReady && bypasses(NeonBypass::GLOW_COVER))
        {
            mGlowCover.dirtyArcPieces = GLOW_COVER_ALL_PIECES;
            mGlowCover.dirtySegmentPieces = GLOW_COVER_ALL_PIECES;
        }
        // Pass 0b on a change to its inputs only. It never depends on time,
        // and nothing else writes the buffer. Nor on a ring lit uniformly,
        // which never reads it: the flag stays set, so the first change that
        // breaks the uniformity bakes it.
        const bool glowCoverStale =
            glowReady && (mGlowCover.dirtyArcPieces | mGlowCover.dirtySegmentPieces) != 0 &&
            !glowCoverUnread(config);
        // Passes 1a and 1b not at all when what their buffers already hold is
        // what they would draw - see mOffscreen.cache. Then the frame never
        // leaves the caller's framebuffer, so there is no target to restore
        // either.
        //
        // The reduced buffer's layout is derived first, since a re-laid-out
        // buffer holds nothing the old layout drew. It is the whole viewport
        // (it is the shared buffer) with one rect; with several, the window of
        // that grid the glow quad writes - whole texels of it, so every texel
        // centre is where the whole one has it. Either way the glow quad
        // writes only the window, which is both the field's region and what a
        // write has to clear (SharedBuffer::BeginWrite).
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
        // Pass 1b is held when its own key matches AND the gather would be: the
        // emission table and the coverage table draw before pass 1b's key is
        // read this frame and the gather draws after this decision, so what
        // they would do is predicted rather than named - a table that bakes, or
        // a gather whose key or quad moved, redraws pass 1b too. The gather's
        // own bypass is not asked: a held pass 1b needs no gather, whether or
        // not the gather would skip itself.
        bool reuseOffscreen = false;
        // Whether mKeyScratch.gather holds this frame's gather key already: it
        // is built here only past the two staleness tests, which are the only
        // passes before the gather that move what it names (the emission
        // table's stamp), so the build below it, under the same two, is the
        // same key (I125).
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
        // The shading factored into the hue-invariant field (1f) and its
        // composite (1c), in pass 1b's place where the config allows it, on
        // LazyBake's schedule. A frame that reuses its offscreen buffers has
        // no pass 1b for the field to replace.
        // The fields' schedules are invalidated by what the fields are a
        // function of (makeFieldKey, makeRingFieldKey), not by a config change
        // wide enough to cover it: a frame whose key moved waits a frame for
        // the config to hold before either field is baked again. An intensity move alone changes neither key
        // (the field serves it as a gain, I56), and neither does another
        // layer's change or a field of the config neither reads. Read on every
        // frame that can draw, whether or not a field serves it, so the schedule
        // sees every change when it next decides.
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
        // The edge ring factored the same way (pass 1r bakes its field, pass
        // 2r composites it in pass 2c's place), on a schedule of its own - it
        // serves configs the shading's field does not (a hue that is not
        // rotating) - and on still frames too, since the ring is re-shaded on
        // every frame.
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

        // NeonBypass::FIELD_REBAKE: a field that would be composited from what
        // it already holds is baked again first, at this frame's intensity, so
        // its composite carries gain 1 and `sequence` can hold the reused
        // field to a fresh bake byte for byte (a missing input in a field key
        // is then a stale field the comparison sees). The schedule's other
        // decisions are untouched.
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

    void NeonInstance::Render(const FrameContext &ctx)
    {
        mGL = ctx.glState;
        const int viewportWidth = ctx.viewportSize.x;
        const int viewportHeight = ctx.viewportSize.y;
        const InstanceConfig &config = mCurrentConfig;
        if (!config.neon.enable)
        {
            mFrame.prepared = false;
            return;
        }
        // The offscreen phase for this frame, if nothing ran it - a host that
        // drives the renderer without EdgeLightingEffect, which runs every
        // layer's RenderOffscreen before any layer's Render.
        if (!mFrame.prepared || mFrame.viewport != glm::ivec2(viewportWidth, viewportHeight))
        {
            RenderOffscreen(ctx);
        }
        mFrame.prepared = false;

        // The rect centre in the caller's framebuffer, full-res px, mirrored
        // about the viewport height as the offscreen phase mirrors it.
        const glm::vec2 centerFull(config.geometry.position.x + config.geometry.width * 0.5f,
                                   static_cast<float>(viewportHeight) - config.geometry.position.y -
                                       config.geometry.height * 0.5f);

        // Debug: the fill and nothing else - see RenderOffscreen, which drew
        // nothing for it.
        if (config.debug.opaqueOnly)
        {
            if (config.neon.opaqueMode != OpaqueMode::NONE)
            {
                NeonPasses::ApplyCompositeState(*this);
                NeonPasses::RenderFillPass(*this, ctx, config);
            }
            return;
        }

        // ===== Caller's framebuffer ==========================================
        // Premultiplied-alpha "over": final = src.rgb + dst * (1 - src.a), for
        // every pass from here on, so each composites cleanly over the last.
        // The whole state, under the host's clip (see applyCompositeState).
        NeonPasses::ApplyCompositeState(*this);

        // --- Pass 2a: opaque-mode background fill ---------------------------
        // Full-res on the caller's framebuffer, under the glow: before the
        // blit and the ring.
        if (config.neon.opaqueMode != OpaqueMode::NONE)
        {
            NeonPasses::RenderFillPass(*this, ctx, config);
        }

        if (mFrame.glowReady)
        {
            // --- Pass 2b / 2c: the blit and the edge ring. They cover
            // disjoint areas (setupRingGeometry), so their order between
            // themselves does not matter for the result.
            //
            // ONE full-res transform, built here and handed to both. Their
            // partition holds only if the edges they share land on
            // bit-identical pixel positions, which takes the same vertex
            // floats (setupRingGeometry), the same vertex stage (neon.vert's
            // invariant gl_Position) and the same uMVP. Two copies of one
            // expression gave the same bits too, until someone edited one
            // of them; a single matrix cannot drift. tools/neon-scale-check
            // `partition` tests the result.
            const glm::mat4 fullResMvp =
                glm::ortho(0.0f, static_cast<float>(viewportWidth), 0.0f, static_cast<float>(viewportHeight),
                           -1.0f, 1.0f) *
                glm::translate(glm::mat4(1.0f), glm::vec3(centerFull, 0.0f));
            NeonPasses::RenderBlitPass(*this, fullResMvp, centerFull, mFrame.scaledUV, ctx.viewportOrigin, config, *mScaled.Share(),
                                       mBlitMesh);
            if (mFrame.ringField.use)
            {
                NeonPasses::RenderRingFieldCompositePass(*this, fullResMvp, mFrame.gatherUVFull, mFrame.ringField.gain, ctx.viewportOrigin,
                                                         config);
            }
            else
            {
                NeonPasses::RenderRingPass(*this, fullResMvp, mFrame.gatherUVFull, mFrame.huePhase, ctx.viewportOrigin, config);
            }
        }
    }

    bool NeonInstance::ensureGlowCoverFillProgram()
    {
        // Only for segments that get a table of their own. A fill that will
        // not build is no reason to draw no glow: the segments go back into
        // the main table's bake, for good, and that path needs nothing more.
        if (mGlowCover.segWantedDirect)
        {
            return true;
        }
        if (!mPrograms.EnsureGlowCoverFillProgram())
        {
            mGlowCover.fillUnavailable = true;
            mGlowCover.segWantedDirect = true;
            // The table may exist from an earlier frame (the fill failed on
            // a later one, I130): nothing reads it from here on, so give it
            // back now rather than at the next config change. Offscreen
            // phase only - this is not called from the caller-target run.
            mGlowCover.segBuffer.Release();
        }
        return true;
    }

    bool NeonInstance::ensureFieldPrograms()
    {
        if (!mPrograms.EnsureFieldPrograms())
        {
            mGlowField.schedule.unavailable = true;
            return false;
        }
        return true;
    }

    bool NeonInstance::ensureRingFieldPrograms()
    {
        if (!ensureFieldPrograms())
        {
            mRingField.schedule.unavailable = true;
            return false;
        }
        if (!mPrograms.EnsureRingFieldCompositeProgram())
        {
            mRingField.schedule.unavailable = true;
            return false;
        }
        return true;
    }

    bool NeonInstance::ensureGlowCoverBuffer(bool segments)
    {
        // A live buffer is kept while it can hold this config: this runs every
        // frame a partly lit ring draws. It cannot when segments have appeared
        // on a two-channel table, which has nowhere to put them. The other way
        // round keeps what it has: a four-channel table with no segments reads
        // its .b / .a as zeros like a two-channel one, and dropping back to two
        // would reallocate the table every time a transient segment came and
        // went - so a reallocation for any reason keeps four channels too.
        //
        // Nor when the width the config wants (mGlowCover.wantedWidth,
        // GetGlowCoverWidth) is MORE than it has, or at least two
        // GLOW_COVER_WIDTH_STEPs less. Between the two the wider table stays
        // and is used as it is - more interior columns than needed, which is
        // correct and costs a little more bake - so a resizing rect, or a glow
        // radius that oscillates, does not reallocate it every frame.
        auto widthHolds = [](int wanted, int width)
        { return wanted <= width && wanted > width - 2 * int(GLOW_COVER_WIDTH_STEP); };
        bool fourChannel = segments;
        bool mainHolds = false;
        if (mGlowCover.buffer.IsValid())
        {
            const GLint format = mGlowCover.buffer.GetInternalFormat();
            const bool twoChannel = (format == GL_RG16F || format == GL_RG8);
            mainHolds = (!segments || !twoChannel) && widthHolds(mGlowCover.wantedWidth, mGlowCover.layout.width);
            fourChannel = segments || !twoChannel;
        }
        if (!mainHolds)
        {
            const GlowCoverLayout layout = MakeGlowCoverLayout(mGlowCover.wantedWidth);

            // Over GLOW_COVER_FORMATS (or its RG twin), with a linear filter:
            // the consumer interpolates between neighbouring positions round
            // each piece. Resumed from mGlowCover.format, because this buffer
            // is released with the layer and when it goes unread, and cannot
            // record a refused format in its own attachment. One tier holds
            // for both lists: a row's index is its precision in either.
            const TargetFormat *formats = fourChannel ? GLOW_COVER_FORMATS : GLOW_COVER_FORMATS_RG;
            if (!ResizeInBestFormat(mGlowCover.buffer, formats, std::size(GLOW_COVER_FORMATS), mGlowCover.format,
                                    layout.width, GLOW_COVER_HEIGHT, GL_LINEAR, 1, "glow coverage",
                                    "The halo and bloom coverage will be stored at 8 bits."))
            {
                return false;
            }
            // The layout the bake and every read take from now on - set with
            // the allocation, since its width IS the texture's.
            mGlowCover.layout = layout;
            // Undefined texels until a bake writes them - whatever the flag
            // said about the buffer this one replaces. In the segment table's
            // mode the segment pieces' fill has to run again too, which the
            // segment mask does.
            mGlowCover.dirtyArcPieces = GLOW_COVER_ALL_PIECES;
            mGlowCover.dirtySegmentPieces = GLOW_COVER_ALL_PIECES;
        }

        // The segments: baked into the main table directly, or into a table
        // of their own and copied in. Either way, a change of mode re-bakes
        // every segment piece: the main table's .b / .a hold the other mode's
        // values until then.
        const bool direct = !segments || mGlowCover.segWantedDirect;
        if (direct != mGlowCover.segDirect)
        {
            mGlowCover.segDirect = direct;
            mGlowCover.dirtySegmentPieces = GLOW_COVER_ALL_PIECES;
        }
        if (direct)
        {
            return true;
        }
        if (mGlowCover.segBuffer.IsValid() && widthHolds(mGlowCover.segWantedWidth, mGlowCover.segLayout.width))
        {
            return true;
        }
        // Two channels, a precision tier of its own (I116): a refused RG16F
        // here must not send the main table's next allocation to RGBA8. Should it fail, the
        // segments go back into the main table, which needs nothing more.
        const GlowCoverLayout segLayout = MakeGlowCoverSegmentLayout(mGlowCover.segWantedWidth);
        if (!ResizeInBestFormat(mGlowCover.segBuffer, GLOW_COVER_FORMATS_RG, std::size(GLOW_COVER_FORMATS_RG),
                                mGlowCover.segFormat, segLayout.width, GLOW_COVER_HEIGHT, GL_LINEAR, 1,
                                "segment coverage", "The segments' coverage will be stored at 8 bits."))
        {
            mGlowCover.fillUnavailable = true;
            mGlowCover.segWantedDirect = true;
            mGlowCover.segDirect = true;
            mGlowCover.dirtySegmentPieces = GLOW_COVER_ALL_PIECES;
            return true;
        }
        mGlowCover.segLayout = segLayout;
        mGlowCover.dirtySegmentPieces = GLOW_COVER_ALL_PIECES;
        return true;
    }

    void NeonInstance::rebuildLoopSamples(const InstanceConfig &config)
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
        mLoopSamplesBlock.SetData(&block, sizeof(block));
    }

    void NeonInstance::bakeLUTs(const InstanceConfig &config)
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
        showGradientRing(config);
        mSegmentLUT.Bake(config.neon.segmentBoosts, SEGMENT_LUT_WIDTH, MAX_SEGMENT_BOOSTS);
        mArcLUT.Bake(config.neon.arcs, ARC_LUT_WIDTH, MAX_ARCS);
    }

    void NeonInstance::showGradientRing(const InstanceConfig &config)
    {
        mGradientLUT.Show(config.neon.colorStops, config.neon.blendSpace, config.neon.gradientLutSize,
                          config.neon.colorTransition, mClockTime);
    }

    void NeonInstance::packLightBlocks(const InstanceConfig &config)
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
        packLightBlockData(config);
        NeonPasses::BindLightBlocks(*this);
    }

    void NeonInstance::packLightBlockData(const InstanceConfig &config)
    {
        // Pack the segment vector as vec4(position, invSigma, boost, hasStops)
        // into the std140 SegmentBlock UBO (DALi-compatible pattern - see
        // neon.frag). Empty vector -> uSegmentCount=0 and both shaders skip the
        // whole feature.
        // Read from @p config as it stands: the renderer keeps no copy of the
        // segment list, so there is nothing to refill and nothing to go stale.
        const SegmentBlockData segBlock = PackSegmentBlock(config.neon.segmentBoosts);
        mLightBlocks.segment.SetData(&segBlock, sizeof(segBlock));

        // The arcs, with .w the PackArcFlags bitmask: it picks between the
        // winner arc's own atlas row and the base gradient in the shader's
        // winner-take-all branch, and carries the abut bits.
        const ArcBlockData arcBlock = PackArcBlock(config.neon.arcs, GetPerimeter(config));
        mLightBlocks.arc.SetData(&arcBlock, sizeof(arcBlock));
    }
}
