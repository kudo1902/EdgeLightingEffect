// NeonInstance's config side: OnConfigChanged builds the config the passes read,
// applyConfig turns a change into the rebuilds and flags the next frame acts on.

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

        /// Warn when a host hands over more arcs or segments than the shader's
        /// fixed-size arrays hold (@c MAX_ARCS / @c MAX_SEGMENT_BOOSTS): the excess
        /// never reaches the GPU.
        ///
        /// Fires on the TRANSITION into overflow (@p prev at or under the cap,
        /// @p now above it), which keeps it to one line per overflow with nothing to
        /// store.
        inline void WarnOnOverflow(const char *what, size_t prev, size_t now, int cap)
        {
            if (static_cast<int>(now) > cap && static_cast<int>(prev) <= cap)
            {
                LOG_E("NeonRenderer: %zu %s configured but only %d fit - the rest are ignored.",
                      now, what, cap);
            }
        }
    }

    void NeonInstance::OnConfigChanged(const NeonRectConfig &rect, const Shape &shape, const NeonLayerInputs &layer)
    {
        // The config the passes read: the rect, with the layer's resolution scale,
        // enable and opaqueOnly folded in, and ALL read as NONE where it may not
        // run. Every other field is the default and is never read.
        mNextConfig.geometry = shape.geometry;
        static_cast<NeonRectConfig &>(mNextConfig.neon) = rect;
        mNextConfig.neon.glowSide = shape.glowSide;
        mNextConfig.neon.glowSideSoftness = shape.glowSideSoftness;
        mNextConfig.neon.enable = layer.enable && rect.enable && shape.enable;
        mNextConfig.neon.resolutionScale = layer.resolutionScale;
        mNextConfig.debug.opaqueOnly = layer.opaqueOnly;
        // Read by the offscreen phase, which compares the buffer's layout to the
        // last one drawn, so a change needs no rebuild here.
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

        // Nothing this rect reads moved: another rect's or another layer's change
        // brought us here. The first call always runs, and so does every call under
        // NeonBypass::REBUILD.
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
        // No pass's reuse is invalidated here: each keys on what it reads when it
        // next decides (RenderOffscreen). Accumulated until the next Render
        // consumes it, since this can run more than once between two frames.
        mIntensityMoving = mIntensityMoving || config.neon.intensity != mCurrentConfig.neon.intensity;

        // Snapshot dirtiness before mCurrentConfig is overwritten. Each rebuild is
        // gated on exactly the fields it reads. resolutionScale and numSamples join
        // geometry on the sample walk: the samples are stored pre-scaled, and only
        // the first numSamples are filled.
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
                                   // lineWidth feeds SetupGeometry's filament-reach floor, which
                                   // sizes the quad whenever glowRadius is small. Miss it and a
                                   // widened filament is clipped on the OUTSIDE.
                                   config.neon.lineWidth != mCurrentConfig.neon.lineWidth ||
                                   // filamentFalloff sets how many sigmas the filament
                                   // reaches, so it sizes the quad too (see SetupGeometry).
                                   config.neon.filamentFalloff != mCurrentConfig.neon.filamentFalloff ||
                                   config.neon.outsideCutoff != mCurrentConfig.neon.outsideCutoff ||
                                   // glowSide and insideCutoff BOUND THE QUAD: SetupGeometry caps
                                   // the margin under GlowSide::INSIDE and cuts a hole for the
                                   // other two. Miss them and the next config is drawn through
                                   // the last one's hole.
                                   config.neon.glowSide != mCurrentConfig.neon.glowSide ||
                                   config.neon.insideCutoff != mCurrentConfig.neon.insideCutoff;
        // The fill ring is bounded by the FILL's own cutoffs, not by the glow's
        // reach, so it has a gate of its own. Only the geometry moves both.
        const bool fillDirty = rebuildAll || config.geometry != mCurrentConfig.geometry ||
                               config.neon.opaqueMode != mCurrentConfig.neon.opaqueMode ||
                               config.neon.opaqueInsideCutoff != mCurrentConfig.neon.opaqueInsideCutoff ||
                               config.neon.opaqueOutsideCutoff != mCurrentConfig.neon.opaqueOutsideCutoff;
        // This flag only gates the coverage table's dirty pieces below: the
        // segments are read straight from the config.
        const bool segmentsDirty = rebuildAll || config.neon.segmentBoosts != mCurrentConfig.neon.segmentBoosts;
        const bool arcsDirty = rebuildAll || config.neon.arcs != mCurrentConfig.neon.arcs;
        // The glow coverage table's inputs, exactly: the two light blocks and what
        // RenderGlowCoverPass reads off the config. Not the rect's POSITION: the
        // table is in perimeter units. Add a uniform to that pass and it belongs
        // here.
        //
        // These move every piece of the table; the light blocks move only the
        // pieces a changed light reaches, worked out below.
        const bool glowCoverShapeDirty = rebuildAll || config.geometry.width != mCurrentConfig.geometry.width ||
                                         config.geometry.height != mCurrentConfig.geometry.height ||
                                         config.geometry.cornerRadius != mCurrentConfig.geometry.cornerRadius ||
                                         config.geometry.winding != mCurrentConfig.geometry.winding ||
                                         config.neon.glowRadius != mCurrentConfig.neon.glowRadius;
        // Before mCurrentConfig is overwritten, since the previous counts are still
        // in it. Both count what the HOST ASKED FOR: the consumers clamp for
        // themselves.
        WarnOnOverflow("arcs", mCurrentConfig.neon.arcs.size(), config.neon.arcs.size(),
                       int(MAX_ARCS));
        WarnOnOverflow("segments", mCurrentConfig.neon.segmentBoosts.size(),
                       config.neon.segmentBoosts.size(), int(MAX_SEGMENT_BOOSTS));

        // The segment block as the glow coverage table last saw it: packed
        // from the previous config's list, before mCurrentConfig is replaced.
        const SegmentBlockData oldSegmentBlock = PackSegmentBlock(mCurrentConfig.neon.segmentBoosts);

        // The quad's interior hole is sized for the brightest emission the glow can
        // carry (GetGlowInnerReach), which moves with the arcs' intensities and the
        // segments' boosts. Gated on that one number, not on the lists: a
        // travelling segment changes its list every frame and the number never.
        const bool emissionDirty = rebuildAll || GetGlowEmissionBound(config, config.neon.segmentBoosts) != mGlowEmission;

        // The coverage table's dirty pieces: per PIECE, only those a moved light's
        // old and new supports reach, and per light TYPE, so arcs animating over
        // still segments never re-integrate the segments' bells
        // (GlowCoverTable::dirtyArcPieces). Accumulated, because this can run more
        // than once between frames.
        //
        // The emission table needs nothing from here: it keys on what its pass
        // binds (isEmissionTableStale).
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
        // The width the table wants, applied by ensureGlowCoverBuffer on the next
        // frame that reads it. Computed whatever glowCoverShapeDirty says: a host
        // whose first config matches the defaults never sets that flag.
        mGlowCover.wantedWidth = GetGlowCoverWidth(config);
        // And the segments': a table of their own at the width their narrowest bell
        // wants, or none, where it would be nearly as wide as the main one. With a
        // margin on the way back out, so a length swinging round the threshold does
        // not flip the mode, and re-bake every piece, each frame.
        mGlowCover.segWantedWidth =
            GetGlowCoverSegmentWidth(PackSegmentBlock(config.neon.segmentBoosts), config, mGlowCover.wantedWidth);
        const float directShare = static_cast<float>(GLOW_COVER_SEG_DIRECT_SHARE) * (mGlowCover.segDirect ? 1.0f : 1.2f);
        mGlowCover.segWantedDirect = mGlowCover.fillUnavailable || config.neon.segmentBoosts.empty() ||
                                     float(mGlowCover.segWantedWidth) >= directShare * float(mGlowCover.wantedWidth);
        // The light blocks have no gate here: PackLightBlocks packs them every
        // frame, and UniformBuffer::SetData skips an upload whose bytes match. A
        // hand-written list of inputs can go stale; the byte compare cannot.

        mCurrentConfig = config;

        // Give the reduced buffer back as soon as the layer is switched off: with
        // the coverage table it is most of what this renderer holds. Here, because
        // Render must not delete a framebuffer (Framebuffer::Release).
        //
        // BEFORE the mInitialized return below, which guards REBUILDS: a release is
        // not one, and is a no-op on a buffer never allocated.
        if (!config.neon.enable)
        {
            // The shared buffer: a reader finds it not ready from here on.
            mScaled->Release();
        }
        // The coverage table and the gather buffer go with the layer too. Not when
        // the ring merely turns uniform and stops reading the table: an arc
        // animation does that once per loop (Update releases it after a while).
        if (!config.neon.enable)
        {
            mGlowCover.buffer.Release();
            mGather.buffer.Release();
        }
        // The segment table goes with the main one, and whenever the segments are
        // baked into the main table directly.
        if (!config.neon.enable || mGlowCover.segWantedDirect)
        {
            mGlowCover.segBuffer.Release();
        }

        // Rebuilds need the GL objects Initialize creates. Not gated on a program's
        // validity: the programs are built on first draw.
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
            // outer frame reads the glow margin it computes.
            NeonInputs::SetupRingGeometry(*this, config);
        }

        if (fillDirty)
        {
            NeonInputs::SetupFillGeometry(*this, config);
        }

        NeonInputs::BakeLUTs(*this, config);

        // The field goes with any config that cannot use it: a hue that stopped
        // rotating with the intensity still. Whether the ring is opaque is not
        // asked, being the upload's to say.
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
