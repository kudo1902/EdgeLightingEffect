#ifndef _EDGE_LIGHTING_NEON_INSTANCE_H_
#define _EDGE_LIGHTING_NEON_INSTANCE_H_

#include "renderer/base-renderer.h"
#include "renderer/neon-rect-state.h"
#include <memory>
#include <string>

namespace EdgeLighting
{
    /// One neon rect: everything that describes ONE rect's glow - its tables,
    /// buffers, meshes, skip keys, hue phase and frame state - and the passes
    /// that draw it. @ref NeonRenderer owns the instances and what they
    /// share (@ref NeonPrograms, the shared-buffer registration); this class
    /// is the whole of the old single-rect renderer, and the account below is
    /// the account of one rect.
    ///
    /// Draws a tight quad over the rect + glow-reach margin and runs one
    /// fragment shader (neon.frag) that composes filament + halo + bloom from
    /// an analytic rounded-box SDF and what the gather pass left in its
    /// buffer.
    ///
    /// The gather (neon-gather.frag) is a loop over
    /// @c NeonRectConfig::numSamples perimeter samples (positions live in a UBO),
    /// run at its own coarse scale, that costs two @c texelFetch calls per
    /// sample into @c uEmission - the table baked by the emission pre-pass -
    /// or ONE where the config carries no segments, since the pre-pass then
    /// writes row 1 as all zeros and the shader takes a second, shorter loop
    /// body. That branch is on a uniform and sits OUTSIDE the loop; see the
    /// note at the loop in neon-gather.frag for why inside was measured
    /// slower than not branching at all. The per-sample arc scan, segment
    /// loop and filtered LUT reads that used to run in it are all
    /// fragment-invariant and moved to @c neon-emission.frag, which is why its
    /// cost no longer scales with the arc or segment count. See
    /// docs/design/emission-prepass.md.
    ///
    /// The three baked LUTs stay bound, but for the POINTWISE reads only - the
    /// colour-stop alpha, taken at the fragment's own perimeter position:
    ///   - @c uGradientLUT      - base colour RING (REPEAT, cyclic).
    ///   - @c uSegmentLUT       - per-segment atlas, one row per segment
    ///                            (CLAMP, head-to-tail SPAN).
    ///   - @c uArcLUT           - per-arc atlas, one row per arc (CLAMP, SPAN).
    ///
    /// Arc gating splits in two, and the halves use different rules on purpose.
    /// The gather's HUE resolves overlap winner-take-all per sample (largest
    /// @c mask*intensity), decided in the pre-pass. The EMISSION comes from
    /// @c arcCoverContinuous evaluated at the fragment's own perimeter
    /// position and combined across arcs with @c max. See neon.frag for the
    /// full compose. Visual parameters come from @c Config::neon;
    /// @c NeonRectConfig::arcs and @c NeonRectConfig::segmentBoosts drive their
    /// respective UBOs and atlases.
    ///
    /// --- Resolution scale -----------------------------------------------
    ///
    /// ONE path at every @c NeonConfig::resolutionScale, 1.0 included (I57;
    /// there was a direct path at 1.0 that shaded straight onto the target,
    /// removed once no shipped config used 1.0). The gather runs ALONE
    /// (neon-gather.frag) into @c mGather.buffer, at a scale set by its own
    /// smoothness rather than by @c resolutionScale - about 2 texels per
    /// colour kernel, so typically far coarser (@ref GetGatherScale). Then
    /// neon.frag, which reads that result back, shades @c mScaled at the
    /// requested fraction - full size at 1.0 - which is bilinear-blitted back
    /// over the area that can still be lit outside a thin ring around the rect
    /// edge, and the ring is re-shaded at full resolution. The loop - ~95% of
    /// the neon's cost when every pixel ran it - runs on a few thousand texels,
    /// while the filament, the cut and the cutoffs near the line come out at
    /// full resolution. The gather buffer covers only the part of the frame
    /// its readers reach (@ref GetBufferRegion); the reduced buffer covers
    /// the whole viewport while this is the only rect drawing (it is the shared
    /// buffer below) and, with two or more, only the window of the viewport's
    /// grid its glow writes (@ref NeonLayerInputs::regionBuffers). See
    /// docs/design/neon-resolution-scale-plan.md sections 12 and 13.
    ///
    /// With a colour-stop alpha time cannot move, the shading is factored:
    /// neon.frag's output is tonemap(col * Fa + segColHue * Fs) with only the
    /// gathered hues changing, so pass 1f bakes Fa (and Fs, with segments - D3)
    /// into @c mGlowField.buffer
    /// once the config has held for a frame, and pass 1c (neon-field.frag)
    /// composites it with the hue in pass 1b's place, into @c mScaled -
    /// under a rotating hue, the frames that would otherwise redraw pass 1b
    /// with only the time moved, 1.1-2.0x on them, and under an intensity
    /// animation, scaled (I56). The ring has a field of its own (pass 1r / 2r),
    /// still frames included. A frame whose config just changed shades
    /// directly. See neon-perf-plan.md section 11, and I46, I50, I52 and
    /// I56 in docs/records/review-findings.md.
    ///
    /// Every pixel-valued uniform is multiplied by the scale (a no-op at 1.0)
    /// and the shader converts its own full-res px constants with
    /// @c uResolutionScale; the ring takes them at 1.0, and @c uBlitOwnsCut
    /// says which passes leave the cut and the cutoffs to the blit.
    ///
    /// The neon programs and the blit are built on the first frame
    /// (@ref ensureGlowPrograms): the gather, the shading twice - one object
    /// per target - and the blit. The fields' three programs are built on the
    /// first frame a config they can serve is drawn (@ref ensureFieldPrograms,
    /// @ref ensureRingFieldPrograms), and the glow coverage bake on the first
    /// frame that bakes the table (@ref ensureGlowCoverProgram).
    ///
    /// --- The shared buffer ----------------------------------------------
    ///
    /// The reduced buffer IS the neon's shared buffer: @c mScaled, a
    /// @ref SharedBuffer the renderer claims as @ref SharedBufferId::NEON in
    /// the effect's @ref SharedBufferRegistry when it is initialised. The shading
    /// draws into it, the blit reads it, and so does any other renderer: no
    /// pass draws anything for a reader and no buffer is added. It is ready
    /// at the end of @ref RenderOffscreen on every frame that draws the glow,
    /// which the effect runs for every layer before any composites. What it
    /// holds:
    ///   - the neon as the frame shows it, at the resolution scale: the
    ///     FILAMENT, the halo and the bloom. Pass 1b and the field bake in its
    ///     place shade the filament although the blit never shows it (the
    ///     edge ring re-shades every pixel it lights), so that the buffer
    ///     holds the line; that moves no pixel of the frame, by the ring's
    ///     guard (I62, reverted for this buffer);
    ///   - premultiplied colour and coverage alpha (the brightest channel),
    ///     tone-mapped as the frame is, NOT dithered - RGBA16F where the driver
    ///     renders it, RGBA8 where not (ScaledTarget::DefaultFormats);
    ///   - NO opaque fill, which is drawn on the caller's framebuffer only;
    ///   - NOT the one-sided cut or the cutoffs, which the blit applies at full
    ///     resolution (neon-blit.frag): the buffer keeps the glow
    ///     BLIT_SIDE_GUARD_PX past the cut and BLIT_CUTOFF_GUARD_PX past each
    ///     cutoff's ramp, for the blit to rebuild those edges from. A reader
    ///     that needs them multiplies them in as the blit does - they are a
    ///     function of the pixel's position and the config alone;
    ///   - the WHOLE viewport at the resolution scale (GetViewportRegion), so
    ///     <tt>uv = gl_FragCoord.xy / viewport</tt> wherever the rect is:
    ///     @c floor(viewport * scale) texels. (With several rects drawing this
    ///     instance's buffer is only a window of that grid and is NOT the
    ///     shared buffer: @ref NeonRenderer's combined buffer is, and has
    ///     exactly this contract.)
    /// A frame that reuses the offscreen buffers keeps the target's version;
    /// one that shades pass 1b or composites the field into it moves it. Not
    /// ready while there is no glow to share: the layer disabled,
    /// @c DebugConfig::opaqueOnly, a pass that failed.
    ///
    /// Debug overlays (LUT strip, colour-stop markers) are NOT here - they are
    /// a separate layer, @ref DebugRenderer, driven by @ref DebugConfig. The
    /// one debug field this renderer does read is
    /// @c DebugConfig::opaqueOnly, which selects which of its passes run and
    /// so cannot live anywhere but in the schedule below.
    class NeonInstance : public NeonRectState
    {
    public:
        /// Creates the instance's GL objects - its meshes' vertex arrays, its
        /// uniform buffers, its LUT textures - so a GL context must be current.
        /// Builds no program and allocates no buffer: see @ref Initialize.
        /// @p programs is held by reference and must outlive the instance.
        /// @p index is the rect's place in the layer (0 is the backmost, and
        /// the one whose GL objects and log lines keep their historical names:
        /// every other index suffixes them with "#index").
        NeonInstance(NeonPrograms &programs, NeonDetail::EmissionAtlas &atlas, int index);
        NeonInstance(const NeonInstance &) = delete;
        NeonInstance &operator=(const NeonInstance &) = delete;
        /// Releases every GL object it holds, through their RAII wrappers; the
        /// context they were created in must be current. Releases the shared
        /// buffer's GL buffer first: a reader that still holds the buffer
        /// finds it not ready, never dangling. The registry slot is
        /// @ref NeonRenderer's to give back.
        ~NeonInstance();

        /// Allocates nothing for the emission table (its two rows are the
        /// renderer's atlas, @ref AllocateEmissionAtlas), declares the meshes' vertex format,
        /// and builds the CPU-side inputs and the geometry from the config the
        /// last @ref OnConfigChanged stored - the loop samples, the glow quad,
        /// the fill's band, the ring / blit / gather meshes, the LUTs.
        ///
        /// Every other program is built on the first frame that needs it, so
        /// a @c neon.frag that fails to compile does not fail this call: the
        /// frame then draws the fill alone (see @ref NeonPrograms). The
        /// emission pre-pass's program is the one exception, built by
        /// @ref NeonRenderer::Initialize before this runs, and the NDC quad is
        /// uploaded there too.
        /// @return true; a bool for the renderer's failure path.
        bool Initialize();

        /// Allocates the emission atlas @p atlas in the best format the driver
        /// gives (RGBA16F, then RGBA8), once, for every rect: the format list
        /// and the walk are this file's. Called by NeonRenderer::Initialize.
        /// @return false if no format allocates.
        static bool AllocateEmissionAtlas(NeonDetail::EmissionAtlas &atlas);

        /// The context was lost: forget everything this rect remembers having
        /// built, drawn or uploaded, so the frames after the restore take the
        /// paths a fresh rect takes. Makes no GL call; the wrappers have
        /// already forgotten their names. See @ref BaseRenderer::OnContextLost.
        void OnContextLost();

        /// Per-frame bookkeeping, before @ref Render; draws nothing. Advances
        /// the hue's phase to @p time (@c mHuePhase, every frame, so a rate
        /// that moves while the layer is off is integrated as it moved),
        /// the colour ring's cross-fade, evaluated at the clock's time (a fade frame re-uploads the ring,
        /// which moves its upload count and so re-bakes the emission table),
        /// and gives the glow coverage table back once nothing has read it for
        /// GLOW_COVER_RELEASE_SECONDS of frame time - here and not in
        /// @ref Render, which must not delete a framebuffer.
        /// @param ctx  The frame: @c wallDeltaTime is the release timer's step,
        ///             @c clockTime the hue's phase.
        void Update(const FrameContext &ctx);

        /// Phase 1 of the neon's frame: every pass that draws offscreen, each
        /// only when stale - the emission table (P0), the glow coverage table
        /// (P0b), the gather (P1a), the glow's field bake (P1f), the reduced
        /// buffer - shaded (P1b) or composited from the field (P1c) - and the
        /// ring's field bake (P1r). On a frame where nothing they read moved,
        /// none of it runs and the frame never leaves the caller's framebuffer.
        /// Ends by marking the shared buffer (@c mScaled) ready - or not, with
        /// the layer off, @c DebugConfig::opaqueOnly or a pass that failed -
        /// and by recording in @c mFrame what @ref Render needs of it.
        /// The effect runs it for every layer before any layer's @ref Render.
        ///
        /// @par GL state
        /// Restores the framebuffer and the viewport it was handed - whatever
        /// framebuffer that is, never framebuffer 0 - and every offscreen pass
        /// applies PipelineState::Opaque (scissor, blend, mask, cull, depth and
        /// stencil all off), so none needs anything of the host's.
        /// @pre As @ref Render's.
        void RenderOffscreen(const FrameContext &ctx);

        /// @name The offscreen phase as stages (C2a)
        /// @ref RenderOffscreen is these in order for ONE rect. A layer of
        /// several rects (NeonRenderer) calls each stage on every rect before
        /// the next, so a pass kind's draws sit together instead of each rect
        /// running all its passes in turn. Every decision, key and pass is
        /// the rect's own and unchanged; passes of different rects are
        /// independent, so the frame is byte-identical. Binding points and
        /// texture units are global to the context and another rect's stage ran
        /// in between, so each stage rebinds what its draws read. A stage
        /// after a stage that decided nothing to draw does nothing.
        /// @{
        /// Stage 0, CPU only: the decisions - which passes are stale, the
        /// regions, the fields' schedules - and the light blocks packed. Draws
        /// nothing and changes no framebuffer.
        void PrepareOffscreen(const FrameContext &ctx);

        /// Stage 1, the emission table (P0), is a run of calls: the atlas
        /// bound as the target, and the emission program in use, ONCE
        /// (@ref BeginEmissionStage) - PipelineState::Opaque applied, no clear -
        /// then @ref DrawEmissionSlice on each rect that wants one, a viewport
        /// of its two rows and its uniforms and a draw, then
        /// @ref EndEmissionStage, which hands the target back from the
        /// context. One render pass for every rect's table.
        static void BeginEmissionStage(GLState &state, NeonPrograms &programs, NeonDetail::EmissionAtlas &atlas);
        /// Draws this rect's two rows of the atlas. Between Begin and End.
        void DrawEmissionSlice();
        static void EndEmissionStage(const FrameContext &ctx, NeonPrograms &programs);
        /// Stage 1 for this rect alone: Begin, the slice if wanted, End.
        void RenderEmissionStage(const FrameContext &ctx);
        /// Stage 2: the glow coverage table (P0b, P0s, P0f), if stale.
        void RenderCoverStage(const FrameContext &ctx);
        /// Stage 3: the gather (P1a), if stale.
        void RenderGatherStage(const FrameContext &ctx);
        /// Stage 4: the reduced buffer (P1b), or the field's bake and
        /// composite (P1f, P1c), if stale.
        void RenderShadeStage(const FrameContext &ctx);
        /// Stage 5: the edge ring's field bake (P1r), then the target back
        /// from @p ctx, the skip records and the shared buffer's readiness,
        /// and what @ref Render needs in @c mFrame.
        void FinishOffscreen(const FrameContext &ctx);
        /// @}

        /// Phase 2 of the neon's frame, onto the caller's framebuffer,
        /// premultiplied over: the opaque fill (P2a), the blit (P2b), the edge
        /// ring - shaded (P2c) or from its field (P2r) - from what
        /// @ref RenderOffscreen left in @c mFrame. Nothing when
        /// @c NeonConfig::enable is off. A host that calls it without
        /// RenderOffscreen for the same frame (EdgeLightingEffect never does)
        /// gets that phase run first, here. The passes in their declaration
        /// order below, and docs/pages/neon-shader-outputs.html, show each one.
        ///
        /// With @c DebugConfig::opaqueOnly, the fill alone. A program that
        /// fails to build leaves the frame the fill alone too.
        ///
        /// @par GL state
        /// Applies PipelineState::PremultipliedOver, confined to the host's
        /// clip, before its composites (a disabled layer touches nothing). The
        /// host supplies no fixed-function state: culling, masks, equation, depth
        /// and stencil are set by the state applied, and the effect gives the
        /// host's own back at the end of its Render.
        /// @pre The target and viewport @p ctx names are bound - see
        ///      @ref BaseRenderer::Render; and @ref OnConfigChanged has
        ///      run for any change to the config, which the effect does before
        ///      it forwards @ref Update.
        /// @param ctx  The frame: @c viewportSize is the caller's frame size
        ///             and @c clockTime what the hue rotates by, reduced in
        ///             double to the hue's phase (@c mHuePhase) in
        ///             @ref RenderOffscreen, the only form any neon program
        ///             is handed (@c uHuePhase).
        void Render(const FrameContext &ctx);

        /// The composited configuration changed. Records what moved and
        /// rebuilds only what that feeds: the loop samples (the geometry, the
        /// resolution scale, the sample count), the glow quad and the ring /
        /// blit / gather meshes (those three, the glow radius, bloom,
        /// intensity, line width, filament falloff, glow side and cutoffs, or
        /// the brightest emission the arcs and segments carry), the fill's
        /// band (the geometry and the fill's own mode and cutoffs), the LUTs
        /// (which guard themselves). The light blocks
        /// and the glow coverage table's pieces are only marked dirty here;
        /// @ref Render repacks and re-bakes them.
        ///
        /// Also clears what the change makes stale: the offscreen phase's
        /// reuse on any change to the neon or the geometry, and both fields
        /// on any of those but the intensity alone. Releases the reduced
        /// buffer, the gather buffer and the glow coverage table when the layer
        /// is disabled, and a field's buffer when the config can no longer use
        /// it.
        ///
        /// Can run more than once between two frames, and before
        /// @ref Initialize - so its flags accumulate, and its rebuilds wait
        /// for @c mInitialized.
        ///
        /// @par What it reads
        /// Only this rect's own @p rect, the @p shape it is drawn on (its
        /// geometry, side, softness and switch) plus @p layer. It
        /// builds the config the passes read (@c mCurrentConfig: the rect,
        /// @c layer.resolutionScale, the effective enable, and
        /// @c OpaqueMode::ALL read as NONE where @c layer.fillAllAllowed is
        /// false - logged once per demotion) and compares THAT against the last
        /// one, so a change to another rect, or to another layer, finds nothing
        /// moved and clears nothing: the I47 rule, one level down. Every
        /// per-frame call after it reads @c mCurrentConfig and takes no config
        /// of its own, which is what the effect's contract (OnConfigChanged
        /// before every frame whose config differs) already guarantees to be the
        /// same thing.
        /// @param rect      The rect's config, geometry included.
        /// @param layer     The layer-wide inputs.
        void OnConfigChanged(const NeonRectConfig &rect, const Shape &shape, const NeonLayerInputs &layer);

        // --- The summed glow (several rects, NeonRenderer) ------------------
        /// This rect as the batched composites read it, from what the
        /// offscreen phase left.
        void FillBatchRect(NeonBatchRect &out) const;
        /// Pass 2a alone: this rect's opaque fill, if it has one.
        void RenderFill(const FrameContext &ctx);
        /// Pass 2c of a summed frame: this rect's ring, shading its own light
        /// at full resolution and adding the others' windows (bound, with the
        /// BatchBlock, by the caller). @p self is its index in that block.
        void RenderBatchRing(const FrameContext &ctx, int self);
        /// Draw this rect's crossing tiles (@p block, at index @p self) into
        /// the bound atlas: its ring's light, linear and unmasked, from the
        /// ring field when the ring is drawn from it this frame and shaded
        /// otherwise. Needs what RenderBatchRing needs but the windows.
        bool RenderBatchTiles(const NeonBatchBlockData &block, int self);
        /// Whether @p atlas still holds exactly what @ref RenderBatchTiles
        /// would draw for this rect now, so that it need not run.
        /// @pre the rect has tiles in @p block, and @p atlas is allocated.
        bool AreBatchTilesCurrent(const NeonBatchBlockData &block, int self, const Framebuffer &atlas) const;
        /// Record that @ref RenderBatchTiles drew them.
        void CommitBatchTiles(const NeonBatchBlockData &block, int self, const Framebuffer &atlas);
        /// The summed frame's blit where this rect alone, or no mask, is at
        /// play: its ordinary blit of @p sum, the shared buffer, over
        /// @p vertices (effect-frame px, a NeonBatchCells::Plan list).
        void RenderBatchPlain(const FrameContext &ctx, const std::vector<float> &vertices, const SharedBuffer &sum);
        /// The rest of that blit: neon-batch-blit.frag over @p vertices, the
        /// windows and the BatchBlock bound by the caller. One rect draws
        /// them for all.
        void RenderBatchMixed(const FrameContext &ctx, const std::vector<float> &vertices);

        /// A buffer of the reduced buffer's kind - the same format tiers and
        /// fallback text - named @p name: what @ref NeonRenderer's combined
        /// shared buffer is made of, so the two can never differ. Creates no
        /// GL object.
        static std::shared_ptr<SharedBuffer> MakeSharedBuffer(const std::string &name);

    private:
        // --- Programs: the rect-side of building them ------------------------
        // The programs themselves are NeonPrograms', shared by every rect; these
        // three wrap its builders with what a failure means for THIS rect.
        /// The segment table's fill program (neon-glow-cover-fill.frag, pass
        /// 0f), built on the first frame whose segments get a table of their
        /// own. A failure is logged once and sends the segments back into the
        /// main table's own bake for good (@c GlowCoverTable::fillUnavailable).
        bool ensureGlowCoverFillProgram();

        /// Make sure the field's two programs - neon-field-bake.frag and
        /// neon-field.frag - are built (@ref NeonPrograms::EnsureFieldPrograms). Called on
        /// every frame whose config the field can serve, so they are built on
        /// the first such frame - which shades directly, and is compiling its
        /// path's programs too - rather than stalling the bake frame after it.
        /// A failure is recorded by @ref NeonPrograms and in
        /// @c mGlowField.schedule; the field is then never used and the shading
        /// draws as before.
        bool ensureFieldPrograms();

        /// Make sure the ring field's composite (neon-ring-field.frag) and the
        /// bake (@ref ensureFieldPrograms) are built
        /// (@ref NeonPrograms::EnsureRingFieldCompositeProgram).
        /// A failure is recorded by @ref NeonPrograms and in
        /// @c mRingField.schedule; the ring is then shaded directly.
        bool ensureRingFieldPrograms();

        // --- Buffers: allocated in the best format the driver gives ----------
        /// Make sure @c mGlowCover.buffer is allocated, allocating it if not, at
        /// the width the config wants (@c mGlowCover.wantedWidth,
        /// GetGlowCoverWidth) in the best format the driver will give, and
        /// set @c mGlowCover.layout to match. A live table is kept while it is
        /// at least that wide and less than two GLOW_COVER_WIDTH_STEPs wider,
        /// so a resizing rect does not reallocate it every frame. Called only
        /// on a frame that will bake the table, beside
        /// @ref ensureGlowCoverProgram - so a host whose ring is lit uniformly
        /// never holds the table - and the buffer is released again when the
        /// layer is disabled (@ref OnConfigChanged).
        ///
        /// Also the segment table (@c mGlowCover.segBuffer): moves the table
        /// to @c mGlowCover.segWantedDirect's mode, allocating the segment
        /// table at @c mGlowCover.segWantedWidth with the same hysteresis
        /// when the segments get one, and marks every segment piece dirty when
        /// the mode or that table changes. A segment table that cannot be
        /// allocated sends the segments back into the main table's bake.
        ///
        /// The format walk is ResizeInBestFormat's, resumed from
        /// @c mGlowCover.format, since a released buffer has no format of its
        /// own to resume from. A fresh allocation holds undefined texels, so it
        /// sets both of @c mGlowCover's dirty masks whole.
        ///
        /// Two channels (RG16F, 0.5 MB at the full width) when the config has
        /// no segments (@p segments false), whose coverage would fill .b / .a
        /// with zeros; four (RGBA16F, 1 MB) when it has - reallocating a
        /// two-channel table
        /// the first frame segments appear, and keeping four after they go,
        /// so a transient segment does not reallocate it every time.
        /// @return false only if NO candidate could be allocated, in which case
        ///         the frame draws the fill alone, as for a failed program.
        bool ensureGlowCoverBuffer(bool segments);

        // --- CPU-side inputs: rebuilt on a config change ---------------------
        /// Place @c NeonRectConfig::numSamples points (clamped) evenly by arc
        /// length round the perimeter, from @c t = 0, in scaled rect-local px,
        /// and upload them to @c mLoopSamplesBlock as @c vec4(x, y, 0, 0).
        /// Entries past the count stay 0 and are never read - the gather's
        /// loop stops at the same count - so lowering the count spreads the
        /// samples rather than cutting the walk short. An upload that repeats
        /// the last bytes moves no upload count (@ref makeGatherKey). Called by
        /// @ref Initialize, and by @ref OnConfigChanged when the geometry, the
        /// resolution scale or the sample count moves.
        void rebuildLoopSamples(const InstanceConfig &config);

        /// Re-bake the three colour LUTs: the gradient ring (@c mGradientLUT,
        /// from the colour stops, shown through the config's cross-fade overlay,
        /// which snaps when the effect stamped none), the segment atlas (@c mSegmentLUT) and the
        /// arc atlas (@c mArcLUT). Each wrapper self-guards, re-baking only
        /// when what it reads moved, so this is called unconditionally on
        /// every config change; the fields an animation rewrites every frame
        /// (a segment's position, an arc's span) ride the light blocks and
        /// dirty no LUT. See the note at the definition.
        void bakeLUTs(const InstanceConfig &config);

        /// Show the base ring through its cross-fade (@c config.neon.colorTransition,
        /// stamped by the effect) at @c mClockTime. A pure function of the
        /// config and the clock: nothing here advances by a frame step.
        void showGradientRing(const InstanceConfig &config);

        /// Make the segment + arc UBOs current and bind them. Called before the
        /// emission pre-pass because BOTH passes read them: the pre-pass to
        /// bake the per-sample emission, the main pass for the continuous
        /// filament gate.
        ///
        /// Packs every frame - an unchanged pack uploads nothing - and binds
        /// unconditionally; see the definition.
        void packLightBlocks(const InstanceConfig &config);

        /// Bind this rect's segment and arc blocks to their binding points.
        /// Binding points are context state shared by every rect, so each pass
        /// that shades from the blocks and runs in the caller-framebuffer
        /// phase - the edge ring - calls this itself: another rect's offscreen
        /// phase has rebound them since this rect's own.
        /// @ref packLightBlocks calls it too.
        void bindLightBlocks();

        /// The body of @ref OnConfigChanged, over the config the instance built
        /// from its inputs (@c mNextConfig).
        void applyConfig(const InstanceConfig &config);

        /// Suffix the names of every GL object this instance owns with
        /// "#index", for an index above 0. The objects are constructed under
        /// their historical names, so their creation log lines carry those;
        /// every later line carries the suffixed one.
        void nameObjects();

        /// The pack half of @ref packLightBlocks, split out so the gate reads
        /// as one branch rather than wrapping forty lines of std140 packing:
        /// @c NeonRectConfig::segmentBoosts into @c mLightBlocks.segment, one
        /// @c vec4(position, invSigma, boost, hasStops) per segment, and
        /// @c NeonRectConfig::arcs into @c mLightBlocks.arc, @c .w the PackArcFlags
        /// bitmask. An upload that repeats the last bytes is skipped and
        /// moves no version (@ref makeEmissionKey).
        void packLightBlockData(const InstanceConfig &config);

        // --- Geometry: the meshes the passes draw ----------------------------
        /// Build @c mGlowMesh, pass 1b's quad - the rect plus the glow's reach,
        /// in scaled rect-local px, with a hole where the glow cannot reach -
        /// and the margins, corner skips and inner reach the shading fades and
        /// skips against (@c mGlowLimits.quadMargin, @c mRingLimits.quadMargin, @c mGlowLimits.cornerSkip,
        /// @c mRingLimits.cornerSkip, @c mGlowInnerReach), plus @c mGlowBounds.
        void setupGeometry(const InstanceConfig &config);

        /// Build @c mFillMesh: the geometry that BOUNDS the opaque
        /// fill, as a rectangular annulus in full-resolution rect-local pixels.
        ///
        /// The fill used to rasterise the whole viewport and let the fragment
        /// shader @c discard everything outside the band. That is the pattern
        /// @ref setupGeometry exists to avoid ("geometry bounds the far region
        /// instead of a per-fragment discard"), and it cost the same whether
        /// the band was 20 px or the entire screen - measurably, a fixed
        /// full-viewport charge on every frame with @c opaqueMode set.
        ///
        /// Builds nothing (@c mFillMesh count 0) whenever the fill's coverage
        /// is 1 at every pixel - @c ALL by definition, and @c BOTH with both
        /// of the fill's cutoffs (@c NeonRectConfig::opaqueInsideCutoff /
        /// @c opaqueOutsideCutoff) disabled by arithmetic (their default state,
        /// so the common way in). Those modes need no bounding geometry either way:
        /// @ref renderFillPass clears for them, and on the rare state where
        /// a clear would not clip like a draw it falls back to the static
        /// fullscreen quad, never to a ring. Both passes ask one shared
        /// predicate so they cannot disagree; see @c FillsWholeViewport.
        void setupFillGeometry(const InstanceConfig &config);

        /// Build the two FULL-RES partition meshes, from one set
        /// of box coordinates: @c mRingMesh, a rectangular annulus over
        /// the edge ring (GetRingWidth either side of the edge, clipped to the
        /// band the glow can still be lit in), which pass 2c re-shades at full
        /// resolution; and @c mBlitMesh, which pass 2b composites the
        /// reduced buffer over - the ring's complement, bounded to where the
        /// glow can be non-zero (its lit band and its fade margin), and so
        /// possibly empty.
        ///
        /// The two share their boundary vertices bit for bit, so the rasteriser
        /// gives every pixel to at most one of them - both composite
        /// premultiplied-over, and a pixel drawn by both would composite twice.
        /// It also builds the gather pass's quad (@c mGatherMesh), and records
        /// the ring's and the gather quad's boxes (@c mRingBounds,
        /// @c mGatherBounds). Reads
        /// @c mGlowLimits.quadMargin, so it runs after @ref setupGeometry.
        void setupRingGeometry(const InstanceConfig &config);

        // --- Uniform uploads the passes share --------------------------------
        /// The transform and the rect's shape - uMVP, uRectSize,
        /// uCornerRadius - for a program that has them as plain uniforms (the
        /// two field composites) at @p scale.
        /// @pre The program is in use.
        void uploadShapeUniforms(NeonUniforms::Shape &shape, const glm::mat4 &mvp, float scale, const InstanceConfig &config);

        /// Every SHADING uniform the neon programs read, through the handles @p u of
        /// one program, at @p scale, fading against @p limits.quadMargin and
        /// skipping corner arcs past @p limits.cornerSkip (px in the same space,
        /// both). One copy for every program built from neon.frag, so the
        /// variants cannot drift apart in what they are told. uGlowSide and
        /// uGlowSideSoftness go to the field bake too: their only readers are
        /// the cut after the bake's return and the culls the bake does not make
        /// (V35), so a compiler that removes dead code removes both, and the
        /// bake's handles for them are then null and ignore the write (I63,
        /// UploadEdgeMaskUniforms). Not for neon-gather.frag, which
        /// shades nothing - it takes @ref uploadShapeUniforms alone. The
        /// gather's own inputs - the sample block, the count and the emission
        /// table - are not here: only the gathering programs have them, and
        /// @ref bindGatherInputs binds them. @p blitOwnsCut is true for a pass
        /// the blit composites (pass 1b and its field bake), which leaves the
        /// one-sided cut and the cutoffs to it, false for the edge ring and its
        /// field bake, which apply both after the grade (uBlitOwnsCut).
        /// @pre @p shader is in use.
        ///
        /// The per-rect values go into @p rectBlock (the RectBlock, packed from
        /// the same @ref NeonShadeUniforms and bound at its binding point
        /// here, so each instance rebinds it before each pass); the pass-level
        /// ones (uMVP, uResolutionScale, uBlitOwnsCut) are plain uniforms.
        void uploadNeonUniforms(NeonUniforms::Shade &u, UniformBuffer &rectBlock, const glm::mat4 &mvp, float scale,
                                float huePhase, const ShadeLimits &limits, bool blitOwnsCut,
                                const InstanceConfig &config);

        /// The gather's block: the shape at @p scale and zeros for the rest of
        /// the rect, which neon-gather.frag never reads. Bound here.
        void uploadGatherRect(UniformBuffer &rectBlock, float scale, const InstanceConfig &config);

        /// Bind the gather loop's own inputs - the sample block, the count and
        /// the emission table - for @p shader, which is in use. Only the
        /// gather pass runs the loop, so only it has them: @c mLoopSamplesBlock
        /// at its binding, @c uNumSamples (clamped), and the emission atlas on
        /// texture unit 3 as @c uEmission, with @c uEmissionRow the rect's first row.
        void bindGatherInputs(NeonUniforms::Gather &u, const InstanceConfig &config);

        /// Bind @c mGather.buffer's attachments for @p shader (a neon.frag
        /// program, in use), with @p gatherUV, the map from the pass's vPos
        /// onto the buffer's uv: attachment 0 on texture unit 3 as
        /// @c uGather, attachment 1 - the segments' - on unit 4 as
        /// @c uGatherSeg. With no segments unit 4 gets attachment 0 again,
        /// never read but complete: Apple's driver warns about a sampler bound
        /// to texture 0 whether or not it is read.
        void bindGatherBuffer(NeonUniforms::GatherRead &u, const UVMap &gatherUV);

        // --- The passes, in the order Render runs them -----------------------
        // The order is the frame's (docs/pages/neon-shader-outputs.html), and the
        // .cpp defines them in the same order - keep the three in step. The
        // data dependency is the real contract: pass 0 bakes the
        // table the gather reads, pass 1a's gather buffer is what pass 1b and
        // pass 2c shade from, pass 2a's fill must land before pass 2b
        // composites the glow over it. 2b and 2c cover disjoint areas, so
        // their order between themselves is free. Every offscreen pass (0, 0b,
        // 1a, 1b, and the fields' bakes) runs first, then everything on the
        // caller's framebuffer, so that target is drawn in one unbroken run.

        // STATE OWNERSHIP. Every pass applies the WHOLE PipelineState it draws
        // under through the frame's GLState (offscreen passes Opaque; the
        // composites applyCompositeState), so no pass depends on an earlier
        // one's leftover state and nothing here reads the host's.
        // A pass owns its shader, and a pass that RETARGETS the framebuffer
        // restores it (an excursion, unlike a mode). Preconditions each pass
        // relies on are stated in its @pre below.
        //
        // The passes take the pieces of the frame transform they actually use.
        // @ref RenderOffscreen derives them once, in SCALED space, so the gather quad
        // and the sample positions agree; the opaque fill is the exception and
        // takes the viewport height, since it always draws at full resolution
        // on the caller's framebuffer.

        /// Pass 0 is @ref DrawEmissionSlice: it bakes the fragment-invariant
        /// half of the gather into this rect's rows of the atlas, at the clamped
        /// sample count so texel i here is sample i in the gather - see
        /// docs/design/emission-prepass.md. It records what it baked
        /// (@c mEmission.cache) on the way out, so @ref isEmissionTableStale
        /// reads a snapshot written by the only thing that ever writes the
        /// slice.

        /// Pass 0b: bake the glow coverage table into @c mGlowCover.buffer -
        /// for each piece of the emitter, the arcs' and the segments' coverage
        /// over that piece's own extent, weighted by the halo's and the bloom's
        /// kernel about a fragment's foot on it (neon-glow-cover.frag, V20 and
        /// V21 in docs/records/review-findings.md).
        /// Retargets the framebuffer and viewport, so it restores both before
        /// returning, and clears both of @c mGlowCover's dirty masks on the
        /// way out. Bakes only the pieces they name, by drawing its quad onto
        /// their rectangles of the table - all of it in one draw when all are
        /// dirty - and, for a piece only one light type dirtied, integrates
        /// that type alone and writes its channels under @c glColorMask,
        /// restoring the host's mask after.
        /// @pre Blending disabled, and the light blocks packed this frame.
        void renderGlowCoverPass(const FrameContext &ctx, const InstanceConfig &config);

        /// Pass 1a: the gather, into @c mGather.buffer (@p texels, at
        /// GetGatherScale), over @c mGatherMesh, drawn through @p mvp - the
        /// gather region's projection from pass 1's scaled rect-local space.
        /// Takes no time:
        /// the loop reads time only through the emission table. Leaves the
        /// buffer bound; @ref RenderOffscreen restores the target.
        /// @pre Blending disabled - the buffer is data.
        /// @return false if the buffer could not be allocated, in which case
        ///         every later glow pass must be skipped.
        bool renderGatherPass(const glm::mat4 &mvp, const glm::ivec2 &texels, float scale, const InstanceConfig &config);

        // P1f and P1c - the shading, factored into a hue-invariant field.
        // On a config whose colour-stop alpha cannot move with time, pass 1b's
        // output is tonemap(col * Fa + segColHue * Fs), with only the gathered
        // hues changing from frame to frame (neon-field.frag; Fs is 0 without
        // segments, and a second channel with them - D3) - the
        // blit applies the cut and the cutoffs after it. So the shading splits
        // in two: 1f bakes Fa once the config has held for a frame, offscreen,
        // after the gather; 1c composites it with the gathered hue in pass 1b's
        // place, into the reduced buffer, under a rotating hue (1.1-2.0x on
        // those frames on an AMD Radeon Pro 5300M, I50) and an intensity
        // animation (I56).

        /// Pass 1f: bake the field into @c mGlowField.buffer, @p texels, drawn
        /// through @p mvp - the projection of the field's region at @p scale, a
        /// window of the reduced buffer's grid, which pass 1c reads it over -
        /// reading the gather through
        /// @p gatherUV, as pass 1b reads it. R16F, Fa alone - RG16F, Fa and Fs,
        /// with segments (GetFieldFormat). Leaves the buffer bound;
        /// @ref RenderOffscreen restores the target.
        /// @pre Blending disabled; pass 1a has run or its buffer is current.
        /// @return false if the buffer could not be allocated - the field is
        ///         then never used.
        bool renderFieldPass(const glm::mat4 &mvp, const glm::ivec2 &texels, const UVMap &gatherUV, float scale,
                             float huePhase, const InstanceConfig &config);

        /// Pass 1b: the neon on the tight glow quad, shaded from the gather
        /// pass's result, so it must run after it - into @c mScaled,
        /// laid out as @p layout and drawn through @p mvp (the GRID's
        /// projection), the quad landing in @p window, in grid texels (see
        /// SharedBuffer::BeginWrite), with
        /// @c mPrograms.shade, reading @c mGather.buffer through @p gatherUV. Clears that
        /// buffer and leaves it bound; @ref RenderOffscreen restores the target
        /// before phase 2.
        /// @pre Blending DISABLED: the buffer was just cleared and the quad
        ///      covers each texel once, so over would only have added zero, for
        ///      a destination read per texel.
        /// @return false if the reduced target could not be allocated, in
        ///         which case nothing was drawn and passes 2b and 2c must be
        ///         skipped too - they would otherwise composite a stale or
        ///         undefined buffer.
        bool renderShadePass(const glm::mat4 &mvp, const ReducedLayout &layout, const glm::ivec4 &window,
                             const UVMap &gatherUV, float huePhase, const InstanceConfig &config);

        /// Pass 1c: in pass 1b's place, the glow quad drawn with
        /// neon-field.frag - the field times the gathered hue, tone-mapped -
        /// into pass 1b's target, @c mScaled as @p layout, sized, bound
        /// and cleared here. The same arguments as @ref renderShadePass; the
        /// field is multiplied by @p gain
        /// (@c LazyBake::Decision::gain).
        /// @pre Blending disabled.
        /// @return false if the reduced buffer could not be allocated.
        bool renderFieldCompositePass(const glm::mat4 &mvp, const ReducedLayout &layout, const glm::ivec4 &window,
                                      const UVMap &gatherUV, float gain, float scale, const InstanceConfig &config);

        // P1r and P2r - the edge ring, factored into a field of its own.
        // The ring is re-shaded on EVERY frame, still frames included: it
        // draws onto the caller's framebuffer, so there is nothing to reuse.
        // Its output is mask * tonemap(col * Fa + segColHue * Fs) - the mask being the one-sided cut and the
        // cutoffs, which the ring applies after its tone map at full
        // resolution, and a function of the pixel's position alone - so it
        // splits like pass 1b's: pass 1r bakes Fa over the ring alone, at full
        // resolution and packed into its four strips (@ref RingFieldLayout),
        // once the config has held for a frame; pass 2r composites it with the
        // gathered hue in pass 2c's place, and multiplies the mask back in.
        // 1.4-1.9x on still frames and 1.2-1.6x on hue frames on an AMD Radeon
        // Pro 5300M, within 1/255 (I52); the mask since I53.

        /// Pass 1r: bake the ring's field into @c mRingField.buffer, laid out
        /// as @c mRingField.layout - the ring's shading uploaded exactly as
        /// @ref renderRingPass uploads it, with the hue at 1, drawn once per
        /// strip through that strip's atlas rows as the viewport and a
        /// projection onto them (transposed for the two side strips) - the
        /// box quad @c mRingField.box, not the ring, so every texel of every
        /// strip is baked. Reads
        /// the gather through the full-res map @p gatherUV. Leaves the buffer
        /// bound; @ref RenderOffscreen restores the target.
        /// @pre Blending disabled; pass 1a has run or its buffer is current.
        /// @return false if the buffer could not be allocated.
        bool renderRingFieldPass(const UVMap &gatherUV, float huePhase, const InstanceConfig &config);

        /// Pass 2a: opaque-mode background fill (its band ring, or a clear), at
        /// FULL resolution on the caller's framebuffer regardless of the
        /// resolution scale - it is a flat shape from an analytic SDF, so
        /// scaling it would only cost it its clean edges. The fragment shader
        /// reads @c gl_FragCoord, so the shape is still derived in window
        /// space - the transform only places the bounding geometry, and the
        /// viewport is what both are expressed in. Caller guards on
        /// @c opaqueMode != NONE.
        ///
        /// Draws @c mFillMesh (the band ring from
        /// @ref setupFillGeometry) for every mode whose coverage is shaped.
        /// A fill that covers every pixel at coverage 1 runs no shader: it is
        /// a scissored @c glClear, bounded by the intersection of the viewport
        /// with the host's own clip (from the state cache). The composite state
        /// has depth and stencil off, so the clear and the quad clip alike.
        void renderFillPass(const FrameContext &ctx, const InstanceConfig &config);

        /// Applies the state every composite onto the caller's framebuffer
        /// draws under: PipelineState::PremultipliedOver, confined to the
        /// host's clip (GLState::OnCaller).
        void applyCompositeState();
        /// Effect-frame triangles into @p mesh as rect-local ones; false when
        /// there is nothing to draw.
        bool uploadFrameVertices(Mesh &mesh, const glm::ivec2 &viewport, const std::vector<float> &vertices);

        /// Pass 2b: bilinear composite of the reduced buffer onto the caller's
        /// framebuffer, AND the one-sided glow cut and the inside/outside
        /// cutoffs, at full resolution, for what pass 1b drew (the ring applies
        /// its own). Covers what can still be lit outside
        /// the edge ring (@c mBlitMesh), which pass 2c draws - and
        /// draws nothing when that is empty.
        ///
        /// The cut lives here rather than in the gather because the gather's
        /// output is upsampled: an edge drawn at resolutionScale is smeared
        /// 1/scale destination pixels each way, across the line as well as
        /// along the lit side. Draws through @p mvp, the full-res transform
        /// @ref Render builds once for this pass and pass 2c together - the
        /// partition depends on both using one matrix, and reads the reduced
        /// buffer through @p scaledUV. @p centerFull is the rect centre in
        /// gl_FragCoord's y-up space, mirrored as @ref renderFillPass mirrors it.
        /// @pre Premultiplied-over blending, and the caller's framebuffer and
        ///      full-resolution viewport are restored.
        void renderBlitPass(const glm::mat4 &mvp, const glm::vec2 &centerFull, const UVMap &scaledUV,
                            const glm::ivec2 &viewportOrigin, const InstanceConfig &config,
                            const SharedBuffer &source, Mesh &mesh);

        /// Pass 2c: the edge ring. Re-shades the ring at FULL resolution with
        /// @c mPrograms.ring, which takes the gather's result from
        /// @c mGather.buffer instead of running the gather - so the filament,
        /// the cut and the cutoffs near the line come out at full resolution,
        /// while the expensive loop ran once, coarsely. Reads it through
        /// @p gatherUV, the gather region's map from full-res rect-local px.
        /// Draws @c mRingMesh, which
        /// shares its edges with what pass 2b drew, through the same @p mvp.
        /// @pre Premultiplied-over blending; the caller's framebuffer and
        ///      full-resolution viewport are restored; pass 1 succeeded.
        void renderRingPass(const glm::mat4 &mvp, const UVMap &gatherUV, float huePhase, const glm::ivec2 &viewportOrigin,
                            const InstanceConfig &config);

        /// Pass 2r: in pass 2c's place, @c mRingMesh drawn through
        /// @p mvp - the matrix the blit drew with, so the partition holds -
        /// with the ring field's composite: the field times @p gain times the
        /// gathered hue, tone-mapped, times the one-sided cut and the cutoffs,
        /// which it takes from @p config as the ring's own shading does.
        /// @pre Premultiplied-over blending; the caller's framebuffer and
        ///      full-resolution viewport are restored.
        void renderRingFieldCompositePass(const glm::mat4 &mvp, const UVMap &gatherUV, float gain,
                                          const glm::ivec2 &viewportOrigin, const InstanceConfig &config);
    };
}

#endif
