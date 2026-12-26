#ifndef _EDGE_LIGHTING_BASE_RENDERER_H_
#define _EDGE_LIGHTING_BASE_RENDERER_H_

#include "config/config.h"
#include "buffer/shared-buffer-registry.h"
#include "renderer/frame-context.h"
#include "renderer/renderer-id.h"
#include <memory>

namespace EdgeLighting
{

    class GLState;
    // Defined in gl/gl-state-scope.h (the GL kit): a renderer's top-level calls
    // take it with EnterGLState, which only a renderer that draws includes.
    class GLStateScope;

    /// Base class of every renderer: one visual layer, driven by an
    /// @ref EdgeLightingEffect. Settings arrive only through @ref OnConfigChanged;
    /// each frame is @ref Update, then every layer's @ref RenderOffscreen, then
    /// every layer's @ref Render.
    ///
    /// @par One effect, no re-entry
    /// A renderer belongs to ONE effect: @ref EdgeLightingEffect::AddRenderer
    /// refuses one already in an effect, which frees it when destroyed. While the
    /// effect calls into a renderer, a call back into that effect that would
    /// change its renderers or config (AddRenderer, SetLayerOrder,
    /// SetRendererOrder, SetConfig, SetRestoreHostState, Initialize, Update,
    /// Render, the context calls) is refused and logged; ask the host to make it
    /// between frames.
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

        /// Phase 1: draw what this layer draws OFFSCREEN (its own buffers, a
        /// @ref SharedBuffer it produces), never the caller's framebuffer. Run for
        /// EVERY layer before any @ref Render, so a reader sees this frame's shared
        /// images and a tiler draws the caller's target in one run. Restores the
        /// framebuffer and viewport @p ctx names. Does nothing by default.
        virtual void RenderOffscreen(const FrameContext &ctx) { (void)ctx; }

        /// Phase 2 of a frame: draws the renderer's visual layer onto the
        /// caller's framebuffer, after every layer's @ref RenderOffscreen.
        ///
        /// @pre The effect has bound @c ctx.targetFbo and set the viewport to
        ///      (@c ctx.viewportOrigin, @c ctx.viewportSize); the layer draws only
        ///      there. A pass that retargets returns to exactly that, rebuilt from
        ///      @p ctx, never from a query of GL. A shader reading @c gl_FragCoord
        ///      subtracts the origin. The host's fixed-function state is not a
        ///      precondition: each draw applies its whole @ref PipelineState through
        ///      @ref EnterGLState, and only the host's scissor clips the composites.
        /// @param ctx  The frame - see @ref FrameContext.
        virtual void Render(const FrameContext &ctx) = 0;

        /// Called when the configuration changes (e.g. on key press), and once
        /// when the renderer is registered. The ONLY way settings reach a
        /// renderer: it keeps what it needs. A renderer driven without an
        /// @ref EdgeLightingEffect must call this before its first @ref Update.
        /// Like @ref Update, it may come before @ref Initialize, with no GL loaded
        /// or no context current: record the settings then, and build and upload in
        /// @ref Initialize.
        /// @param config  The new configuration to adapt to.
        virtual void OnConfigChanged(const Config &config) = 0;

        /// The id this renderer is registered under in
        /// @ref RendererRegistry. Pure virtual on purpose: a renderer that
        /// forgot to say who it is would otherwise be unreachable by every
        /// layer call. A built-in returns @ref ToId of its @ref RendererLayer;
        /// a host's own returns the id its @c Register / @c AllocateId gave.
        /// The effect refuses a renderer whose id is NONE or unregistered.
        virtual RendererId GetRendererId() const = 0;

        /// The context was lost: every GL object this renderer made is gone and no
        /// GL call may be made. The library's wrappers have already forgotten their
        /// names, so what is left is to forget what the renderer REMEMBERS doing -
        /// every "already built", "already uploaded" and "last drawn under this key"
        /// record, which would skip the work that remakes it. A host renderer holding
        /// raw GL names drops them here without a call, and clears any flag its
        /// Initialize guards on (the default @ref OnContextRestored runs Initialize).
        /// Does nothing by default.
        virtual void OnContextLost() {}

        /// A new context is current: remake what @ref OnContextLost forgot; the
        /// effect then hands the config again with every rebuild gate open. Runs
        /// @ref Initialize by default. @return false on failure.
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
        std::unique_ptr<GLState> mFallbackGLState; ///< Made on first need; see @ref EnterGLState.
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_BASE_RENDERER_H_
