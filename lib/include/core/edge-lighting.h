#ifndef _EDGE_LIGHTING_EDGE_LIGHTING_H_
#define _EDGE_LIGHTING_EDGE_LIGHTING_H_

#include "config/config.h"
#include "animation/clock.h"
#include "animation/animation.h"
#include "renderer/base-renderer.h"
#include "buffer/shared-buffer-registry.h"
#include "core/gl-context.h"
#include <vector>
#include <memory>

namespace EdgeLighting
{
    class AnimationManager;
    class GLState;

    /// @brief The effect: the host's one object.
    ///
    /// Owns a base @ref Config (what @ref SetConfig writes), an active one (base
    /// plus animation overlays, what the renderers see - @ref GetActiveConfig),
    /// the @ref Clock, an @ref AnimationManager and the renderers. Each frame:
    /// @ref Update ticks the clock, advances the attached animations, rebuilds
    /// the active config and notifies the renderers when it changed; @ref Render
    /// runs every layer's offscreen phase, then every layer's composite, so a
    /// renderer reading another's shared buffer sees this frame's whatever its
    /// place in the order. See docs/pages/cpp-design.html, section 04.
    ///
    /// @par Threads
    /// Nothing here is locked. Every call on one effect is made from one thread,
    /// and from @ref Initialize on that is the thread its GL context is current on,
    /// @ref SetConfig and @ref Update included. To change the config from another,
    /// use a @c PendingConfig (core/pending-config.h).
    class EdgeLightingEffect
    {
    public:
        EdgeLightingEffect();
        ~EdgeLightingEffect();

        /// @brief Initialise every registered renderer. One that fails is logged,
        ///        dropped and listed in @ref GetFailedLayers; the rest still run.
        /// Call it once: a second call re-initialises every renderer (nothing leaks,
        /// nothing is saved). A renderer added later is initialised by
        /// @ref AddRenderer itself. Refused, before any GL call, if the host has not
        /// loaded glad.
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

        /// @brief As @ref Render(int, int), into the rectangle @p size px at
        ///        @p origin (window px, y up) of framebuffer @p targetFbo - a panel
        ///        of a larger target.
        /// Binds @p targetFbo, sets the viewport to the rectangle and leaves both
        /// bound. The frame is the one a whole target at origin 0 draws, pixel for
        /// pixel (every shader reading a window position subtracts @p origin); the
        /// viewport clips it, and composites are clipped by the host's scissor too.
        /// @param targetFbo GL framebuffer name (0 = the default framebuffer).
        /// @param origin    Bottom-left of the effect's frame in the target, px.
        /// @param size      The effect's frame size, px.
        void Render(uint32_t targetFbo, const glm::ivec2 &origin, const glm::ivec2 &size);

        /// @brief The host's GL context was lost, or destroyed and replaced. Call
        ///        it with no context current, or a dead one.
        /// Makes no GL call: it declares every name of the library stale
        /// (@ref GLContext::Lost), so no wrapper ever deletes one - a delete would
        /// land on a live object of the next context that reuses the number - and
        /// tells every renderer to forget what it built. Until
        /// @ref OnContextRestored the effect is inert: @ref Update and @ref Render
        /// return at once and the clock stops. @ref SetConfig, @ref Attach,
        /// @ref Detach and @ref SetLayerOrder still work; @ref Initialize and
        /// @ref AddRenderer are refused, since they make GL objects. Repeating it is
        /// harmless.
        /// @par Ordering
        /// Call it before any GL object is made in the new context: an object made
        /// first is declared stale with the rest, and leaked.
        /// @par Process-global
        /// The generation is one per binary, so a host with several effects calls
        /// this on each. An effect not told notices the moved generation at its next
        /// @ref Update, @ref Render, @ref SetConfig or @ref AddRenderer and rebuilds
        /// itself.
        void OnContextLost();

        /// @brief A new context is current: every renderer remakes its GL objects
        ///        and is handed the active config with every rebuild gate open, so
        ///        the frames after it are a fresh effect's at the same config and
        ///        clock time.
        /// A layer that cannot be rebuilt is dropped and listed in
        /// @ref GetFailedLayers (cleared first). An effect never initialised only
        /// leaves the lost state.
        /// @return false if any layer failed; true, doing nothing, with no loss
        ///         before it.
        bool OnContextRestored();

        /// @brief Whether @ref Render gives the host's fixed-function state back
        ///        (default true).
        /// Every draw applies the whole @ref PipelineState it needs, so the host's
        /// state is never a precondition and the frame is the same either way. On,
        /// @ref Render reads that state once (about 16 queries) and restores it on
        /// exit. Off, nothing is read or restored, and the host must set its own
        /// state every frame - a frame may leave the scissor off, for one. The
        /// host's scissor is read either way: it clips every composite. The
        /// program, vertex array, texture and array-buffer bindings are never
        /// restored, nor the sampler object of a texture unit a pass samples
        /// (units 0 to 12): it is unbound, since it would override the texture's
        /// own filter. The active texture unit and the uniform-buffer binding
        /// points 0 to 5 are left as the last pass set them.
        void SetRestoreHostState(bool restore);
        bool GetRestoreHostState() const { return mRestoreHostState; }

        /// @brief Replace the base configuration and notify the renderers if the
        ///        active one changed.
        /// The copy is sanitised (NaN to the default, out-of-range values clamped,
        /// dangling shape ids repointed to 0, duplicate shape ids renumbered) and
        /// @ref GetConfig returns it. Attached animations compose at their current
        /// values; the next @ref Update advances them and notifies again.
        /// @param config New base configuration.
        void SetConfig(const Config &config);

        /// @brief The base (authored) configuration.
        const Config &GetConfig() const;

        /// @brief The active (composited) configuration - base + animation overlays.
        const Config &GetActiveConfig() const;

        /// @brief Attach a standalone animation to be advanced and composited
        ///        each @ref Update.
        /// @return true if it was added. An animation belongs to one effect at a
        ///         time: false, logged, for one attached to another
        ///         (@ref AnimationManager::Attach).
        bool Attach(const AnimationPtr &animation);

        /// @brief Detach a previously attached animation (by identity).
        /// @return true if it was attached and removed.
        bool Detach(const AnimationPtr &animation);

        /// @brief The animation manager (attach list + broadcast control).
        AnimationManager &GetAnimationManager();
        const AnimationManager &GetAnimationManager() const;

        /// @brief Register a renderer. Added after @ref Initialize, it is
        ///        initialised on the spot (and not added if that fails); either way it
        ///        is handed the active config at once.
        /// Refused, logged, if its id is NONE or unregistered or already held, if it
        /// already belongs to an effect (free again once that one is destroyed), or
        /// from inside a renderer callback of this effect.
        /// @return true if the renderer was added.
        bool AddRenderer(std::shared_ptr<BaseRenderer> renderer);

        /// @brief The registered renderers, in compositing order (first drawn
        ///        first, so the last one sits on top).
        ///
        /// Reflects what @ref Initialize left behind: a renderer that failed to
        /// initialise has already been dropped from this list.
        const std::vector<std::shared_ptr<BaseRenderer>> &GetRenderers() const;

        /// @brief Re-order the renderers without re-initialising any. @p order must
        ///        be a permutation of @ref GetRenderers; anything else is refused and
        ///        changes nothing.
        /// Takes effect on the next @ref Render. Only compositing depends on the
        /// order: updates, config notifications and shared buffers (filled before
        /// any composite) do not.
        /// @returns false if @p order is not a permutation.
        bool SetRendererOrder(const std::vector<std::shared_ptr<BaseRenderer>> &order);

        /// @name Layers
        ///
        /// The same list addressed by @ref RendererId instead of by pointer,
        /// so a host can build and reorder the stack without holding on to the
        /// renderers. Every order here is BOTTOM FIRST. The ids are the ones
        /// of @ref RendererRegistry "RendererRegistry": a built-in's is its @ref RendererLayer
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
        /// True (and logs an error) while the effect is walking its animations or
        /// its renderers: a call from inside an animation's OnComplete /
        /// OnStateChanged, or a renderer's Update / Render / OnConfigChanged /
        /// Initialize / context callback, would change the list or the config
        /// under that walk, so it is refused.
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
        /// Scratch the animated composite is built in: copy-assigning into it and
        /// swapping with @c mActiveConfig reuses every vector's capacity, so the
        /// per-frame path allocates nothing (a local copy allocated 3 to 19 times a
        /// frame).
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
