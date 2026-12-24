#ifndef _EDGE_LIGHTING_NEON_RECT_STATE_H_
#define _EDGE_LIGHTING_NEON_RECT_STATE_H_

#include "renderer/neon/neon-batch-block.h"
#include "renderer/neon/neon-programs.h"
#include "renderer/neon/neon-rect-targets.h"
#include "renderer/neon/neon-rect-types.h"
#include "renderer/neon/neon-shade-uniforms.h"
#include "renderer/lut/span-atlas-lut.h"
#include "renderer/lut/gradient-ring-lut.h"
#include "animation/clock.h"
#include "buffer/scaled-target.h"
#include "buffer/shared-buffer.h"
#include "gl/gl-state.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace EdgeLighting
{
    /// Everything ONE rect's glow is: its config copies, the CPU inputs it
    /// bakes (LUTs, light and rect blocks, geometry), its keys and caches,
    /// schedules, layouts, plan and frame state, and its own GL objects. The
    /// GL passes over it are free functions (renderer/neon/neon-passes.h) that
    /// take it; @ref NeonInstance adds the lifecycle, the config change and
    /// the frame's decisions. Members are public for the passes' sake; what a
    /// pass may read is what this struct holds.
    struct NeonRectState
    {
        // --- Types -----------------------------------------------------------
        typedef NeonDetail::Annulus Annulus;
        typedef NeonDetail::BufferRegion BufferRegion;
        typedef NeonDetail::RingFieldLayout RingFieldLayout;
        typedef NeonDetail::ReducedLayout ReducedLayout;
        typedef NeonDetail::UVMap UVMap;
        typedef NeonDetail::GlowCoverLayout GlowCoverLayout;
        typedef NeonDetail::Mesh Mesh;
        typedef NeonDetail::GatherCache GatherCache;
        typedef NeonDetail::LazyBake LazyBake;
        typedef NeonDetail::ShadeLimits ShadeLimits;
        typedef NeonDetail::LightBlocks LightBlocks;
        typedef NeonDetail::EmissionTable EmissionTable;
        typedef NeonDetail::GlowCoverTable GlowCoverTable;
        typedef NeonDetail::GatherTarget GatherTarget;
        typedef NeonDetail::GlowField GlowField;
        typedef NeonDetail::RingField RingField;
        typedef NeonDetail::FrameState FrameState;
        typedef NeonDetail::OffscreenState OffscreenState;
        typedef NeonDetail::OffscreenPlan OffscreenPlan;

        NeonRectState(NeonPrograms &programs, NeonDetail::EmissionAtlas &atlas, int index, const char *scaledName,
                      const char *consequence)
            : mIndex(index), mPrograms(programs), mAtlas(atlas),
              mScaled(scaledName, ScaledTarget::DefaultFormats(), consequence)
        {
        }
        NeonRectState(const NeonRectState &) = delete;
        NeonRectState &operator=(const NeonRectState &) = delete;

        // --- What the renderer asks of a rect ---------------------------------
        /// Whether stage 1 has a slice to draw for this rect.
        bool WantsEmission() const { return mPlan.active && mPlan.glowReady && mPlan.emissionStale; }

        /// The reduced buffer, which is the neon's shared buffer
        /// (@c SharedBufferId::NEON). @ref NeonInstance claims it in the
        /// effect's registry; the instance owns the buffer and releases it.
        std::shared_ptr<SharedBuffer> GetScaledBuffer() const { return mScaled.Share(); }

        /// Whether pass 1b (and pass 1c) write the pre-tone-map emission from
        /// the next offscreen phase on, for the renderer to add to the other
        /// rects'. Honoured only while the reduced buffer is half float.
        void SetLinearWanted(bool linear) { mLinearWanted = linear; }

        /// Whether this rect's glow is one of the frame's: on, and not
        /// replaced by the fill alone.
        bool WillDraw() const { return mCurrentConfig.neon.enable && !mCurrentConfig.debug.opaqueOnly; }

        /// Whether this frame's reduced buffer holds that linear emission.
        bool IsFrameLinear() const { return mFrame.linear; }

        /// The layer's resolution scale, as this rect draws at it.
        float GetResolutionScale() const { return mCurrentConfig.neon.resolutionScale; }

        /// The atlas no longer holds this rect's tiles: it had none this frame,
        /// so another rect's may lie where they were.
        void InvalidateBatchTiles() { mTileCache.Invalidate(); }

        /// The frame is composited; the next one needs its offscreen phase.
        void EndFrame() { mFrame.prepared = false; }

        /// Bypass the skips and reuses @p mask names (bits of @ref NeonBypass) from
        /// the next frame on - a verification hook; see @ref NeonBypass.
        /// @c NeonBypass::REBUILD acts in @ref NeonInstance::OnConfigChanged, so on
        /// the next config change.
        void SetBypass(uint32_t mask) { mBypass = mask; }

        /// @return The mask @ref SetBypass last set; 0 by default.
        uint32_t GetBypass() const { return mBypass; }

        // --- Queries over the state -------------------------------------------
        /// Whether @ref SetBypass named @p bit.
        bool bypasses(NeonBypass bit) const { return (mBypass & static_cast<uint32_t>(bit)) != 0; }

        /// Every rebuild gate of @ref NeonInstance::OnConfigChanged open: the
        /// bypass, or the one config call after a context loss (@ref mRebuildOnce).
        bool rebuilding() const { return mRebuildOnce || bypasses(NeonBypass::REBUILD); }

        /// IsGlowCoverUnread, unless NeonBypass::GLOW_COVER_UNREAD makes every
        /// ring a table-reading one. The one place the renderer asks.
        bool glowCoverUnread(const InstanceConfig &config) const;

        /// The rect's centre in the effect's frame, px, y up.
        glm::vec2 frameCentre(const glm::ivec2 &viewport) const;
        /// The full-res transform from rect-local px.
        glm::mat4 frameMVP(const glm::ivec2 &viewport) const;

        // --- Skip keys: whether a pass has to run ----------------------------
        // Each make*Key builds into a scratch key of its own (@c mKeyScratch)
        // and returns it: the vector keeps its capacity, so a key rebuilt every
        // frame allocates only on the first (I125). The reference is valid
        // until the SAME function is called again, so use or copy it before.
        /// Every input of pass 0 as @ref NeonPasses::DrawEmissionSlice would upload
        /// and bind it now, the hue phase included: compared against the last
        /// bake's by @ref isEmissionTableStale, and recorded by the bake.
        /// @pre @ref NeonInputs::PackLightBlocks has run this frame: the blocks'
        ///      versions are part of the key.
        const PassKey &makeEmissionKey(float huePhase, const InstanceConfig &config) const;

        /// Every input of this rect's crossing tiles: what
        /// @ref NeonPasses::RenderBatchTiles uploads, binds and places.
        const PassKey &makeTileKey(const NeonBatchBlockData &block, int self, const Framebuffer &atlas) const;

        /// Whether the rect's emission slice's contents still describe this frame,
        /// i.e. whether pass 0 has to run at all.
        ///
        /// The table is a pure function of what @ref NeonPasses::DrawEmissionSlice
        /// hands neon-emission.frag - the same invariant the pre-pass itself rests
        /// on
        /// - and the buffer is allocated once for the renderer's lifetime and
        /// written by nothing else, so a frame whose inputs all match the last
        /// bake's can read what is already in it. The pre-pass hoists the
        /// gather's fragment-invariant half out of every FRAGMENT; this is what
        /// hoists it out of every FRAME as well.
        ///
        /// Stale when any of three things holds:
        ///   - the table was never baked (@c mEmission.cache);
        ///   - an input other than the hue phase moved (@ref makeEmissionKey):
        ///     the value uniform compared by value, and the three LUTs and two
        ///     light blocks by their upload counts. Version numbers on the GL
        ///     objects the pass binds, NOT a list of the config fields that
        ///     feed them - so a config change that moves none of them (an
        ///     intensity, bloom, glow, geometry or other-layer animation)
        ///     re-bakes nothing, and nothing that does move one can be missed
        ///     by a gate falling out of step with the shader. A cross-fade
        ///     frame moves the ring's count like a re-bake does.
        ///   - @p huePhase moved. It reaches the shader exactly once, as
        ///     `si - uHuePhase`, and is the only form time takes there: the
        ///     hue rate integrated over the clock's time, in double on the CPU
        ///     (@c mHuePhase) so it keeps its precision at any uptime. While
        ///     the rate is 0 it does not move, whatever the time.
        ///
        /// It used to be "any config change" (@c mEmissionDirty), deliberately
        /// wide because a field list would drift from the shader; the version
        /// numbers have no field list. See docs/design/emission-prepass.md section 3.
        /// @pre @ref NeonInputs::PackLightBlocks has run this frame: the blocks'
        ///      counts are part of the key, and only the pack moves them.
        bool isEmissionTableStale(float huePhase, const InstanceConfig &config) const;

        /// Pass 1a's inputs besides its region and quad, as
        /// @ref NeonPasses::RenderGatherPass would hand them over now, for a
        /// viewport of
        /// @p viewportWidth x @p viewportHeight.
        /// @pre Pass 0 has run this frame if it is going to: the table's
        ///      version is part of the key.
        const PassKey &makeGatherKey(const InstanceConfig &config, int viewportWidth, int viewportHeight) const;

        /// The values @ref NeonPasses::UploadNeonUniforms sends, as one
        /// @ref NeonShadeUniforms "NeonShadeUniforms": the upload sets its handles
        /// from this, and @ref makeShadeKey keys it, so a uniform that is uploaded
        /// is a uniform that is keyed.
        NeonShadeUniforms makeShadeUniforms(const glm::mat4 &mvp, float scale, float huePhase,
                                            const ShadeLimits &limits, bool blitOwnsCut,
                                            const InstanceConfig &config) const;

        /// What the shading's field (pass 1f) is a function of: the shade
        /// uniforms with the hue phase and the intensity left out (the field is
        /// hue-invariant, and the intensity is served as a gain, I56), and with
        /// what the intensity moves left out too - the glow quad's margin, the
        /// corner skip and the field's region, all bounds on how far the glow
        /// reaches, which a field baked at a higher intensity covers. Plus the
        /// rect's position, the two atlases and the light blocks. The gradient
        /// ring's version and the viewport are @ref LazyBake::Decide's own.
        const PassKey &makeFieldKey(float scale, const InstanceConfig &config) const;

        /// What both fields' keys share beyond the shade uniforms: the inputs
        /// of the gather's sample walk, the two tables and the light blocks.
        /// The rule and what shadows what are written in the body.
        void appendFieldInputs(PassKey &key, const InstanceConfig &config) const;

        /// The same for the edge ring's field (pass 1r): at scale 1.0 with the
        /// ring's limits and the packing it would be baked into.
        const PassKey &makeRingFieldKey(const RingFieldLayout &layout, const InstanceConfig &config) const;

        /// Every input of pass 1b (and of its composite's reuse), as
        /// @ref NeonPasses::RenderShadePass would draw it now - see
        /// @ref OffscreenState.
        const PassKey &makeShadeKey(const glm::mat4 &mvp, float scale, float huePhase, const ReducedLayout &layout,
                             const glm::ivec4 &window, const UVMap &gatherUV, const glm::ivec2 &viewport,
                             const InstanceConfig &config) const;

        // --- Lifecycle, and what a config change leaves for the next frame ----
        /// The configuration the last @ref NeonInstance::OnConfigChanged was
        /// handed. That call compares the next one against it, field by field, to
        /// tell what moved and so what to rebuild; @ref NeonInstance::Initialize
        /// builds the geometry and the LUTs from it. The passes take the frame's
        /// config as an argument instead - the effect hands every call the same
        /// composited config.
        ///
        /// Narrowed to what this rect reads: its geometry and neon, and
        /// @c debug.opaqueOnly; every other field is the default. The neon is
        /// the EFFECTIVE one (see
        /// @ref NeonInstance::OnConfigChanged "OnConfigChanged": the layer's
        /// resolution scale, ALL demoted where it may not run).
        InstanceConfig mCurrentConfig;

        /// Scratch for the config @ref NeonInstance::OnConfigChanged builds before it
        /// compares - member so the copy reuses its capacity.
        InstanceConfig mNextConfig;

        /// @ref NeonInstance::OnConfigChanged has run at least once: until then
        ///      there is nothing to compare against, and the body runs whatever it
        ///      is given.
        bool mConfigured = false;
        /// Set by @ref NeonInstance::OnContextLost "OnContextLost": the next
        /// @ref NeonInstance::OnConfigChanged runs every rebuild, as under
        /// NeonBypass::REBUILD, then clears it.
        bool mRebuildOnce = false;

        /// The rect's @c OpaqueMode::ALL is being read as NONE (D8) - what the
        /// one log line per demotion is keyed on.
        /// Whether THIS rect has built the field's programs (the shading's pair, then
        /// the ring's composite), which decides its first-frame bake. The programs are
        /// shared (NeonPrograms), so "they exist" would only say another rect built
        /// them, and a rect drawn after it would skip the first-frame schedule a
        /// renderer of its own runs.
        bool mFieldProgramsEnsured = false;
        bool mRingFieldProgramsEnsured = false;
        bool mFillAllDemoted = false;

        /// This rect's place in the layer; 0 keeps every historical name.
        int mIndex = 0;

        /// "NeonRenderer" for index 0, "NeonRenderer#i" otherwise: the label of
        /// this instance's own log lines.
        std::string mLabel;

        /// Set at the end of @ref NeonInstance::Initialize. Gates the rebuilds in
        /// @ref NeonInstance::OnConfigChanged, which can run before it; the
        /// neon.frag programs cannot be that gate any more, since they are built on
        /// first draw.
        bool mInitialized = false;

        /// The hue's phase: NeonRectConfig::hueRotationRate integrated over the
        /// clock's time (see PhaseAccumulator - `time * rate`, which it equals
        /// while the rate holds, raced whenever the rate moved). Advanced in
        /// @ref NeonInstance::Update and read in
        /// @ref NeonInstance::RenderOffscreen; the debug strip keeps its own, fed
        /// the same times and rates, so the two agree.
        PhaseAccumulator mHuePhase;

        /// A config change since the last frame moved NeonRectConfig::intensity.
        /// Set by @ref NeonInstance::OnConfigChanged, consumed by the next
        /// @ref NeonInstance::Render "Render": the fields serve a scaled intensity
        /// only while it moves (LazyBake).
        bool mIntensityMoving = false;

        /// Scratch keys, one per key kind, cleared and rebuilt by the make*Key
        /// functions. Never part of the instance's state: only what a caller
        /// reads straight after the call.
        struct KeyScratch
        {
            PassKey emission, gather, shade, field, ringField, tiles;
        };
        mutable KeyScratch mKeyScratch;

        // --- Programs: shared with every other rect --------------------------
        /// The programs and the fullscreen quad, owned by @ref NeonRenderer. Held
        /// by reference: every rect draws with the one set.
        NeonPrograms &mPrograms;

        /// The renderer's emission atlas, which holds this rect's table; held by
        /// reference and outliving the instance, as @c mPrograms does.
        NeonDetail::EmissionAtlas &mAtlas;

        // --- CPU-side inputs: uniform blocks and colour LUTs -----------------
        LightBlocks mLightBlocks; ///< The segment and arc uniform blocks; see @ref LightBlocks.

        /// Backs neon.frag's std140 `LoopSamplesBlock` - vec4[NUM_LOOP_SAMPLES]
        /// where .xy holds the perimeter point in scaled rect-local pixels.
        /// Always allocated at full size; only the first @c uNumSamples entries
        /// are filled, and the shader stops there.
        UniformBuffer mLoopSamplesBlock{"NeonRenderer.LoopSamplesBlock"};

        /// The RectBlock, one buffer per kind of pass that fills it with
        /// different bytes (each is uploaded only when its bytes change, and
        /// rebound before every pass that reads it, since the binding point
        /// is shared by every rect): @c glow for pass 1b and the glow field's
        /// bake (identical values - same scale, hue, limits), @c ring for the
        /// edge ring and the ring field's bake (scale 1.0, the ring's limits),
        /// @c gather for the gather (only the shape).
        struct RectBlocks
        {
            UniformBuffer glow{"NeonRenderer.RectBlock.Glow"};
            UniformBuffer ring{"NeonRenderer.RectBlock.Ring"};
            UniformBuffer gather{"NeonRenderer.RectBlock.Gather"};
        };
        RectBlocks mRectBlocks;

        /// Baked colour ring (@c NeonRectConfig::gradientLutSize x 1 RGBA8, sampled
        /// at v = 0.5). The wrapper owns the bake, the cross-fade and the guard
        /// behind them - see @ref GradientRingLUT.
        GradientRingLUT mGradientLUT;

        /// The clock time of the last @ref NeonInstance::Update "Update": the
        /// instant the ring's cross-fade is evaluated at when a config change (not
        /// a frame) bakes it, so that bake shows the ring the last frame showed.
        double mClockTime = 0.0;

        /// Per-segment gradient atlas (SEGMENT_LUT_WIDTH x MAX_SEGMENT_BOOSTS),
        /// one row per segment. The wrapper owns the bake, the dirty check and
        /// the snapshot behind it - see @ref SpanAtlasLUT.
        SpanAtlasLUT<SegmentBoost> mSegmentLUT;

        /// Per-arc gradient atlas (ARC_LUT_WIDTH x MAX_ARCS), one row per arc.
        /// Same shape and purpose as mSegmentLUT.
        SpanAtlasLUT<Arc> mArcLUT;

        // --- Geometry: built by the Setup*Geometry functions -------------------
        /// Pass 1b's quad (rect + glow reach), scaled rect-local px: 6 vertices
        /// for the plain quad, 24 when @ref NeonInputs::SetupGeometry
        /// cuts a hole - by a cutoff, the one-sided cut, or the glow's own reach
        /// on a rect larger than twice it.
        Mesh mGlowMesh{"NeonRenderer.Glow", 6};

        /// The opaque fill's band ring (rect +- the fill's cutoffs), FULL-RES
        /// rect-local px: 24 vertices, or none when the fill covers every pixel
        /// (@ref NeonInputs::SetupFillGeometry) - a count that doubles as the "is
        /// it built" flag, so the fill and its geometry cannot disagree.
        Mesh mFillMesh{"NeonRenderer.Fill"};
        Mesh mRingMesh{"NeonRenderer.Ring"};                           ///< The edge ring's annulus, FULL-RES rect-local px; see SetupRingGeometry.
        Mesh mBlitMesh{"NeonRenderer.BlitArea"};                       ///< The lit area outside the ring, the same; empty whenever nothing there can be lit.
        /// The ring grown a pixel each way, for a summed frame, where the
        /// shader's predicate and not the mesh decides a pixel's owner.
        Mesh mBatchRingMesh{"NeonRenderer.BatchRing"};
        /// A summed frame's blit, as NeonBatchCells cuts it; re-uploaded only
        /// when the cut moves.
        /// One quad per crossing tile, rect-local px.
        Mesh mBatchTileMesh{"NeonRenderer.BatchTile"};
        Mesh mBatchPlainMesh{"NeonRenderer.BatchPlain"};
        Mesh mBatchMixedMesh{"NeonRenderer.BatchMixed"};
        std::vector<float> mScratchVertices; ///< UploadFrameVertices' work, kept for its capacity.
        Annulus mBlitBounds; ///< The lit band (mBlitMesh's outer box and hole); SetupRingGeometry.
        bool mLinearWanted = false;
        Mesh mGatherMesh{"NeonRenderer.GatherArea"};                   ///< The gather pass's quad - pass 1b's and the ring's, padded - in SCALED rect-local px.
        Annulus mGlowBounds;                                           ///< Pass 1b's quad; SetupGeometry.
        Annulus mGatherBounds;                                         ///< The gather quad; SetupRingGeometry.
        Annulus mRingBounds;                                           ///< The edge ring; SetupRingGeometry.
        ShadeLimits mGlowLimits;                                       ///< Pass 1b and its field bake, scaled px; see @ref ShadeLimits.
        ShadeLimits mRingLimits;                                       ///< The edge ring and its field bake, full-res px.

        /// How deep inside the edge the glow can still write a non-zero pixel,
        /// FULL-RES px - the interior counterpart of @c mGlowLimits.quadMargin, which
        /// @ref NeonInputs::SetupGeometry cuts the quad's hole at and
        /// @ref NeonInputs::SetupRingGeometry bounds the blit with. See
        ///      GetGlowInnerReach.
        float mGlowInnerReach = 0.0f;

        /// The emission bound mGlowInnerReach was solved for
        /// (GetGlowEmissionBound). It moves with the arcs' intensities and the
        /// segments' boosts, which are not otherwise geometry inputs -
        /// @ref NeonInstance::OnConfigChanged compares against it rather than
        /// rebuilding on every arc or segment change.
        float mGlowEmission = 0.0f;

        // --- Offscreen buffers, in pass order, each with what it holds ------
        EmissionTable mEmission;   ///< P0 - see @ref EmissionTable.
        GlowCoverTable mGlowCover; ///< P0b - see @ref GlowCoverTable.
        GatherTarget mGather;      ///< P1a - see @ref GatherTarget.
        GlowField mGlowField;      ///< P1f, read by P1c - see @ref GlowField.
        RingField mRingField;      ///< P1r, read by P2r - see @ref RingField.
        /// The layer's @ref NeonLayerInputs::regionBuffers as last handed.
        bool mRegionBuffers = false;

        OffscreenState mOffscreen; ///< Whether P1b can be skipped - see @ref OffscreenState.

        /// The skips and reuses to bypass - see @ref NeonBypass. 0 outside
        /// tools/neon-scale-check.
        uint32_t mBypass = 0;

        /// Pass 1b's target and the neon's shared buffer (@ref SharedBuffer,
        /// claimed as SharedBufferId::NEON): the composited colour, one
        /// attachment at the reduced scale - full size at 1.0 - covering the
        /// WHOLE viewport (GetViewportRegion): 4.1 MB at 1080p and 0.5 - while
        /// one rect draws. With two or more (@ref NeonLayerInputs::regionBuffers)
        /// it covers the window of that grid the glow writes, snapped to
        /// REGION_ORIGIN_SNAP texels (@ref ReducedLayout), and the neon's
        /// shared buffer is the layer's combined one.
        /// RGBA16F where the driver renders to it, RGBA8 where not
        /// (ScaledTarget::DefaultFormats). Shared with the effect's registry, so a reader
        /// never outlives it; released when the layer is disabled.
        ScaledTarget mScaled;

        /// What this rect's crossing tiles in the renderer's atlas were drawn
        /// from: @ref makeTileKey.
        PassCache mTileCache;

        /// What this frame's @ref NeonInstance::RenderOffscreen left for
        /// @ref NeonInstance::Render - see
        /// @ref FrameState.
        FrameState mFrame;
        OffscreenPlan mPlan;

        /// The frame's state cache (FrameContext::glState), set at the top of
        /// each phase; never null while a pass runs.
        GLState *mGL = nullptr;
    };
}

#endif
