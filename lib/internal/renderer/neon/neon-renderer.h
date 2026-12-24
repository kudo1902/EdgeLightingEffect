#ifndef _EDGE_LIGHTING_NEON_RENDERER_H_
#define _EDGE_LIGHTING_NEON_RENDERER_H_

#include "buffer/shared-buffer.h"
#include "gl/pass-key.h"
#include "gl/framebuffer.h"
#include "gl/uniform-buffer.h"
#include "renderer/base-renderer.h"
#include "renderer/neon/neon-batch-block.h"
#include "renderer/neon/neon-instance.h"
#include "renderer/neon/neon-programs.h"
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace EdgeLighting
{
    /// The neon layer: the frame loop over one or more neon rects, and what
    /// does not depend on a rect.
    ///
    /// What one rect is - its tables, buffers, meshes, skip keys and passes,
    /// and the whole account of how its glow is drawn - lives in
    /// @ref NeonInstance, whose class documentation is the one to read. This
    /// class owns what every rect shares:
    ///   - @ref NeonPrograms - the twelve programs, the record of which failed
    ///     to build, and the NDC quad: built once, on first use, and handed to
    ///     each instance by reference;
    ///   - the instances themselves, one per rect of @ref NeonConfig::rects
    ///     (at most @ref MAX_NEON_RECTS; always at least one, which is
    ///     disabled while @c rects is empty - D10), created and released here as the count
    ///     changes - rect @c i is instance @c i, its identity being its index
    ///     - and destroyed before the programs they draw with;
    ///   - the neon's shared buffer (@ref SharedBufferId::NEON): the one
    ///     enabled rect's own reduced buffer, or - with two or more drawing -
    ///     the combined buffer this class draws from theirs (see below);
    ///   - the verification bypass mask (@ref SetBypass), forwarded to every
    ///     instance.
    ///
    /// Every @ref BaseRenderer entry point forwards to the instances in order,
    /// with the effect's own two-phase frame unchanged: every instance's
    /// @ref RenderOffscreen before any instance's @ref Render. In
    /// @ref Render the rects are drawn back to front - index 0 first - each
    /// its fill, blit and ring, premultiplied over what is already there, so a
    /// rect is a complete glow composited over the ones behind it.
    ///
    /// The renderer is where the whole @ref Config is narrowed to what an
    /// instance may read: @ref OnConfigChanged hands each instance its own
    /// @ref NeonRectConfig (geometry included) and the layer-wide inputs
    /// (@ref NeonLayerInputs: the layer switch, the resolution scale, the
    /// debug opaque-only flag), nothing else. There is no config validation
    /// layer in the library, so the cap on the rect count is applied here:
    /// rects past @ref MAX_NEON_RECTS are ignored and the clamp is logged
    /// once per change of the configured count.
    ///
    /// The shared buffer (@ref SharedBufferId::NEON) keeps its contract - the
    /// neon as the frame shows it at the resolution scale, premultiplied,
    /// tone-mapped, undithered, whole viewport, no fill, no cut and no
    /// cutoffs - and holds EVERY enabled rect, back to front, premultiplied
    /// over. The blits cannot read it (the cut and the cutoffs are per rect
    /// and applied at full resolution), so each instance keeps its own
    /// reduced buffer and the shared one is built from them:
    ///   - exactly one rect drawing: that instance's own reduced buffer is
    ///     registered - whichever index it has - and nothing is drawn or
    ///     allocated for it;
    ///   - two or more: each instance's own buffer is then only a window of
    ///     the viewport grid (@ref NeonLayerInputs::regionBuffers, derived in
    ///     @ref OnConfigChanged from the rects that will draw), and
    ///     @c neon-combine.frag copies each one's write window, through its
    ///     origin on the grid, into a separate viewport-wide combined buffer, in @ref RenderOffscreen after
    ///     every instance's own and before any @ref Render, and only when an
    ///     instance's buffer version moved, the set or order of rects
    ///     drawing changed or the viewport did (@ref NeonBypass::COMBINE
    ///     redraws it every frame, for verification);
    ///   - none drawing: not ready.
    /// Past NEON_BATCH_RECTS drawing rects the shared buffer is the backmost
    /// ones' sum with each later rect's buffer over it (@c mWithOver).
    /// Moving between the first two re-registers the slot (and logs it).
    ///
    /// Debug overlays (LUT strip, colour-stop markers) are NOT here - they are
    /// a separate layer, @ref DebugRenderer, driven by @ref DebugConfig.
    class NeonRenderer : public BaseRenderer
    {
    public:
        /// Creates the instances - and with them the GL objects their meshes,
        /// uniform buffers and LUT textures need - so a GL context must be
        /// current. Builds no program and allocates no buffer: see
        /// @ref Initialize.
        NeonRenderer();
        /// Gives the shared buffer's slot back, then releases every GL object
        /// through the RAII wrappers; the context they were created in must be
        /// current. A reader that still holds the buffer finds it not ready,
        /// never dangling.
        virtual ~NeonRenderer();

        /// Builds the one program every frame uses (the emission pre-pass),
        /// initialises each instance (the emission table, the meshes' vertex
        /// format, the CPU-side inputs and geometry from the config the last
        /// @ref OnConfigChanged stored), uploads the NDC quad and claims
        /// @ref SharedBufferId::NEON for instance 0's reduced buffer in the
        /// effect's registry. Refused (a second neon in one effect), the
        /// buffer stays the instance's own.
        ///
        /// Every other program is built on the first frame that needs it, so
        /// a @c neon.frag that fails to compile does not fail this call: the
        /// frame then draws the fill alone (see @ref NeonPrograms).
        /// @return false if the emission program fails to build, or no format
        ///         for an emission table allocates.
        virtual bool Initialize() override;

        /// The registry step of Initialize: claim SharedBufferId::NEON in the
        /// registry the effect handed this renderer, giving back a claim held in
        /// a registry it no longer has. Public so a CPU test reaches it without
        /// the GL the rest of Initialize needs; nothing else should call it.
        void ClaimSharedSlot();

        /// Per-frame bookkeeping, before @ref Render, for every instance; see
        /// @ref NeonInstance::Update.
        virtual void Update(const FrameContext &ctx) override;

        /// Phase 1 of the neon's frame, for every instance; see
        /// @ref NeonInstance::RenderOffscreen. Then the shared buffer: which
        /// buffer is registered, and with two or more rects drawing, the
        /// combine pass. Restores the framebuffer and
        /// viewport it was handed; every pass applies its own whole GL state.
        virtual void RenderOffscreen(const FrameContext &ctx) override;

        /// Phase 2 of the neon's frame, onto the caller's framebuffer,
        /// premultiplied over, for every instance; see
        /// @ref NeonInstance::Render for the passes and the GL state the host
        /// has to supply.
        virtual void Render(const FrameContext &ctx) override;

        /// The composited configuration changed. Creates or releases instances
        /// to match the configured rect count (a new one is initialised at
        /// once if the renderer is), then hands every instance its own pair
        /// and the layer inputs; each records what moved and rebuilds only
        /// what that feeds - see @ref NeonInstance::OnConfigChanged. Can run
        /// before @ref Initialize.
        virtual void OnConfigChanged(const Config &config) override;
        virtual void OnContextLost() override;
        virtual bool OnContextRestored() override;

        /// @return the id of @ref RendererLayer::NEON.
        virtual RendererId GetRendererId() const override { return ToId(RendererLayer::NEON); }

        /// Bypass the skips and reuses @p mask names (bits of @ref NeonBypass)
        /// from the next frame on, in every instance - a verification hook;
        /// see @ref NeonBypass. @ref NeonBypass::REBUILD acts in
        /// @ref OnConfigChanged, so on the next config change. The
        /// @ref NeonBypass::SHORTCUTS bits (GLOW_HOLE, CORNER_SKIP,
        /// PERIMETER_UNREAD, GLOW_COVER_UNREAD) turn off a CPU mirror's
        /// shortcut instead of a skip; they are not in @c ALL, may move
        /// pixels by up to a level, and act where the geometry is built, so
        /// set them before the first config (`neon-scale-check mirrors`).
        void SetBypass(uint32_t mask);
        /// @return The mask @ref SetBypass last set; 0 by default.
        uint32_t GetBypass() const { return mBypass; }

    private:
        // --- Shared by every rect --------------------------------------------
        /// The programs and the NDC quad every instance draws with. Declared
        /// BEFORE the instances, which hold a reference to it and so must be
        /// destroyed first.
        NeonPrograms mPrograms;

        /// Every rect's emission table, two rows each, in one texture; see
        /// NeonDetail::EmissionAtlas. Allocated in Initialize, released with
        /// the renderer, and declared BEFORE the instances, which hold a
        /// reference to it.
        NeonDetail::EmissionAtlas mEmissionAtlas;

        /// The skips and reuses to bypass - see @ref NeonBypass. 0 outside
        /// tools/neon-scale-check. Kept here for @ref GetBypass; each instance
        /// holds the same value.
        uint32_t mBypass = 0;

        /// The effect's registry accepted a buffer as SharedBufferId::NEON,
        /// so the destructor gives the slot back (@c mRegistered).
        bool mScaledShared = false;

        /// The registry that claim is in. Kept, not read from the base class,
        /// because the effect clears the base class's pointer when it dies
        /// while the host holds this renderer: the claim is then in a registry
        /// this renderer no longer reaches, and Initialize in the next effect
        /// gives it back before claiming the new one (I121).
        std::shared_ptr<SharedBufferRegistry> mClaimRegistry;

        // --- The shared buffer -------------------------------------------------
        /// The viewport-wide buffer two or more rects are combined into.
        /// Allocated by the first combine and released when fewer than two
        /// rects draw.
        std::shared_ptr<SharedBuffer> mCombined;

        /// The buffer the slot holds now: instance buffer or @c mCombined.
        std::shared_ptr<SharedBuffer> mRegistered;

        /// What one frame's combine drew from: each drawing instance's buffer
        /// and its version, in z-order, and the viewport - one PassKey. The
        /// combine runs only when it differs from the last one drawn. A buffer
        /// is named by its id (SharedBuffer::GetId), NOT its address: a rect
        /// removed and added back between two frames destroys its instance and
        /// makes a new one, whose buffer could land at the old one's address
        /// with the same version after one write - and the key matched, so the
        /// combined buffer kept the removed rect where it was. Invalid while
        /// @c mCombined holds nothing.
        PassCache mCombineCache;

        /// One rect's part of the sum, as last resolved.
        typedef struct SummedWindow
        {
            uint64_t id = 0;      ///< SharedBuffer::GetId of the rect's buffer.
            uint64_t version = 0; ///< Its version when it was added.
            glm::ivec4 window{0}; ///< Its write window, grid texels.
        } SummedWindow;

        /// What @c mSum and @c mCombined hold since the last resolve, so that
        /// the next can redraw only where a rect's part changed. Trusted only
        /// while both buffers are still at the versions it left them at: a
        /// combine, a release or anything else that writes one moves its
        /// version.
        typedef struct SummedImage
        {
            bool valid = false;
            glm::ivec2 viewport{0};
            glm::ivec2 grid{0};
            uint64_t sumVersion = 0;
            uint64_t combinedVersion = 0;
            std::vector<SummedWindow> windows;
        } SummedImage;
        SummedImage mSummedImage;
        /// This frame's windows and the boxes to redraw, kept for their capacity.
        std::vector<SummedWindow> mSummedNow;
        std::vector<glm::ivec4> mDirtyBoxes;

        /// A combine has been attempted since the buffer was last released.
        bool mCombinedLive = false;

        // --- The summed glow (two or more rects) -------------------------------
        /// With two or more rects drawing and half float, the glows of the
        /// backmost NEON_BATCH_RECTS of them ADD before
        /// one tone map: each rect's buffer holds its linear emission, they are
        /// summed into @c mSum and graded into @c mCombined, and Render draws
        /// one blit and each rect's ring under exact-weight masks
        /// (neon-batch.glsl). Otherwise each rect composites over the last.
        typedef enum class FrameMode
        {
            OVER,    ///< Each instance's own Render, back to front.
            SUMMED,  ///< Fills, one blit, the rings.
            NO_GLOW  ///< Linear buffers that could not be summed: the fills alone.
        } FrameMode;

        /// The linear sum of the rects' windows, on the viewport grid: half
        /// float only, released with @c mCombined.
        std::shared_ptr<SharedBuffer> mSum;
        /// The summed frame's rects and crossing tiles, built by
        /// @ref prepareBatch and uploaded by renderSummed.
        NeonBatchBlockData mBatch;
        /// The crossing tiles' atlas (RGBA16F). It persists between frames: a
        /// rect's tiles are redrawn only when something they are drawn from
        /// changed (NeonRectState::makeTileKey). Released with @c mCombined.
        Framebuffer mTileAtlas{"NeonRenderer.CrossingAtlas"};
        UniformBuffer mBatchBlock;
        FrameMode mFrameMode = FrameMode::OVER;
        /// The rects of a summed frame, back to front: BatchBlock's order.
        std::vector<NeonInstance *> mSummed;
        /// The drawing rects past the NEON_BATCH_RECTS the sum can read, back
        /// to front; empty on a frame with no sum. Each draws as a rect alone
        /// does, over the summed ones.
        std::vector<NeonInstance *> mOverRects;
        /// With @c mOverRects, the shared buffer: the sum's image with their
        /// buffers composited over it. The sum's image (@c mCombined) cannot
        /// take them itself, since the blit reads it under the summed rects'
        /// masks. Released whenever it is not the shared buffer.
        std::shared_ptr<SharedBuffer> mWithOver;
        PassCache mWithOverCache;
        bool mWithOverLive = false;
        /// Two or more rects draw (OnConfigChanged), so a sum is wanted.
        int mDrawingRects = 0;
        /// The driver could not hold linear light (no half float): over
        /// compositing until the context is replaced. Logged once.
        bool mSumRefused = false;

        /// Refuse the summed glow from the next frame on, saying why.
        void refuseSum(const char *why);
        /// Fill @c mBatch from the summed rects and draw its crossing tiles
        /// into @c mTileAtlas. Without an atlas the block carries no tiles and
        /// the rings read the windows there.
        void prepareBatch(const FrameContext &ctx);
        /// Add @p ready's linear windows into @c mSum and tone-map that into
        /// @c mCombined. False if a buffer could not be allocated.
        bool renderResolvePass(const FrameContext &ctx, const std::vector<NeonInstance *> &ready);
        bool isOverRect(const NeonInstance *instance) const;
        /// Make @c mWithOver from @c mCombined and @p over's buffers.
        void renderWithOverPass(const FrameContext &ctx, const std::vector<NeonInstance *> &over);
        void releaseWithOver();
        /// Copy @p w (grid texels) of @p source into the bound grid-wide
        /// buffer; the combine program is in use.
        void drawWindow(SharedBuffer &source, const glm::ivec4 &w);
        /// Draw each of @p ready's write windows, texel for texel, into the
        /// bound grid-wide buffer under the blend already applied.
        /// With @p clip (grid texels), only the part of each window inside it.
        void drawWindows(const std::vector<NeonInstance *> &ready, const glm::ivec4 *clip = nullptr);
        /// Fill @c mDirtyBoxes with disjoint boxes holding every texel where
        /// @c mSummedNow and the last resolve's windows may differ: the old and
        /// new window of each rect that changed, appeared or left.
        void findDirtyBoxes();
        /// Sum and tone-map @c mDirtyBoxes alone. False, having drawn nothing,
        /// when the kept image cannot be updated.
        bool updateSummed(const FrameContext &ctx, const std::vector<NeonInstance *> &ready, const glm::ivec4 &bounds);
        /// No crossing tile in the atlas can be trusted.
        void invalidateTiles();
        /// Phase 2 of a summed frame: the summed rects' fills, the one blit,
        /// their rings.
        void renderSummed(const FrameContext &ctx);

        /// @ref RenderOffscreen has run for this frame (and its viewport),
        /// so @ref Render need not: it is what a host that calls Render
        /// alone relies on.
        bool mOffscreenDone = false;
        glm::ivec2 mOffscreenViewport{0};

        /// Choose the shared buffer for this frame and make it hold the
        /// frame: see the class note. Run after every instance's
        /// RenderOffscreen.
        void updateSharedBuffer(const FrameContext &ctx);

        /// Point the registry slot at @p buffer, logging a change once.
        void registerShared(const std::shared_ptr<SharedBuffer> &buffer);

        /// Give the NEON slot back to the registry that holds the claim, if any.
        void releaseSlot();

        /// Draw @p ready's buffers into @c mCombined, back to front,
        /// premultiplied over. Restores the framebuffer, viewport, scissor
        /// and blend state it was handed. False if it could not draw.
        bool renderCombinePass(const FrameContext &ctx, const std::vector<NeonInstance *> &ready);

        /// @ref Initialize has succeeded: an instance created after it is
        /// initialised on creation.
        bool mInitialized = false;

        /// The rect count the host last configured, so the clamp to
        /// @ref MAX_NEON_RECTS logs once per change rather than per call.
        int mLoggedRectCount = 0;

        /// More than NEON_BATCH_RECTS rects drew at the last change, so that
        /// crossing the count logs once.
        bool mLoggedPastSum = false;

        /// Whether a rect named a shape id no shape carries at the last change, so
        /// the fallback to the first shape logs once per change.
        bool mLoggedDanglingShape = false;

        /// The instance count whose last build failed, 0 for none: not retried
        /// until the wanted count changes or the context is lost (I117; see
        /// ShouldRetryInstances).
        int mFailedInstanceCount = 0;

        /// Bring @c mInstances to @p count, creating or releasing at the end.
        /// A created instance is handed its config first (so its first
        /// @c Initialize builds from it) and initialised if the renderer is.
        void resizeInstances(int count);

        // --- One per rect ------------------------------------------------------
        /// The rects, in z-order - index 0 is the backmost. Never empty:
        /// instance 0 is the first rect, the whole of the old single-rect
        /// renderer. Owned through @c unique_ptr because an instance holds a
        /// reference to @c mPrograms and move-only GL members, so it is
        /// neither copyable nor assignable, and a container of them must not
        /// move them as it grows.
        std::vector<std::unique_ptr<NeonInstance>> mInstances;
    };
}

#endif
