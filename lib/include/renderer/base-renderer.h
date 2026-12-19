#ifndef _EDGE_LIGHTING_BASE_RENDERER_H_
#define _EDGE_LIGHTING_BASE_RENDERER_H_

#include "core/config.h"
#include "core/shared-buffer-registry.h"
#include "renderer/frame-context.h"
#include "renderer/renderer-id.h"
#include <memory>

namespace EdgeLighting
{

    struct PipelineState;

    /// What a top-level call of a renderer holds for the GL state cache.
    ///
    /// With an effect (@c ctx.glState set) it does nothing and hands out the
    /// effect's cache: the effect captured the host's state once for the whole
    /// frame and restores it at the end. For a renderer driven WITHOUT an effect
    /// (@c ctx.glState null) each call is self-contained: on entry it captures
    /// the host's full fixed-function state into the renderer's own cache, and
    /// on exit puts it back, so the host's scissor reaches the composites of a
    /// later call and the host finds its state as it left it - the same
    /// contract the effect gives a frame.
    ///
    /// A renderer that forwards to others (the neon to its instances) passes
    /// @ref Context on, so the callee sees a cache and never captures again.
    class GLStateScope
    {
    public:
        GLStateScope(const FrameContext &ctx, std::unique_ptr<GLState> &fallback);
        ~GLStateScope();
        GLStateScope(const GLStateScope &) = delete;
        GLStateScope &operator=(const GLStateScope &) = delete;

        /// The cache to apply states to.
        GLState &Get() const { return *mContext.glState; }

        /// The frame context with @c glState set, to hand to callees.
        const FrameContext &Context() const { return mContext; }

    private:
        FrameContext mContext;
        std::unique_ptr<PipelineState> mCaptured; ///< Set only when this scope captured.
    };

    /// Abstract base class for all renderers in the EdgeLighting pipeline.
    ///
    /// Each renderer draws a single visual layer (stroke, wireframe, etc.)
    /// and is driven by the shared @ref EdgeLightingEffect update/render loop.
    class BaseRenderer
    {
    public:
        BaseRenderer();
        virtual ~BaseRenderer();

        /// Called once after construction to set up shaders and geometry.
        /// @return false if initialization fails (shader compile/link errors).
        virtual bool Initialize() = 0;

        /// Called every frame before @ref Render.
        /// @param ctx  The frame: @c wallDeltaTime and @c clockTime (see
        ///             @ref FrameContext). Its target fields are zero here - the
        ///             effect has no target at update time. The settings are not
        ///             handed over: they arrive through @ref OnConfigChanged,
        ///             which the effect calls before the first @c Update of any
        ///             change it makes.
        virtual void Update(const FrameContext &ctx) = 0;

        /// Phase 1 of a frame: draw whatever this layer draws OFFSCREEN - its
        /// own buffers, and any @ref SharedBuffer it produces - and nothing on
        /// the caller's framebuffer. @ref EdgeLightingEffect::Render runs it
        /// for EVERY layer before it runs any layer's @ref Render, so:
        ///   - a reader's Render sees this frame's shared images wherever it
        ///     sits in the layer order;
        ///   - every layer's offscreen work lands before the first draw to the
        ///     caller's target, which a tile-based GPU then draws in one
        ///     unbroken run instead of storing and reloading its tiles round
        ///     each offscreen excursion.
        /// Leaves the caller's framebuffer and viewport bound as it found them
        /// (@c ctx.targetFbo, @c ctx.viewportOrigin, @c ctx.viewportSize), and
        /// the blend state as @ref Render does. Same context as @ref Render, for
        /// the same frame. Does nothing by default: a layer with no offscreen
        /// work, or one that keeps it in Render, need not override it.
        virtual void RenderOffscreen(const FrameContext &ctx) { (void)ctx; }

        /// Phase 2 of a frame: draws the renderer's visual layer onto the
        /// caller's framebuffer, after every layer's @ref RenderOffscreen.
        ///
        /// @pre The effect has bound @c ctx.targetFbo and set the GL viewport to
        ///      (@c ctx.viewportOrigin, @c ctx.viewportSize); the layer draws
        ///      into that rectangle and nothing else, relying on the viewport to
        ///      clip. A pass that retargets (an offscreen buffer) returns to
        ///      exactly that framebuffer and viewport, rebuilt from @c ctx -
        ///      never from a query of GL's current state.
        ///
        ///      Shaders that read @c gl_FragCoord (a WINDOW coordinate) subtract
        ///      the origin, so a layer draws the same pixels wherever in the
        ///      target the effect's rectangle sits.
        ///
        ///      The host's fixed-function state is NOT a precondition: the
        ///      layer applies the whole state each draw needs through
        ///      @ref AcquireGLState (a @ref PipelineState), and the effect puts
        ///      the host's back after the frame. The one thing of the host's
        ///      that a draw onto the caller's framebuffer honours is its
        ///      scissor box (@ref GLState::OnCaller); an offscreen draw ignores
        ///      it.
        ///
        /// @param ctx  The frame - see @ref FrameContext.
        virtual void Render(const FrameContext &ctx) = 0;

        /// Called when the configuration changes (e.g. on key press), and once
        /// when the renderer is registered. The ONLY way settings reach a
        /// renderer: it keeps what it needs. A renderer driven without an
        /// @ref EdgeLightingEffect must call this before its first @ref Update.
        /// @param config  The new configuration to adapt to.
        virtual void OnConfigChanged(const Config &config) = 0;

        /// The id this renderer is registered under in
        /// @ref RendererRegistry. Pure virtual on purpose: a renderer that
        /// forgot to say who it is would otherwise be unreachable by every
        /// layer call. A built-in returns @ref ToId of its @ref RendererLayer;
        /// a host's own returns the id its @c Register / @c AllocateId gave.
        /// The effect refuses a renderer whose id is NONE or unregistered.
        virtual RendererId GetRendererId() const = 0;

        /// The host's GL context was lost (or destroyed): every GL object this
        /// renderer made is gone, and no GL call may be made - there may be no
        /// context current, or a dead one, and a delete of a name from it would
        /// land on a live object of the next context that reuses the number.
        /// The effect calls it from @ref EdgeLightingEffect::OnContextLost,
        /// after @ref GLContext::Lost has made every library wrapper (Texture,
        /// Framebuffer, ShaderProgram, VertexArray, UniformBuffer) forget its
        /// names, so a renderer built on them has nothing to release. What it
        /// does have to do is forget what it REMEMBERS having done: every
        /// "already built", "already uploaded" and "last drawn under this key"
        /// flag, each of which would otherwise skip the work that remakes the
        /// object. Does nothing by default: a host's own renderer that holds
        /// raw GL names (not library wrappers) must drop them itself here,
        /// without a GL call. @pre No GL call.
        ///
        /// A host renderer whose Initialize guards on its own "initialised"
        /// flag (or any "already built" record) must clear it here, or
        /// override @ref OnContextRestored: the default restore runs
        /// Initialize, which would otherwise return at once over objects that
        /// no longer exist.
        virtual void OnContextLost() {}

        /// A new context is current: remake what @ref OnContextLost forgot. The
        /// effect calls it from @ref EdgeLightingEffect::OnContextRestored,
        /// then hands every renderer its config again so its rebuild gates all
        /// run. By default it runs @ref Initialize, which is what makes a
        /// renderer's GL state in the first place; a built-in's Initialize is
        /// safe to run again on stale wrappers. @return false on failure,
        /// like Initialize.
        virtual bool OnContextRestored() { return Initialize(); }

    protected:
        /// The GL state a top-level call of this renderer draws under: begins a
        /// @ref GLStateScope. Use at the top of @ref RenderOffscreen and
        /// @ref Render, and read the cache from it.
        GLStateScope EnterGLState(const FrameContext &ctx);

        /// The shared-buffer registry of the effect this renderer is
        /// registered with, or nullptr for one no effect holds. A producer
        /// claims its slot there (from its Initialize); a reader takes another
        /// layer's buffer there in its Render - see @ref SharedBufferRegistry.
        /// Set before @ref Initialize and the first @ref OnConfigChanged.
        const std::shared_ptr<SharedBufferRegistry> &GetSharedBufferRegistry() const
        {
            return mSharedBufferRegistry;
        }

    private:
        /// Only the effect hands a renderer its registry, once, as it registers
        /// it - so no renderer can be pointed at another effect's after it has
        /// claimed a slot in its own.
        friend class EdgeLightingEffect;

        /// Called by @ref EdgeLightingEffect::AddRenderer, before Initialize.
        /// Held by shared ownership, so a renderer that outlives its effect
        /// still holds a live registry.
        void setSharedBufferRegistry(const std::shared_ptr<SharedBufferRegistry> &registry)
        {
            mSharedBufferRegistry = registry;
        }

    private:
        std::shared_ptr<SharedBufferRegistry> mSharedBufferRegistry; ///< See @ref GetSharedBufferRegistry.
        std::unique_ptr<GLState> mFallbackGLState; ///< Made on first need; see @ref AcquireGLState.
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_BASE_RENDERER_H_
