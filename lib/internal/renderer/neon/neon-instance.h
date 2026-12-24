#ifndef _EDGE_LIGHTING_NEON_INSTANCE_H_
#define _EDGE_LIGHTING_NEON_INSTANCE_H_

#include "renderer/base-renderer.h"
#include "renderer/neon/neon-rect-state.h"
#include <memory>
#include <string>

namespace EdgeLighting
{
    /// One neon rect: its state (the base, @ref NeonRectState) and what moves
    /// it - the lifecycle, the config change and each frame's decisions. The CPU
    /// inputs and the geometry (@ref NeonInputs) and the GL passes
    /// (@ref NeonPasses) are free functions over that state; @ref NeonRenderer
    /// owns the instances and what they share (@ref NeonPrograms, the emission
    /// atlas, the shared buffer's registration).
    ///
    /// How a rect's glow is drawn - the gather at its own coarse scale, the
    /// shading into the reduced buffer, the blit and the full-resolution edge
    /// ring, the two fields, the coverage table - is docs/pages/cpp-design.html
    /// (sections 09 to 11) and Part 6 of docs/guides/neon-onboarding-guide.md;
    /// what the shaders compute is docs/pages/neon-renderer-reference.html.
    ///
    /// The contracts a change has to keep:
    ///   - the reduced buffer (@c mScaled) is the neon's shared buffer while this
    ///     is the only rect drawing: the neon at the resolution scale, filament
    ///     included, premultiplied, tone-mapped, undithered, over the whole
    ///     viewport, with no fill and NOT the cut or the cutoffs (the blit applies
    ///     those at full resolution from the BLIT_SIDE_GUARD_PX /
    ///     BLIT_CUTOFF_GUARD_PX of glow kept past them). With two or more rects
    ///     drawing it is a window of the viewport's grid
    ///     (@ref NeonLayerInputs::regionBuffers) and NeonRenderer's combined
    ///     buffer carries the contract. Ready at the end of @ref RenderOffscreen
    ///     on every frame that draws the glow; not ready with the layer off,
    ///     @c DebugConfig::opaqueOnly or a failed pass; a frame that reuses it
    ///     keeps its version.
    ///   - every pixel-valued uniform is multiplied by the resolution scale; the
    ///     ring takes scale 1.0, and @c uBlitOwnsCut, not the scale, says which
    ///     passes leave the cut and the cutoffs to the blit.
    ///   - programs are built on first use, so a neon.frag that fails to compile
    ///     fails no call: the frame draws the fill alone.
    ///   - the one debug field read here is @c DebugConfig::opaqueOnly, which
    ///     picks the passes; the overlays are @ref DebugRenderer's.
    class NeonInstance : public NeonRectState
    {
    public:
        /// Makes no GL call: the meshes, uniform buffers and LUT textures create
        /// their names on first use (I115). Builds no program and allocates no
        /// buffer: see @ref Initialize.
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

        /// Declares the meshes' vertex format and builds the CPU-side inputs and
        /// the geometry from the config the last @ref OnConfigChanged stored. The
        /// emission table is two rows of the renderer's atlas, and the emission
        /// program and the NDC quad are @ref NeonRenderer::Initialize's; every
        /// other program is built on first use.
        /// @return true; a bool for the renderer's failure path.
        bool Initialize();

        /// The context was lost: forget everything this rect remembers having
        /// built, drawn or uploaded, so the frames after the restore take the
        /// paths a fresh rect takes. Makes no GL call; the wrappers have
        /// already forgotten their names. See @ref BaseRenderer::OnContextLost.
        void OnContextLost();

        /// Per-frame bookkeeping before @ref Render; draws nothing. Advances the hue
        /// phase (@c mHuePhase) every frame, so a rate that moves while the layer is
        /// off is integrated as it moved; evaluates the colour ring's cross-fade at
        /// the clock's time (an upload re-keys the emission table); and releases the
        /// glow coverage table once unread for GLOW_COVER_RELEASE_SECONDS of
        /// @c wallDeltaTime - here, since @ref Render must not delete a framebuffer.
        void Update(const FrameContext &ctx);

        /// Phase 1: every offscreen pass, each only when its key misses - the
        /// emission table (P0), the coverage table (P0b), the gather (P1a), the
        /// glow's field bake (P1f), the reduced buffer shaded (P1b) or composited
        /// from the field (P1c), the ring's field bake (P1r). A frame where nothing
        /// they read moved draws none of them. Marks @c mScaled ready or not and
        /// records in @c mFrame what @ref Render needs. Each pass applies
        /// PipelineState::Opaque, and the framebuffer and viewport it was handed are
        /// restored. PrepareOffscreen and the Render*Stage functions in turn.
        /// @pre As @ref Render's.
        void RenderOffscreen(const FrameContext &ctx);

        /// Stage 0, CPU only: the decisions - which passes are stale, the
        /// regions, the fields' schedules - and the light blocks packed. Draws
        /// nothing and changes no framebuffer.
        void PrepareOffscreen(const FrameContext &ctx);

        /// Phase 2, onto the caller's framebuffer under
        /// PipelineState::PremultipliedOver within the host's clip: the opaque fill
        /// (P2a), the blit (P2b), the edge ring shaded (P2c) or from its field
        /// (P2r), from what @ref RenderOffscreen left in @c mFrame - which it runs
        /// first when no RenderOffscreen came for this viewport. The fill alone with
        /// @c DebugConfig::opaqueOnly or after a failed program; nothing with the
        /// layer off.
        /// @pre The target and viewport @p ctx names are bound (see
        ///      @ref BaseRenderer::Render), and @ref OnConfigChanged has run for any
        ///      change to the config.
        void Render(const FrameContext &ctx);

        /// The composited configuration changed. Builds the config the passes read
        /// (@c mCurrentConfig: @p rect drawn on @p shape, the layer's scale, the
        /// effective enable - layer, rect and shape - and @c OpaqueMode::ALL read as
        /// NONE unless @c layer.fillAllAllowed, logged once per demotion) and
        /// compares it with the last, so a change to another rect or layer finds
        /// nothing moved (I47). Rebuilds only what moved - the loop samples, the glow
        /// quad and the ring / blit / gather meshes, the fill's band, the LUTs - and
        /// marks the light blocks and the coverage table's pieces dirty for the next
        /// frame. Clears no pass's reuse: each pass's key sees what it reads (D2).
        /// Releases the reduced, gather and coverage buffers when the layer is
        /// disabled, and a field's buffer when the config can no longer use it. May
        /// run more than once between frames, and before @ref Initialize (its
        /// rebuilds wait for @c mInitialized).
        /// @param rect   The rect's config.
        /// @param shape  The shape it is drawn on: geometry, side, softness, enable.
        /// @param layer  The layer-wide inputs.
        void OnConfigChanged(const NeonRectConfig &rect, const Shape &shape, const NeonLayerInputs &layer);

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
        /// Make sure @c mGlowCover.buffer is allocated at the width the config wants
        /// (@c mGlowCover.wantedWidth), in the best format tier the driver gives,
        /// with @c mGlowCover.layout to match; a live table up to two
        /// GLOW_COVER_WIDTH_STEPs wider is kept, so a resizing rect does not
        /// reallocate every frame. Two channels without segments (@p segments
        /// false), four once segments appear, kept after they go. Also moves the
        /// segment table to @c segWantedDirect's mode, allocating @c segBuffer with
        /// the same hysteresis and marking every segment piece dirty when the mode
        /// or that table changes. A fresh allocation sets both dirty masks whole.
        /// Called only on a frame that bakes, so a uniformly lit ring never holds a
        /// table.
        /// @return false only if NO candidate allocates; the frame then draws the
        ///         fill alone, as for a failed program.
        bool ensureGlowCoverBuffer(bool segments);

        // --- A config change, and the GL objects' names ----------------------
        /// The body of @ref OnConfigChanged, over the config the instance built
        /// from its inputs (@c mNextConfig).
        void applyConfig(const InstanceConfig &config);

        /// Suffix the names of every GL object this instance owns with
        /// "#index", for an index above 0. The objects are constructed under
        /// their historical names, so their creation log lines carry those;
        /// every later line carries the suffixed one.
        void nameObjects();
    };
}

#endif
