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
    /// Everything one rect's glow is: its config copies, the CPU inputs it bakes,
    /// its keys, caches and schedules, its plan and frame state, and its own GL
    /// objects. The passes over it are free functions (neon-passes.h);
    /// @ref NeonInstance adds the lifecycle, the config change and the frame's
    /// decisions. Members are public for the passes' sake.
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

        /// The reduced buffer, which @ref NeonRenderer may register as the neon's
        /// shared buffer (@c SharedBufferId::NEON).
        std::shared_ptr<SharedBuffer> GetScaledBuffer() const { return mScaled.Share(); }

        /// Whether pass 1b (and 1c) write the pre-tone-map emission, for the renderer
        /// to add to the other rects'. Honoured only while the reduced buffer is half
        /// float.
        void SetLinearWanted(bool linear) { mLinearWanted = linear; }

        /// Whether this rect's glow is part of the frame.
        bool WillDraw() const { return mCurrentConfig.neon.enable && !mCurrentConfig.debug.opaqueOnly; }

        /// Whether this frame's reduced buffer holds that linear emission.
        bool IsFrameLinear() const { return mFrame.linear; }

        /// The layer's resolution scale, as this rect draws at it.
        float GetResolutionScale() const { return mCurrentConfig.neon.resolutionScale; }

        /// The atlas no longer holds this rect's tiles: another rect's may lie where
        /// they were.
        void InvalidateBatchTiles() { mTileCache.Invalidate(); }

        /// The frame is composited; the next one needs its offscreen phase.
        void EndFrame() { mFrame.prepared = false; }

        /// Bypass the skips and reuses @p mask names (bits of @ref NeonBypass) from the
        /// next frame on; @c NeonBypass::REBUILD from the next config change.
        void SetBypass(uint32_t mask) { mBypass = mask; }

        /// @return The mask @ref SetBypass last set; 0 by default.
        uint32_t GetBypass() const { return mBypass; }

        // --- Queries over the state -------------------------------------------
        /// Whether @ref SetBypass named @p bit.
        bool bypasses(NeonBypass bit) const { return (mBypass & static_cast<uint32_t>(bit)) != 0; }

        /// Whether every rebuild gate of @ref NeonInstance::OnConfigChanged is open:
        /// the bypass, or the first config call after a context loss
        /// (@ref mRebuildOnce).
        bool rebuilding() const { return mRebuildOnce || bypasses(NeonBypass::REBUILD); }

        /// IsGlowCoverUnread, unless NeonBypass::GLOW_COVER_UNREAD is set. The one
        /// place the renderer asks.
        bool glowCoverUnread(const InstanceConfig &config) const;

        /// The rect's centre in the effect's frame, px, y up.
        glm::vec2 frameCentre(const glm::ivec2 &viewport) const;
        /// The full-res transform from rect-local px.
        glm::mat4 frameMVP(const glm::ivec2 &viewport) const;

        // --- Skip keys: whether a pass has to run ----------------------------
        // Each make*Key names every input of its pass as the pass would upload and bind
        // it now. It builds into its own scratch key (mKeyScratch), so the reference is
        // valid until the same function is called again.

        /// Pass 0's key, the hue phase included.
        /// @pre @ref NeonInputs::PackLightBlocks has run this frame: the blocks'
        ///      versions are in the key.
        const PassKey &makeEmissionKey(float huePhase, const InstanceConfig &config) const;

        /// The key of this rect's crossing tiles: what @ref NeonPasses::RenderBatchTiles reads.
        const PassKey &makeTileKey(const NeonBatchBlockData &block, int self, const Framebuffer &atlas) const;

        /// Whether pass 0 has to run: the rect's emission slice was never baked, or an
        /// input in @ref makeEmissionKey moved. Nothing else writes the slice.
        ///
        /// The key names the bound objects by version, not the config fields that feed
        /// them, so an animation that changes none of them (intensity, glow, geometry)
        /// re-bakes nothing. Time enters only as the hue phase. See
        /// docs/design/emission-prepass.md section 3.
        /// @pre @ref NeonInputs::PackLightBlocks has run this frame.
        bool isEmissionTableStale(float huePhase, const InstanceConfig &config) const;

        /// Pass 1a's key, besides its region and quad, for a viewport of
        /// @p viewportWidth x @p viewportHeight.
        /// @pre Pass 0 has run this frame if it is going to: the table's version is in
        ///      the key.
        const PassKey &makeGatherKey(const InstanceConfig &config, int viewportWidth, int viewportHeight) const;

        /// The values @ref NeonPasses::UploadNeonUniforms sends. @ref makeShadeKey keys
        /// the same struct, so an uploaded uniform is a keyed uniform.
        NeonShadeUniforms makeShadeUniforms(const glm::mat4 &mvp, float scale, float huePhase,
                                            const ShadeLimits &limits, bool blitOwnsCut,
                                            const InstanceConfig &config) const;

        /// The glow field's key (pass 1f): the shade uniforms without the hue phase and
        /// the intensity, which the composite supplies, and without what the intensity
        /// moves (the quad's margin, the corner skip, the region), plus
        /// @ref appendFieldInputs. The gradient ring's version and the viewport are
        /// @ref LazyBake::Decide's own.
        const PassKey &makeFieldKey(float scale, const InstanceConfig &config) const;

        /// What both fields' keys share beyond the shade uniforms: the inputs of the
        /// gather's sample walk, the two tables and the light blocks. What shadows what
        /// is written in the body.
        void appendFieldInputs(PassKey &key, const InstanceConfig &config) const;

        /// The ring field's key (pass 1r): at scale 1.0, with the ring's limits and
        /// the packing it would be baked into.
        const PassKey &makeRingFieldKey(const RingFieldLayout &layout, const InstanceConfig &config) const;

        /// Pass 1b's key, which its composite's reuse asks too.
        const PassKey &makeShadeKey(const glm::mat4 &mvp, float scale, float huePhase, const ReducedLayout &layout,
                             const glm::ivec4 &window, const UVMap &gatherUV, const glm::ivec2 &viewport,
                             const InstanceConfig &config) const;

        // --- Lifecycle, and what a config change leaves for the next frame ----
        /// The config of the last @ref NeonInstance::OnConfigChanged, which compares
        /// the next one against it to tell what to rebuild.
        ///
        /// Narrowed to what this rect reads - its geometry, its neon and
        /// @c debug.opaqueOnly, every other field the default - and effective: the
        /// layer's scale, a negative intensity or bloom strength at 0, @c OpaqueMode::ALL
        /// demoted where it may not run.
        InstanceConfig mCurrentConfig;

        /// Where @ref NeonInstance::OnConfigChanged builds the next config, reusing its
        /// capacity.
        InstanceConfig mNextConfig;

        /// @ref NeonInstance::OnConfigChanged has run: there is a config to compare
        /// against.
        bool mConfigured = false;
        /// Set by @ref NeonInstance::OnContextLost "OnContextLost": the next config
        /// change runs every rebuild, then clears it.
        bool mRebuildOnce = false;

        /// Whether this rect has built each field's programs, which decides its
        /// first-frame bake. The programs are shared, so "they exist" would only say
        /// that some rect built them.
        bool mFieldProgramsEnsured = false;
        bool mRingFieldProgramsEnsured = false;
        bool mFillAllDemoted = false;

        /// This rect's place in the layer.
        int mIndex = 0;

        /// The label of this rect's log lines: "NeonRenderer", or "NeonRenderer#i" past
        /// index 0.
        std::string mLabel;

        /// @ref NeonInstance::Initialize has run. Gates the rebuilds in
        /// @ref NeonInstance::OnConfigChanged, which can run before it.
        bool mInitialized = false;

        /// The hue's phase: NeonRectConfig::hueRotationRate integrated over clock time,
        /// never time * rate, which races when the rate moves. The debug strip keeps
        /// its own, fed the same times and rates.
        PhaseAccumulator mHuePhase;

        /// A config change since the last frame moved NeonRectConfig::intensity. The
        /// next frame consumes it: the fields serve a scaled intensity only while it
        /// moves (@ref LazyBake).
        bool mIntensityMoving = false;

        /// Whether an opaque gradient ring changed since the last frame, which the
        /// fields serve as they serve a rotating hue.
        NeonDetail::RingMotion mRingMotion;

        /// Scratch for the make*Key functions, one per kind. Not state.
        struct KeyScratch
        {
            PassKey emission, gather, shade, field, ringField, tiles;
        };
        mutable KeyScratch mKeyScratch;

        // --- Programs: shared with every other rect --------------------------
        /// The programs and the fullscreen quad, owned by @ref NeonRenderer.
        NeonPrograms &mPrograms;

        /// The renderer's emission atlas, which holds this rect's table.
        NeonDetail::EmissionAtlas &mAtlas;

        // --- CPU-side inputs: uniform blocks and colour LUTs -----------------
        LightBlocks mLightBlocks; ///< The segment and arc uniform blocks; see @ref LightBlocks.

        /// The gather's std140 `LoopSamplesBlock`: .xy is a perimeter point in scaled
        /// rect-local px. Always full size; only the first @c uNumSamples are read.
        UniformBuffer mLoopSamplesBlock{"NeonRenderer.LoopSamplesBlock"};

        /// The RectBlock, one buffer per set of values, uploaded only when its bytes
        /// change and rebound before each pass that reads it, since every rect shares
        /// the binding point: @c glow for pass 1b and its field's bake, @c ring for the
        /// edge ring and its field's bake, @c gather for the gather.
        struct RectBlocks
        {
            UniformBuffer glow{"NeonRenderer.RectBlock.Glow"};
            UniformBuffer ring{"NeonRenderer.RectBlock.Ring"};
            UniformBuffer gather{"NeonRenderer.RectBlock.Gather"};
        };
        RectBlocks mRectBlocks;

        /// The baked colour ring, @c NeonRectConfig::gradientLutSize x 1.
        GradientRingLUT mGradientLUT;

        /// The clock time of the last @ref NeonInstance::Update "Update": what a config
        /// change between frames shows the ring's cross-fade at.
        double mClockTime = 0.0;

        /// Per-segment gradient atlas, SEGMENT_LUT_WIDTH x MAX_SEGMENT_BOOSTS.
        SpanAtlasLUT<SegmentBoost> mSegmentLUT;

        /// Per-arc gradient atlas, ARC_LUT_WIDTH x MAX_ARCS.
        SpanAtlasLUT<Arc> mArcLUT;

        // --- Geometry: built by the Setup*Geometry functions -------------------
        /// Pass 1b's quad (rect + glow reach), scaled rect-local px: 6 vertices, or 24
        /// when @ref NeonInputs::SetupGeometry cuts a hole.
        Mesh mGlowMesh{"NeonRenderer.Glow", 6};

        /// The opaque fill's band ring, full-res rect-local px; empty when the fill
        /// covers every pixel (@ref NeonInputs::SetupFillGeometry).
        Mesh mFillMesh{"NeonRenderer.Fill"};
        Mesh mRingMesh{"NeonRenderer.Ring"};                           ///< The edge ring's annulus, FULL-RES rect-local px; see SetupRingGeometry.
        Mesh mBlitMesh{"NeonRenderer.BlitArea"};                       ///< The lit area outside the ring, the same; empty whenever nothing there can be lit.
        /// The ring grown a pixel each way, for a summed frame, where the shader's
        /// predicate and not the mesh decides a pixel's owner.
        Mesh mBatchRingMesh{"NeonRenderer.BatchRing"};
        /// One quad per crossing tile, rect-local px.
        Mesh mBatchTileMesh{"NeonRenderer.BatchTile"};
        /// A summed frame's blit, as NeonBatchCells cuts it; re-uploaded only when
        /// the cut moves.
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

        /// How deep inside the edge the glow can still write a non-zero pixel, full-res
        /// px (GetGlowInnerReach): where the glow quad's hole and the blit's inner edge
        /// are cut.
        float mGlowInnerReach = 0.0f;

        /// The emission bound (GetGlowEmissionBound) that depth was solved for.
        /// @ref NeonInstance::OnConfigChanged compares against it, so a light that moves
        /// without brightening rebuilds nothing.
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

        /// The skips and reuses to bypass; 0 outside tools/neon-scale-check.
        uint32_t mBypass = 0;

        /// Pass 1b's target at the resolution scale, released when the layer is
        /// disabled. With one rect drawing it covers the whole viewport and is the
        /// neon's shared buffer; with several (@ref NeonLayerInputs::regionBuffers) it
        /// covers the window of that grid the glow writes (@ref ReducedLayout), and the
        /// shared buffer is the layer's combined one. Shared with the effect's
        /// registry, so a reader never outlives it.
        ScaledTarget mScaled;

        /// What this rect's crossing tiles were drawn from: @ref makeTileKey.
        PassCache mTileCache;

        /// What this frame's @ref NeonInstance::RenderOffscreen left for
        /// @ref NeonInstance::Render.
        FrameState mFrame;
        OffscreenPlan mPlan;

        /// The frame's state cache, set at the top of each phase; never null while a
        /// pass runs.
        GLState *mGL = nullptr;
    };
}

#endif
