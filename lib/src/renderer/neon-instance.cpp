#include "renderer/neon-instance.h"
#include "renderer/neon-inputs.h"
#include "renderer/neon-batch-cells.h"
#include "renderer/neon-formats.h"
#include "renderer/neon-passes.h"
#include "renderer/neon-rect-block.h"
#include "renderer/neon-tuning.h"
#include "renderer/mesh-upload.h"
#include "renderer/neon/neon-geometry.h"
#include "renderer/neon/neon-glow-cover-layout.h"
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
        // The pure helpers live in neon/neon-geometry.h and
        // neon/neon-glow-cover-layout.h; this file keeps what touches GL.
        using namespace NeonGeometry;

        using namespace NeonDetail;

        /// How long, in seconds of frame time, the glow coverage table may go
        /// unread before Update releases it. Long enough that an arc animation
        /// passing through a full ring once per loop keeps it; short enough
        /// that a ring which has settled uniform gives back its 0.5-1 MB.
        constexpr float GLOW_COVER_RELEASE_SECONDS = 5.0f;

        /// Why the reduced buffer's formats are half float first, RGBA8 second
        /// (the list is ScaledTarget::DefaultFormats, walked by
        /// SharedBuffer::BeginWrite for @c mScaled).
        ///
        /// Half float leads because every pixel the blit draws comes from this
        /// buffer, at every scale (1.0 included), and the output dither (R7,
        /// neonDither) can only break up gradients that reach it unrounded. In
        /// RGBA8 the halo's and bloom's slow tails are already plateaus of one
        /// level, tens of px wide in the dark, before the blit reads them -
        /// bilinear filtering joins the plateaus with ramps one texel long, and
        /// a dither on an exact level does nothing, so the contour rings stay.
        /// RGBA8 follows for drivers that will not render to half float: the
        /// ring is still dithered there, the blit's area bands as before.
        /// Half float is texture-filterable in GLES 3.0 core. Twice the memory:
        /// 1.6 -> 3.2 MB for an 800 x 500 rect at 1080p at 0.5 (752 x 540
        /// texels) - 4.1 MB at 1080p and 0.5 now that the buffer is the whole
        /// viewport.
        constexpr const char *SCALED_CONSEQUENCE =
            "The glow's slow gradients are rounded to 8 bits before the blit dithers them.";

        /// Warn when a host hands over more arcs / segments than the shader
        /// arrays can hold. The excess is dropped silently otherwise: the UBOs
        /// are fixed-size (@c MAX_ARCS / @c MAX_SEGMENT_BOOSTS, shared with the
        /// GLSL array declarations), and everything past the cap never reaches
        /// the GPU. The demo's UI enforces the caps so it never sees this, but
        /// a library host gets no other signal.
        ///
        /// Fires on the TRANSITION into overflow - @p prev at or under the cap,
        /// @p now above it - which is what keeps it to one line per overflow
        /// without a latch to store. The counts are already kept: the arcs and
        /// the segments in @c mCurrentConfig, both read
        /// before @ref NeonInstance::OnConfigChanged overwrites them. Dropping
        /// back under the cap and overflowing again warns again, because the
        /// transition happens again.
        ///
        /// Called from OnConfigChanged rather than per frame, which is also the
        /// only place either count can change.
        inline void WarnOnOverflow(const char *what, size_t prev, size_t now, int cap)
        {
            if (static_cast<int>(now) > cap && static_cast<int>(prev) <= cap)
            {
                LOG_E("NeonRenderer: %zu %s configured but only %d fit - the rest are ignored.",
                      now, what, cap);
            }
        }
    }

    // -------------------------------------------------------------------------
    // -------------------------------------------------------------------------

    NeonInstance::NeonInstance(NeonPrograms &programs, NeonDetail::EmissionAtlas &atlas, int index)
        : NeonRectState(programs, atlas, index,
                        (index == 0 ? std::string("NeonRenderer.Scaled")
                                    : "NeonRenderer.Scaled#" + std::to_string(index)).c_str(),
                        SCALED_CONSEQUENCE)
    {
        mLabel = index == 0 ? "NeonRenderer" : "NeonRenderer#" + std::to_string(index);
        nameObjects();
    }

    std::shared_ptr<SharedBuffer> NeonInstance::MakeSharedBuffer(const std::string &name)
    {
        return std::make_shared<SharedBuffer>(name.c_str(), ScaledTarget::DefaultFormats(), SCALED_CONSEQUENCE);
    }

    void NeonInstance::nameObjects()
    {
        if (mIndex == 0)
        {
            return;
        }
        const std::string suffix = "#" + std::to_string(mIndex);
        auto name = [&suffix](const char *base)
        { return std::string(base) + suffix; };
        mLightBlocks.segment.SetName(name("NeonRenderer.SegmentBlock").c_str());
        mLightBlocks.arc.SetName(name("NeonRenderer.ArcBlock").c_str());
        mLoopSamplesBlock.SetName(name("NeonRenderer.LoopSamplesBlock").c_str());
        mRectBlocks.glow.SetName(name("NeonRenderer.RectBlock.Glow").c_str());
        mRectBlocks.ring.SetName(name("NeonRenderer.RectBlock.Ring").c_str());
        mRectBlocks.gather.SetName(name("NeonRenderer.RectBlock.Gather").c_str());
        mGlowCover.buffer.SetName(name("NeonRenderer.GlowCover").c_str());
        mGlowCover.segBuffer.SetName(name("NeonRenderer.GlowCoverSegments").c_str());
        mGather.buffer.SetName(name("NeonRenderer.Gather").c_str());
        mGlowField.buffer.SetName(name("NeonRenderer.Field").c_str());
        mRingField.buffer.SetName(name("NeonRenderer.RingField").c_str());
        mRingField.box.vertexArray.SetName(name("NeonRenderer.RingFieldBox").c_str());
        mGlowMesh.vertexArray.SetName(name("NeonRenderer.Glow").c_str());
        mFillMesh.vertexArray.SetName(name("NeonRenderer.Fill").c_str());
        mRingMesh.vertexArray.SetName(name("NeonRenderer.Ring").c_str());
        mBlitMesh.vertexArray.SetName(name("NeonRenderer.BlitArea").c_str());
        mBatchRingMesh.vertexArray.SetName(name("NeonRenderer.BatchRing").c_str());
        mBatchTileMesh.vertexArray.SetName(name("NeonRenderer.BatchTile").c_str());
        mBatchPlainMesh.vertexArray.SetName(name("NeonRenderer.BatchPlain").c_str());
        mBatchMixedMesh.vertexArray.SetName(name("NeonRenderer.BatchMixed").c_str());
        mGatherMesh.vertexArray.SetName(name("NeonRenderer.GatherArea").c_str());
    }

    NeonInstance::~NeonInstance()
    {
        // The GL buffer released while the context is still current: a reader
        // holding the buffer finds it not ready from here on, never dangling
        // (the registry and any reader share its ownership). Giving the
        // registry's slot back is NeonRenderer's, which claimed it and does it
        // before its instances are destroyed.
        mScaled->Release();
    }

    bool NeonInstance::Initialize()
    {
        // The emission pre-pass's program and its table - this rect's two rows
        // of the atlas - are NeonRenderer's to build (the program is shared, and
        // a failure of either fails its Initialize). Every other program is
        // built the first time a frame needs it - see NeonPrograms.
        //
        // NOT the glow coverage table, although its size is also a pair of
        // compile-time constants: at 1 MB it is most of what this renderer
        // allocates, and a ring lit uniformly - the default - never reads it.
        // It is allocated on the first frame that bakes it; see
        // ensureGlowCoverBuffer.
        //
        // Vertex FORMAT for the two arrays whose contents are rebuilt at
        // runtime, declared once here rather than on every rebuild.
        //
        // A VAO remembers both the attribute format and the buffer it reads
        // from, and neither ever changes for these two: the layout is a fixed
        // vec2, and the VBO ids are fixed for the life of the renderer
        // (VertexArray is move-only and both are members, never reassigned).
        // So re-declaring it alongside each upload was four redundant GL calls
        // - bind VAO, bind VBO, enable array, attrib pointer - describing state
        // that had not moved. glVertexAttribPointer only records the binding;
        // it does not need the store to exist yet, which is why this can run
        // before the uploads below.
        //
        // @ref setupFullscreenQuad keeps its own paired call: that one uploads
        // exactly once and never returns, so there is nothing to separate.
        mGlowMesh.vertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
        mFillMesh.vertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
        mRingMesh.vertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
        mBlitMesh.vertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
        mBatchRingMesh.vertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
        mBatchTileMesh.vertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
        mBatchPlainMesh.vertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
        mBatchMixedMesh.vertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
        mGatherMesh.vertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
        mRingField.box.vertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);

        NeonInputs::RebuildLoopSamples(*this, mCurrentConfig);
        NeonInputs::SetupGeometry(*this, mCurrentConfig);
        NeonInputs::SetupFillGeometry(*this, mCurrentConfig);
        // After SetupGeometry: the blit's outer frame reads the glow margin it
        // computes.
        NeonInputs::SetupRingGeometry(*this, mCurrentConfig);
        NeonInputs::BakeLUTs(*this, mCurrentConfig);

        mInitialized = true;
        return true;
    }

    void NeonInstance::OnContextLost()
    {
        mTileCache.Invalidate();
        // Every record of a pass drawn, a program built or a table uploaded
        // describes objects that no longer exist. The Framebuffers, LUT
        // textures, UBOs and meshes forgot their names on their own and read as
        // never allocated; this is what only the instance knows.
        mInitialized = false;
        mRebuildOnce = true;
        mFieldProgramsEnsured = false;
        mRingFieldProgramsEnsured = false;
        mIntensityMoving = false;

        mEmission.cache.Invalidate();
        mOffscreen.cache.Invalidate();
        mGather.cache = GatherCache();
        mGlowField.schedule = LazyBake();
        mGlowField.keys.Invalidate();
        mRingField.schedule = LazyBake();
        mRingField.keys.Invalidate();
        mRingField.layout = RingFieldLayout{};
        mFrame = FrameState();

        // The coverage tables: unallocated, so ensureGlowCoverBuffer allocates
        // them (every piece dirty) with the layout it then stores, and the
        // segment table's mode is decided afresh.
        mGlowCover.layout = GlowCoverLayout();
        mGlowCover.split = glm::vec2(0.0f);
        mGlowCover.segLayout = GlowCoverLayout();
        mGlowCover.segSplit = glm::vec2(0.0f);
        mGlowCover.segDirect = true;
        mGlowCover.fillUnavailable = false;
        mGlowCover.unreadSeconds = 0.0f;
        mGlowCover.dirtyArcPieces = GLOW_COVER_ALL_PIECES;
        mGlowCover.dirtySegmentPieces = GLOW_COVER_ALL_PIECES;

        // What the old context refused or fitted says nothing about the new
        // one: the format walks start from the top again, and the coverage
        // table's width hysteresis from its defaults, so the restored renderer
        // allocates what a fresh one does.
        mGlowCover.format = 0;
        mGlowCover.segFormat = 0;
        mGlowCover.wantedWidth = GLOW_COVER_MAX_WIDTH;
        mGlowCover.segWantedWidth = GLOW_COVER_SEG_MIN_WIDTH;
        mGlowCover.segWantedDirect = true;
        mGather.format = 0;

        mScaled.Invalidate();
        mScaled->ForgetFormatTier();
        mScaled->MarkNotReady();
    }

    void NeonInstance::Update(const FrameContext &ctx)
    {
        const float wallDelta = ctx.wallDeltaTime;
        const double time = ctx.clockTime;
        const InstanceConfig &config = mCurrentConfig;
        // The hue's phase, every frame and before anything can return: a rate
        // that moves while the layer is off or the glow skipped still has to
        // be integrated as it moved. RenderOffscreen reads it again for the
        // same time, which moves nothing.
        mHuePhase.AdvanceCyclePhase(time, config.neon.hueRotationRate);

        // A fade frame re-uploads the ring the emission table is baked FROM,
        // without any config change to announce it. Nothing here has to say
        // so: the upload moves the ring's upload count, which is part of the
        // table's key (isEmissionTableStale), and so does anything else that
        // writes it. The fade is the config's overlay evaluated at the CLOCK's
        // time, so it stands still with the clock; a ring that did not move
        // uploads nothing (GradientRingLUT::Show compares bytes).
        mClockTime = time;
        NeonInputs::ShowGradientRing(*this, config);

        // Give the glow coverage table back once nothing has read it for
        // GLOW_COVER_RELEASE_SECONDS: a ring lit uniformly (or a disabled
        // layer, which OnConfigChanged already releases for) never samples it,
        // and I33 kept it allocated through a uniform stretch only because an
        // arc animation passes through one every loop. The delay keeps that
        // case; a ring that has settled frees its 0.5-1 MB. Here and not in
        // Render, which must not delete a framebuffer (Framebuffer::Release).
        // mCurrentConfig is current: the effect refreshes the config, and
        // with it OnConfigChanged, before it forwards Update.
        if (!mGlowCover.buffer.IsValid())
        {
            mGlowCover.unreadSeconds = 0.0f;
        }
        else if (!config.neon.enable || glowCoverUnread(config))
        {
            mGlowCover.unreadSeconds += std::max(wallDelta, 0.0f);
            if (mGlowCover.unreadSeconds >= GLOW_COVER_RELEASE_SECONDS)
            {
                // A fresh allocation sets every piece dirty, so the table that
                // replaces this one is baked whole on the frame it is next read.
                mGlowCover.buffer.Release();
                mGlowCover.segBuffer.Release();
                mGlowCover.unreadSeconds = 0.0f;
            }
        }
        else
        {
            mGlowCover.unreadSeconds = 0.0f;
        }
    }

    // ===== The offscreen phase, one method per stage ===========================
    // The passes below ran in this order inside one function, over locals; the
    // locals are mPlan now. Each stage is the rect's own, so NeonRenderer can
    // run a stage on every rect before the next.

    void NeonInstance::OnConfigChanged(const NeonRectConfig &rect, const Shape &shape, const NeonLayerInputs &layer)
    {
        // The config the passes read, built from this rect's own inputs: the
        // rect, the layer's resolution scale (D2) and enable folded in, ALL
        // read as NONE where it may not run (D8), and the layer's opaqueOnly.
        // Every other field is the default and is never read.
        mNextConfig.geometry = shape.geometry;
        static_cast<NeonRectConfig &>(mNextConfig.neon) = rect;
        mNextConfig.neon.glowSide = shape.glowSide;
        mNextConfig.neon.glowSideSoftness = shape.glowSideSoftness;
        mNextConfig.neon.enable = layer.enable && rect.enable && shape.enable;
        mNextConfig.neon.resolutionScale = layer.resolutionScale;
        mNextConfig.debug.opaqueOnly = layer.opaqueOnly;
        // Read by the offscreen phase, which lays the reduced buffer out from
        // it and compares that layout to the last one drawn - so a change
        // needs no rebuild here, and the early return below may stand.
        mRegionBuffers = layer.regionBuffers;
        const bool demote = rect.opaqueMode == OpaqueMode::ALL && !layer.fillAllAllowed;
        if (demote)
        {
            mNextConfig.neon.opaqueMode = OpaqueMode::NONE;
        }
        if (demote && !mFillAllDemoted)
        {
            LOG_W("%s: OpaqueMode::ALL is honoured only on the backmost enabled rect (it clears the whole "
                  "viewport); drawn as NONE.",
                  mLabel.c_str());
        }
        mFillAllDemoted = demote;

        // Nothing this rect reads moved: another rect's animation, or another
        // layer's, brought us here. The body would find every field equal and
        // do nothing but recompute what is idempotent, so do not run it - but
        // the first call always runs, and so does every call under
        // NeonBypass::REBUILD, which exists to run the rebuilds regardless.
        if (mConfigured && !rebuilding() && mNextConfig.geometry == mCurrentConfig.geometry &&
            mNextConfig.neon == mCurrentConfig.neon && mNextConfig.debug.opaqueOnly == mCurrentConfig.debug.opaqueOnly)
        {
            return;
        }
        mConfigured = true;
        applyConfig(mNextConfig);
        mRebuildOnce = false;
    }

    void NeonInstance::applyConfig(const InstanceConfig &config)
    {
        // Nothing is invalidated here: pass 1b's reuse (mOffscreen) and the
        // fields' schedules read what they are functions of when they next
        // decide (RenderOffscreen), so this call - which comes whenever the
        // COMPOSITED config changed, another layer's fields included, and for
        // an animation of one every frame - clears nothing it does not move.
        // Accumulated until the next Render consumes it: this call can come
        // more than once between two frames.
        mIntensityMoving = mIntensityMoving || config.neon.intensity != mCurrentConfig.neon.intensity;

        // Snapshot dirtiness before we overwrite mCurrentConfig. Each rebuild
        // is gated on the exact set of fields it reads (see the corresponding
        // methods below) - dragging a slider like `bloomStrength` used to
        // re-upload the whole LUT and loop-samples UBO every frame; now only
        // the geometry quad refreshes.
        //
        // resolutionScale and numSamples join geometry on the sample walk:
        // the samples are stored pre-scaled, and only the first numSamples of
        // them are filled. Both therefore reach the quad as well, through
        // samplesDirty.
        //
        // NeonBypass::REBUILD sets every one of these gates, below too.
        const bool rebuildAll = rebuilding();
        const bool samplesDirty = rebuildAll || config.geometry != mCurrentConfig.geometry ||
                                  config.neon.resolutionScale != mCurrentConfig.neon.resolutionScale ||
                                  config.neon.numSamples != mCurrentConfig.neon.numSamples;
        const bool geometryDirty = samplesDirty ||
                                   config.neon.glowRadius != mCurrentConfig.neon.glowRadius ||
                                   config.neon.bloomStrength != mCurrentConfig.neon.bloomStrength ||
                                   config.neon.intensity != mCurrentConfig.neon.intensity ||
                                   // lineWidth feeds SetupGeometry's filament-reach floor, which is
                                   // what sizes the quad whenever glowRadius is small. Miss it and a
                                   // widened filament keeps the old, tighter margin and gets clipped
                                   // on the OUTSIDE only (the quad bounds the exterior; the interior
                                   // is always covered) - the "outer glow dropped at glowRadius 0"
                                   // report. Only bites at small glowRadius, because above
                                   // lineWidth / 10.4 the glow term wins the max() anyway.
                                   config.neon.lineWidth != mCurrentConfig.neon.lineWidth ||
                                   // filamentFalloff sets how many sigmas the filament
                                   // reaches, so it sizes the quad too (see SetupGeometry).
                                   config.neon.filamentFalloff != mCurrentConfig.neon.filamentFalloff ||
                                   config.neon.outsideCutoff != mCurrentConfig.neon.outsideCutoff ||
                                   // glowSide and insideCutoff BOUND THE QUAD NOW. They did not
                                   // when this gate was written - the quad was rect + glow reach
                                   // whatever the glow did with its own interior, so both of these
                                   // moved only the shader's discards. @ref NeonInputs::SetupGeometry
                                   // now caps the margin under GlowSide::INSIDE and cuts a hole for the
                                   // other two, so a change to either has to rebuild it.
                                   //
                                   // Missing them does not under-draw, it draws the PREVIOUS
                                   // config's bound: switching BOTH + insideCutoff 8 to INSIDE with
                                   // no cutoff kept the ring built for the first and rendered the
                                   // second through it, holing out 48131 px of lit interior and
                                   // leaving a 12 px frame of glow round the inside of the edge.
                                   // The same shape of mistake as adding a field to a Config struct
                                   // and not to its operator== - see AGENTS.md.
                                   config.neon.glowSide != mCurrentConfig.neon.glowSide ||
                                   config.neon.insideCutoff != mCurrentConfig.neon.insideCutoff;
        // The fill ring is bounded by the FILL's own cutoff pair (sizes and
        // feathers), not by the glow reach, so it gets its own gate rather
        // than riding on geometryDirty: opaqueMode and the fill cutoffs move
        // the ring but not the glow quad, and glowRadius / bloomStrength / the
        // glow cutoffs move the glow quad but not the ring. Only the geometry
        // moves both.
        const bool fillDirty = rebuildAll || config.geometry != mCurrentConfig.geometry ||
                               config.neon.opaqueMode != mCurrentConfig.neon.opaqueMode ||
                               config.neon.opaqueInsideCutoff != mCurrentConfig.neon.opaqueInsideCutoff ||
                               config.neon.opaqueOutsideCutoff != mCurrentConfig.neon.opaqueOutsideCutoff;
        // The segment list is read straight from the config (the renderer keeps
        // no copy of it), so this flag only gates the glow coverage table's
        // dirty-piece mask below.
        const bool segmentsDirty = rebuildAll || config.neon.segmentBoosts != mCurrentConfig.neon.segmentBoosts;
        const bool arcsDirty = rebuildAll || config.neon.arcs != mCurrentConfig.neon.arcs;
        // The glow coverage table's inputs, exactly: the two light blocks
        // and
        // what RenderGlowCoverPass reads off the config - the perimeter, the
        // drawn corner radius and the straights, all from width, height and
        // cornerRadius; the winding; and the glow radius. Not the rect's
        // POSITION: the table is in perimeter units, so a moving rect bakes
        // nothing. Add a uniform to that pass and it belongs here.
        //
        // The config-side half moves every piece of the table; the light
        // blocks move only the pieces a changed light reaches, worked out
        // below once the segment lists are compared
        // (GetGlowCoverDirtyArcPieces, GetGlowCoverDirtySegmentPieces).
        const bool glowCoverShapeDirty = rebuildAll || config.geometry.width != mCurrentConfig.geometry.width ||
                                         config.geometry.height != mCurrentConfig.geometry.height ||
                                         config.geometry.cornerRadius != mCurrentConfig.geometry.cornerRadius ||
                                         config.geometry.winding != mCurrentConfig.geometry.winding ||
                                         config.neon.glowRadius != mCurrentConfig.neon.glowRadius;
        // Overflow warnings, before mCurrentConfig is overwritten below: the
        // previous counts are still in it, which is what lets these fire once
        // per overflow without a latch of their own.
        //
        // Both count what the HOST ASKED FOR, not what survives: every
        // consumer of the segment list clamps to MAX_SEGMENT_BOOSTS itself, so
        // the list is never truncated in a copy where its length could be
        // measured.
        WarnOnOverflow("arcs", mCurrentConfig.neon.arcs.size(), config.neon.arcs.size(),
                       int(MAX_ARCS));
        WarnOnOverflow("segments", mCurrentConfig.neon.segmentBoosts.size(),
                       config.neon.segmentBoosts.size(), int(MAX_SEGMENT_BOOSTS));

        // The segment block as the glow coverage table last saw it: packed
        // from the previous config's list, before mCurrentConfig is replaced.
        const SegmentBlockData oldSegmentBlock = PackSegmentBlock(mCurrentConfig.neon.segmentBoosts);

        // The quad's interior hole is sized for the brightest emission the
        // glow can carry (GetGlowInnerReach), which moves with the arcs'
        // intensities and the segments' boosts - inputs geometryDirty does not
        // otherwise have. Gated on that one number, after the refill above,
        // rather than on the two lists: a segment travelling round the ring
        // changes its list every frame and the number never. Miss it and a
        // boost raised under a hole cut for a dimmer glow clips its halo.
        const bool emissionDirty = rebuildAll || GetGlowEmissionBound(config, config.neon.segmentBoosts) != mGlowEmission;

        // The emission table needs nothing from here. It is keyed on what its
        // pass binds - two uniforms by value, three LUTs and two light blocks
        // by upload count (isEmissionTableStale) - so a change that moves one
        // of those re-bakes it through that count, and a change that moves
        // none (intensity, bloom, the glow, the rect) re-bakes nothing.
        //
        // The glow coverage table is gated here instead, on the narrow,
        // visible set of inputs above. Gated wide, it re-ran every frame under
        // any animation at all - intensity, colour, or a field of another
        // layer entirely - for a table none of those move. And per PIECE: a
        // light that moved re-bakes only the pieces its old and new supports
        // reach, so a segment travelling along one straight re-bakes that
        // straight's band, not the whole table. Accumulated, because OnConfigChanged can
        // run more than once between frames.
        //
        // And per light TYPE: the arcs' channels and the segments' are dirtied
        // separately, so arcs animating over still segments never re-integrate
        // the segments' bells (see GlowCoverTable::dirtyArcPieces).
        if (glowCoverShapeDirty)
        {
            mGlowCover.dirtyArcPieces = GLOW_COVER_ALL_PIECES;
            mGlowCover.dirtySegmentPieces = GLOW_COVER_ALL_PIECES;
        }
        else
        {
            if (arcsDirty)
            {
                mGlowCover.dirtyArcPieces |= GetGlowCoverDirtyArcPieces(PackArcBlock(mCurrentConfig.neon.arcs, GetPerimeter(mCurrentConfig)),
                                                                        PackArcBlock(config.neon.arcs, GetPerimeter(config)), config);
            }
            if (segmentsDirty)
            {
                mGlowCover.dirtySegmentPieces |=
                    GetGlowCoverDirtySegmentPieces(oldSegmentBlock, PackSegmentBlock(config.neon.segmentBoosts), config);
            }
        }
        // The width the table wants for this config, applied by
        // ensureGlowCoverBuffer on the next frame that reads it (GL calls are
        // Render's). Every input is in glowCoverShapeDirty, so a new width
        // only ever comes with every piece already dirty; it is computed
        // whatever that says anyway, since a host whose first config matches
        // the defaults it is compared against never sets that flag.
        mGlowCover.wantedWidth = GetGlowCoverWidth(config);
        // And the segments': a table of their own at the width their
        // narrowest bell wants, or none - no segments, or segments so short
        // their table would be nearly the main one's width, where the copy
        // saves nothing. With a margin on the way back out, so a segment
        // whose length swings round the threshold does not flip the mode
        // (each flip re-bakes every segment piece) every frame.
        mGlowCover.segWantedWidth =
            GetGlowCoverSegmentWidth(PackSegmentBlock(config.neon.segmentBoosts), config, mGlowCover.wantedWidth);
        const float directShare = static_cast<float>(GLOW_COVER_SEG_DIRECT_SHARE) * (mGlowCover.segDirect ? 1.0f : 1.2f);
        mGlowCover.segWantedDirect = mGlowCover.fillUnavailable || config.neon.segmentBoosts.empty() ||
                                     float(mGlowCover.segWantedWidth) >= directShare * float(mGlowCover.wantedWidth);
        // The light blocks have no gate here: PackLightBlocks packs them on
        // every frame and UniformBuffer::SetData skips an upload whose bytes
        // match the last one. They used to be gated on segmentsDirty ||
        // arcsDirty, which missed the perimeter - PackArcFlags turns the
        // feathers' px into perimeter fractions - so a resized rect kept the
        // old abutment flags, up to 3 levels off until the arcs next changed
        // (V28). A gate on a hand-written input list is what can go stale; the
        // byte compare cannot.

        mCurrentConfig = config;

        // Give the reduced buffer back the moment the layer is switched off.
        // With the glow coverage table below it is one of the only allocations in this
        // renderer that are not a handful of KB: at 1920x1080 and scale 0.5
        // the reduced buffer is 2.1 MB of colour attachment, and nothing else
        // here freed it, so a host that enabled the neon at a reduced scale
        // during setup and then turned it off held that for the life of the
        // effect. Everything else the renderer owns - the three atlases, the
        // emission table, the UBOs, the quads - is fixed-size and small enough
        // that reclaiming it would cost more in reallocation than it saves.
        //
        // Cheap to get wrong in only one direction, and this is the safe one:
        // @ref RenderShadePass re-Resizes before it binds, so a release of a
        // buffer that turns out to be wanted again costs one allocation on the
        // next drawn frame and nothing else. Resize's own early-out then keeps
        // it allocated for as long as the size and format hold.
        //
        // Here rather than in Render because Render must not be the thing that
        // deletes a framebuffer - see Framebuffer::Release on why the deletion
        // wants to be outside a pass. This runs between frames, from SetConfig
        // or the effect's active-config refresh.
        //
        // BEFORE the shader-validity return below, which guards REBUILDS: a
        // release is not one, and this path is also reachable pre-Initialize
        // (AddRenderer calls OnConfigChanged), where Release no-ops on the
        // buffer it finds unallocated.
        if (!config.neon.enable)
        {
            // The shared buffer: a reader finds it not ready from here on.
            mScaled->Release();
        }
        // The glow coverage table, 1 MB at RGBA16F, is given back only when the
        // layer is switched off - not when the ring turns uniform and stops
        // reading it, which an arc animation reaching length 1 does once per
        // loop, and which would then reallocate it on the way back. Released
        // or never allocated, ensureGlowCoverBuffer reallocates it, and marks
        // it for a bake, on the next frame that reads it. The gather buffer
        // likewise: every frame gathers into it at every scale, so only a
        // disabled layer has no use for it.
        if (!config.neon.enable)
        {
            mGlowCover.buffer.Release();
            mGather.buffer.Release();
        }
        // The segment table goes with the main one, and whenever the segments
        // are baked into the main table directly. Here, as the main table's
        // release is, because Render must not delete a framebuffer; a table
        // released and wanted again is reallocated (and baked whole) by
        // ensureGlowCoverBuffer.
        if (!config.neon.enable || mGlowCover.segWantedDirect)
        {
            mGlowCover.segBuffer.Release();
        }

        // Rebuilds need the GL objects Initialize creates. The neon.frag
        // programs are no gate any more - they are built on first draw, so a
        // valid program no longer means "initialised".
        if (!mInitialized)
        {
            return;
        }

        if (samplesDirty)
        {
            NeonInputs::RebuildLoopSamples(*this, config);
        }

        if (geometryDirty || emissionDirty)
        {
            NeonInputs::SetupGeometry(*this, config);
            // The blit / ring partition, after SetupGeometry because the blit's
            // outer frame reads the glow margin it computes. Gated on the same
            // set: the ring is sized by the filament and the scale and clipped
            // by glowSide and the cutoffs, and the blit is bounded by the glow
            // margin too - all of them in geometryDirty already.
            NeonInputs::SetupRingGeometry(*this, config);
        }

        if (fillDirty)
        {
            NeonInputs::SetupFillGeometry(*this, config);
        }

        NeonInputs::BakeLUTs(*this, config);

        // The field goes with any config that cannot use it: a hue that
        // stopped rotating with the intensity still. Not on the ring's opacity, which is the upload's rather
        // than the config's: a rotating hue over a ring that is not opaque
        // keeps a field it does not read until the next change.
        if (!IsFieldEligible(config, true, mIntensityMoving) ||
            !FieldFillsRegion(GetAnnulusArea(mGlowBounds),
                              GetFieldRegion(config, mGlowBounds.outer, mGlowField.schedule.viewport.x,
                                             mGlowField.schedule.viewport.y),
                              GetClampedResolutionScale(config)))
        {
            mGlowField.buffer.Release();
            mGlowField.schedule.current = false;
        }
        // The ring's field likewise, on its own conditions.
        if (!IsRingFieldEligible(config, true))
        {
            mRingField.buffer.Release();
            mRingField.schedule.current = false;
        }
    }
}
