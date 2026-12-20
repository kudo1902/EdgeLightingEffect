#ifndef _EDGE_LIGHTING_EDGE_LIGHTING_H_
#define _EDGE_LIGHTING_EDGE_LIGHTING_H_

#include "core/config.h"
#include "animation/clock.h"
#include "animation/animation.h"
#include "renderer/base-renderer.h"
#include "core/shared-buffer-registry.h"
#include "core/gl-context.h"
#include <vector>
#include <memory>

namespace EdgeLighting
{
    class AnimationManager;
    class GLState;

    /// @brief Top-level orchestrator for the edge-lighting effect.
    ///
    /// Owns:
    /// - a base @ref Config (authored - what @ref SetConfig writes),
    /// - an active @ref Config (base + animation overlays - what renderers see),
    /// - a time @ref Clock, and
    /// - an internal @ref AnimationManager plus a vector of renderers.
    ///
    /// ## Config split
    ///
    /// Callers write to the base config via @ref SetConfig / @ref GetConfig -
    /// this is the authored / slider-driven value. Each @ref Update ticks
    /// the clock, advances every attached animation by the clock delta,
    /// then rebuilds the active config as base + overlay and hands it to
    /// the renderers. Read the composited value with @ref GetActiveConfig
    /// (useful for UI slider hints that follow animated values).
    ///
    /// ## Animation policy
    ///
    /// Attach animations to the effect via @ref Attach - the manager owns
    /// the run loop, states, and end-action dispatch. Modulator composition
    /// (oscillators / easing / sequences) still lives outside in the
    /// @ref Modulator family; @ref FieldBoundAnimation binds them to channels
    /// of the field table (the recipes of animation-recipes.h, @ref MakeIntensityPulse,
    /// @ref MakeArcWipe, ..., return one) and writes them into @ref Config.
    ///
    /// ## Shared buffers
    ///
    /// Layers composite by blending onto the caller's framebuffer, and that
    /// is all most of them see of each other. A layer that already draws an
    /// offscreen buffer can also SHARE it with the other renderers - the
    /// neon's reduced buffer, @ref SharedBufferId::NEON - through the effect's
    /// @ref SharedBufferRegistry, which every registered renderer holds
    /// (@ref BaseRenderer::GetSharedBufferRegistry). Nothing is drawn for a reader:
    /// the producer's @ref SharedBuffer is the buffer it renders anyway, ready
    /// once its offscreen phase has run - and @ref Render runs every layer's
    /// offscreen phase before any layer composites, so a reader sees this
    /// frame's image wherever it sits in the order. Internal to the renderers
    /// - the host neither sees nor needs it.
    class EdgeLightingEffect
    {
    public:
        EdgeLightingEffect();
        ~EdgeLightingEffect();

        /// @brief Initialise all registered renderers.
        ///
        /// A renderer that fails is logged and dropped from the list, so the
        /// rest of the effect still runs.
        ///
        /// Call this ONCE. There is no per-renderer guard, so a second call
        /// re-initialises every renderer already in the list: recompiling its
        /// shaders and reallocating every GL object it owns. Nothing leaks
        /// (the wrappers are RAII), but nothing is saved either. Renderers
        /// registered after this point do not need a second call - @ref
        /// AddRenderer initialises them on the spot.
        ///
        /// @returns false if any renderer failed to initialise.
        bool Initialize();

        /// @brief The layers whose @ref BaseRenderer::Initialize returned false,
        ///        in attempt order: @ref Initialize clears the list and refills
        ///        it, and an @ref AddRenderer after Initialize appends to it.
        ///        Refusals (unregistered or duplicate id) are not failures of a
        ///        layer and are not listed; neither is a lazily built shader
        ///        that fails at its first draw (that one is only logged).
        const std::vector<RendererId> &GetFailedLayers() const;

        /// @brief Advance animation time and propagate updates to renderers.
        /// @param deltaTime Seconds since the last frame.
        void Update(float deltaTime);

        /// @brief Render all active renderers in registration order, in two
        ///        phases: every renderer's offscreen work
        ///        (BaseRenderer::RenderOffscreen), then every renderer's
        ///        composite (BaseRenderer::Render).
        /// @param viewportWidth  Current framebuffer width in pixels.
        /// @param viewportHeight Current framebuffer height in pixels.
        ///
        /// Draws into the framebuffer currently bound, with the effect's
        /// frame at that target's origin: it queries the bound framebuffer
        /// ONCE and forwards to the overload below. It also SETS the viewport
        /// to (0, 0, @p viewportWidth, @p viewportHeight), so a host that kept
        /// another viewport sees it replaced.
        void Render(int viewportWidth, int viewportHeight);

        /// @brief As @ref Render(int, int), but into a named target: the
        ///        effect's frame is the rectangle @p size px at @p origin
        ///        (window px, y up, of the effect's (0, 0)) of framebuffer
        ///        @p targetFbo, which lets a host draw it into part of a larger
        ///        target - a panel of its window.
        ///
        /// Binds @p targetFbo and sets the viewport to that rectangle, draws
        /// every layer into it and leaves both bound. Every shader that reads
        /// a window position subtracts @p origin, so the frame is the one a
        /// whole target at origin 0 draws, pixel for pixel. The viewport clips
        /// the draw, so nothing outside the rectangle is touched; the host's
        /// scissor, blend, cull and write-mask state stay the host's (the
        /// effect installs no scissor of its own).
        /// @param targetFbo GL framebuffer name (0 = the default framebuffer).
        /// @param origin    Bottom-left of the effect's frame in the target, px.
        /// @param size      The effect's frame size, px.
        void Render(uint32_t targetFbo, const glm::ivec2 &origin, const glm::ivec2 &size);

        /// @brief The host's GL context was lost, or destroyed and replaced.
        ///        Call it with NO context current, or a dead one.
        ///
        /// Makes no GL call whatever: every GL object the effect owns died with
        /// the context, and a delete of one of its names would land on a live
        /// object of the next context that reuses the number. It declares every
        /// name of the library stale (@ref GLContext::Lost - so every wrapper
        /// forgets, never deletes, even from a destructor, and an effect
        /// destroyed after this call and never restored makes no GL call
        /// either), tells every renderer (@ref BaseRenderer::OnContextLost) to
        /// forget what it remembers having built, and forgets the GL state
        /// cache. The neon's shared buffer reads not ready.
        ///
        /// Until @ref OnContextRestored the effect is inert: @ref Update and
        /// both @ref Render overloads return at once, touching neither GL nor
        /// the clock (no frame happens while the context is gone, so none of
        /// the effect's time passes). A host that keeps its frame loop running
        /// therefore needs no guard of its own. The refusal is logged once.
        ///
        /// While lost, @ref SetConfig, @ref Attach, @ref Detach and
        /// @ref SetLayerOrder still work and make no GL call; the config is
        /// kept and handed to every renderer, rebuild gates open, by
        /// @ref OnContextRestored. @ref Initialize, @ref AddRenderer (both
        /// overloads) and a late renderer's Initialize are REFUSED (logged,
        /// last error set, nothing added) because they create GL objects.
        ///
        /// Calling it again before the restore is harmless.
        ///
        /// @par Ordering
        /// Call it BEFORE any GL object is created in the new context, and
        /// before the GL thread's next library call (it must happen-before
        /// it). The generation it bumps is what tells a name from the old
        /// context from one of the new: an object the library makes first and
        /// is told about after is declared stale and leaked (forgotten, never
        /// deleted), and the effect is rebuilt over it.
        ///
        /// @par Limit: process-global
        /// The library keeps ONE context generation for the whole process, so
        /// a host with several effects on several contexts that loses one
        /// should call this on EVERY effect (and restore every one). An effect
        /// that is not told is not left broken: it notices at its next
        /// @ref Update or @ref Render that the generation moved and rebuilds
        /// itself (what OnContextLost followed by OnContextRestored does,
        /// without bumping the generation again). The static library and
        /// @c libedge-lighting-c.dylib each hold their OWN generation; an
        /// effect is told through the one it was made in.
        ///
        /// C++ only: the C ABI has no mirror of it.
        void OnContextLost();

        /// @brief A new context is current: rebuild what @ref OnContextLost
        ///        forgot. Call it once the host's new context is made current.
        ///
        /// Every renderer remakes its GL objects (@ref BaseRenderer::OnContextRestored)
        /// and is then handed the active config again with every rebuild gate
        /// open, so LUTs, light blocks, meshes and tables are uploaded afresh.
        /// The frames after it are what a FRESH effect with the same config and
        /// clock time draws. A layer that cannot be rebuilt is removed from the
        /// order, as in @ref Initialize, and listed in @ref GetFailedLayers
        /// (which this call clears first).
        /// An effect that was never @ref Initialize d only clears the lost
        /// state and receives its config: no renderer is initialised early.
        /// @return false if any layer failed. A call with no loss before it
        ///         does nothing and returns true.
        ///
        /// C++ only: the C ABI has no mirror of it.
        bool OnContextRestored();

        /// @brief Whether @ref Render gives the host's GL fixed-function state
        ///        back (default true).
        ///
        /// Every draw the effect makes applies the whole state it needs (a
        /// @ref PipelineState: blend, colour mask, culling, depth, stencil,
        /// scissor), so a host's state is never a precondition. With this on,
        /// @ref Render reads that state once on entry (about 16 glGet /
        /// glIsEnabled calls) and sets back exactly what it read on exit,
        /// so the host's next draw finds its own state, not the effect's.
        /// With it off nothing is read or restored - saving those calls - and
        /// the host finds whatever the last layer left; the effect still
        /// applies every field of every state it needs, so the frame is the
        /// same. The one thing it reads either way is the host's SCISSOR
        /// (enable and box): a draw onto the caller's framebuffer is clipped
        /// by it, so a host can confine the effect to a panel.
        ///
        /// With it off the host must set its own state every frame: the frame
        /// can leave any of it as a layer last applied it - the scissor off, for
        /// one, on an @c opaqueOnly frame with @c OpaqueMode::NONE, which draws
        /// no composite - so a host that relies on a state surviving the call
        /// has to set it again before its next draw.
        ///
        /// Not captured in either case: the program, vertex array, texture
        /// bindings and array buffer. The framebuffer and viewport are
        /// @ref Render's own arguments, as ever.
        ///
        /// C++ only: the C ABI has no mirror of it.
        void SetRestoreHostState(bool restore);
        bool GetRestoreHostState() const { return mRestoreHostState; }

        /// @brief Replace the base configuration and notify all renderers.
        ///
        /// Writes the BASE config, then recomposes and notifies through the
        /// same path @ref Update uses. With animations attached that composite
        /// carries the overlays at their CURRENT values - this frame's advance
        /// happens in the next @ref Update, which recomposes and notifies
        /// again. Callers following the documented Update-then-Render contract
        /// therefore see one notification per frame from Update, and one extra
        /// on frames where they also changed the base mid-animation.
        ///
        /// @param config New base configuration to apply.
        void SetConfig(const Config &config);

        /// @brief The base (authored) configuration.
        const Config &GetConfig() const;

        /// @brief The active (composited) configuration - base + animation overlays.
        const Config &GetActiveConfig() const;

        /// @brief Attach a standalone animation to be advanced and composited
        ///        each @ref Update. Ignores null and duplicates.
        void Attach(const AnimationPtr &animation);

        /// @brief Detach a previously attached animation (by identity).
        /// @return true if it was attached and removed.
        bool Detach(const AnimationPtr &animation);

        /// @brief The animation manager (attach list + broadcast control).
        AnimationManager &GetAnimationManager();
        const AnimationManager &GetAnimationManager() const;

        /// @brief Register a renderer to be updated and rendered each frame.
        ///
        /// Renderers registered AFTER @ref Initialize are initialised on the
        /// spot, so a late registration is not left with no shaders and a
        /// @c Render that draws with program 0. One that fails to initialise is
        /// not added. Before @ref Initialize this just records the renderer, as
        /// it always did.
        ///
        /// Either way the renderer is handed the current active config
        /// immediately, so its first frame is not a blank one.
        ///
        /// Refused (logged, nothing added) if the renderer's
        /// @ref BaseRenderer::GetRendererId is NONE or not registered, or
        /// another renderer already holds it, or the renderer already belongs to
        /// an effect (this one or another; it is free again once that effect is
        /// destroyed), or the call comes from inside a renderer callback of this
        /// effect (see @ref BaseRenderer).
        ///
        /// @param renderer Shared pointer to a @ref BaseRenderer subclass.
        /// @return true if the renderer was added.
        bool AddRenderer(std::shared_ptr<BaseRenderer> renderer);

        /// @brief The registered renderers, in compositing order (first drawn
        ///        first, so the last one sits on top).
        ///
        /// Reflects what @ref Initialize left behind: a renderer that failed to
        /// initialise has already been dropped from this list.
        const std::vector<std::shared_ptr<BaseRenderer>> &GetRenderers() const;

        /// @brief Re-order the registered renderers without re-initialising any
        ///        of them.
        ///
        /// @p order must be a PERMUTATION of @ref GetRenderers - every
        /// registered renderer exactly once, nothing else. Anything else is
        /// refused and leaves the current order untouched, so this can only
        /// move layers, never add or drop one (use @ref AddRenderer for that).
        ///
        /// Takes effect on the next @ref Render. Nothing else depends on the
        /// order: @ref Update and the config notifications reach every renderer
        /// regardless, and a renderer reads another's output only through the
        /// framebuffer, which is exactly what the order decides - or through a
        /// shared buffer (@ref SharedBufferRegistry), which every layer's offscreen
        /// phase fills before any layer composites, so the order does not
        /// decide which frame a reader sees.
        ///
        /// @returns false (and changes nothing) if @p order is not a
        ///          permutation of the registered renderers.
        bool SetRendererOrder(const std::vector<std::shared_ptr<BaseRenderer>> &order);

        /// @name Layers
        ///
        /// The same list addressed by @ref RendererId instead of by pointer,
        /// so a host can build and reorder the stack without holding on to the
        /// renderers. Every order here is BOTTOM FIRST. The ids are the ones
        /// of @ref RendererRegistry: a built-in's is its @ref RendererLayer
        /// bit, a host's own renderer has one from @c Register / @c AllocateId.
        /// The layer calls cover every registered renderer, customs included,
        /// as ONE permutation.
        ///@{

        /// The default compositing order, bottom first: neon, droplets, lens
        /// flare, spotlight, debug (the registry's built-in order). The debug
        /// overlays go last because they annotate the layers under them.
        static std::vector<RendererId> GetDefaultLayerOrder();

        /// Whether @p order is a well-formed layer list: every entry a
        /// registered id, none repeated. Logs the first problem.
        static bool IsValidLayerList(const std::vector<RendererId> &order);

        /// Creates the renderer for @p id from @ref RendererRegistry and
        /// registers it through @ref AddRenderer, with the same
        /// initialise-if-late contract.
        /// @returns false if @p id names no renderer with a factory, is
        ///          already registered, or failed to initialise.
        bool AddRenderer(RendererId id);

        /// Convenience for a built-in layer.
        bool AddRenderer(RendererLayer layer) { return AddRenderer(ToId(layer)); }

        /// Every registered renderer's id, bottom first - what @ref Render
        /// draws (a renderer that failed to initialise is absent).
        std::vector<RendererId> GetLayerOrder() const;

        /// Re-orders the renderers. @p order must name every id in
        /// @ref GetLayerOrder exactly once and nothing else; anything else is
        /// refused and changes nothing. Same cost and timing as
        /// @ref SetRendererOrder.
        bool SetLayerOrder(const std::vector<RendererId> &order);

        ///@}

        /// @brief Access the shared clock for play/pause/time control.
        Clock &GetClock();
        const Clock &GetClock() const;

    private:
        /// True (and logs an error) while the effect is walking its renderers:
        /// a call from inside a renderer's Update / Render / OnConfigChanged /
        /// Initialize / context callback would change the list or the config
        /// under that walk, so it is refused (I121).
        bool refuseWhileDispatching(const char *call);

        /// True (and logs once per loss) while the context is lost.
        bool refuseWhileLost(const char *call);

        void refreshActiveConfig();

        /// The loss itself, without the generation bump: every renderer
        /// forgets, the GL state cache forgets, the effect goes inert.
        void loseRenderers();

        /// The restore itself: each renderer remakes its GL objects (an
        /// uninitialised effect has none to make), then every renderer is
        /// handed the latest active config with its rebuild gates open.
        bool restoreRenderers();

        /// A context is current (called from Update, the three-argument Render, SetConfig and
        /// AddRenderer): if the process-global generation moved and this
        /// effect was not told, rebuild as OnContextLost + OnContextRestored.
        void healIfStale();

        /// SetConfig's tail, once the overlay is stripped from the host's copy.
        void setBaseConfig(const Config &config);

        /// What the effect remembers of one neon rect's base colour ring, to
        /// decide whether a stop change starts a cross-fade and from where.
        /// One per rect INDEX, as the renderers' instances are.
        typedef struct RectFade
        {
            std::vector<ColorStop> stops;
            BlendSpace space = BlendSpace::RGB;
            int size = 0;            ///< The clamped ring width the target was baked at.
            std::vector<float> to;   ///< The ring of @c stops: the fade's target.
            ColorTransition overlay; ///< Stamped into the active config until the stops change.
            bool valid = false;      ///< False until a ring has been seen: the first one snaps.
        } RectFade;

        /// Stamp each rect's @c colorTransition into @p config (the composite
        /// about to become active): the one place a cross-fade is started, so
        /// it follows the clock. See @ref ColorTransition.
        void stampColorTransitions(Config &config);

    private:
        Config mBaseConfig;   ///< Authored config - what SetConfig sets.
        Config mActiveConfig; ///< Base + animation overlays - forwarded to renderers.
        /// Scratch the animated composite is built in, held as a member so the
        /// per-frame path does no heap allocation.
        ///
        /// A local `Config active = mBaseConfig;` copy-CONSTRUCTS, which
        /// allocates fresh storage for every vector the config owns - the base
        /// colour stops, both segment pools, the arcs, and each of their own
        /// stop lists. Measured with a global operator new counter and one
        /// animation attached, that was 3 allocations and 3 frees per frame on
        /// the default config and 19 of each at the segment / arc caps, every
        /// frame, forever. Copy-ASSIGNING into a warm member instead reuses the
        /// capacity already there: 0 allocations.
        ///
        /// Not a throughput win - it measured ~1 microsecond a frame on a
        /// desktop allocator, which is nothing next to the GPU frame. It is
        /// here for the targets this library is actually aimed at, where ~1100
        /// malloc/free pairs a second is a fragmentation and jitter source
        /// rather than a cost in cycles.
        ///
        /// @ref refreshActiveConfig SWAPS this with @c mActiveConfig rather
        /// than assigning, which is what keeps the capacity: the scratch comes
        /// back owning the buffers the previous active config held, already the
        /// right size for the next frame's copy.
        Config mScratchConfig;
        Clock mClock;
        float mLastWallDelta = 0.0f; ///< The last Update's raw step, carried in Render's FrameContext.
        /// Clock time the renderers last displayed (the last Update's), the
        /// instant a cross-fade started now begins from: the ring on screen is
        /// the one at this time.
        double mLastUpdateClock = 0.0;
        std::vector<float> mFadeScratch; ///< EvaluateRing's output when only "has it landed" is wanted.
        std::vector<RectFade> mFades; ///< Per rect index; see @ref stampColorTransitions.
        std::unique_ptr<AnimationManager> mAnimationManager;
        /// The layers' shared buffers, handed to every renderer AddRenderer
        /// registers. Shared ownership, because a renderer may outlive the
        /// effect (a host keeps its own pointer) and must not hold a dangling
        /// one.
        std::shared_ptr<SharedBufferRegistry> mSharedBufferRegistry;
        std::vector<std::shared_ptr<BaseRenderer>> mRenderers;
        /// What the library believes the GL fixed-function state is, refreshed
        /// by every Render and handed to the renderers in their FrameContext.
        /// Held by pointer so this header needs no GL loader.
        std::unique_ptr<GLState> mGLState;
        bool mRestoreHostState = true; ///< See @ref SetRestoreHostState.
        /// Set once @ref Initialize has run, so @ref AddRenderer knows whether
        /// a newly registered renderer still has an Initialize coming or has
        /// missed it and must be initialised immediately.
        bool mInitialized = false;
        int mDispatchDepth = 0;          ///< Open calls into renderers; see @ref refuseWhileDispatching.
        bool mContextLost = false;       ///< Between OnContextLost and OnContextRestored: Update and Render do nothing.
        bool mLostRefusalLogged = false; ///< The refusal is logged once per loss.
        uint64_t mSeenGeneration = 0;    ///< GLContext::Generation() this effect last knew of: told, healed or initialised.
        std::vector<RendererId> mFailedLayers; ///< See @ref GetFailedLayers.
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_EDGE_LIGHTING_H_
