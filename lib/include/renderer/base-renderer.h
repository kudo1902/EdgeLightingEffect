#ifndef _EDGE_LIGHTING_BASE_RENDERER_H_
#define _EDGE_LIGHTING_BASE_RENDERER_H_

#include "core/config.h"
#include "core/shared-buffer-registry.h"
#include "renderer/frame-context.h"
#include <memory>

namespace EdgeLighting
{

    /// Which visual layer a renderer draws - its identity in
    /// @ref EdgeLightingEffect's layer calls (@ref EdgeLightingEffect::AddRenderer
    /// by layer, @ref EdgeLightingEffect::SetLayerOrder, ...).
    ///
    /// One bit per layer, numbered exactly like the C ABI's
    /// @c el_renderer_flags_e - a wall of static_asserts in capi-internal.h
    /// holds the two together, so append a new layer on the next free bit
    /// below DEBUG and mirror it there. DEBUG holds bit 30 so no content layer
    /// ever renumbers it.
    ///
    /// @c CUSTOM is for a host's own @ref BaseRenderer subclass. The layer
    /// calls cannot name one, so they leave custom renderers exactly where
    /// they are and reorder only the layers around them.
    typedef enum class RendererLayer : uint32_t
    {
        CUSTOM = 0,
        NEON = 1 << 0,
        DROPLETS = 1 << 1,
        LENS_FLARE = 1 << 2,
        SPOTLIGHT = 1 << 3,
        DEBUG = 1 << 30
    } RendererLayer;

    /// Abstract base class for all renderers in the EdgeLighting pipeline.
    ///
    /// Each renderer draws a single visual layer (stroke, wireframe, etc.)
    /// and is driven by the shared @ref EdgeLightingEffect update/render loop.
    class BaseRenderer
    {
    public:
        BaseRenderer() = default;
        virtual ~BaseRenderer() = default;

        /// Called once after construction to set up shaders and geometry.
        /// @return false if initialization fails (shader compile/link errors).
        virtual bool Initialize() = 0;

        /// Called every frame before @ref Render.
        /// @param ctx  The frame: @c deltaTime and @c clockTime (see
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
        ///      The host's scissor, blend, cull and write-mask state are the
        ///      host's: the effect installs no scissor of its own, and a pass
        ///      that must ignore the host's scissor does so with
        ///      @c NoScissorScope for its offscreen draws only.
        ///
        /// @param ctx  The frame - see @ref FrameContext.
        virtual void Render(const FrameContext &ctx) = 0;

        /// Called when the configuration changes (e.g. on key press), and once
        /// when the renderer is registered. The ONLY way settings reach a
        /// renderer: it keeps what it needs. A renderer driven without an
        /// @ref EdgeLightingEffect must call this before its first @ref Update.
        /// @param config  The new configuration to adapt to.
        virtual void OnConfigChanged(const Config &config) = 0;

        /// The layer this renderer draws. Pure virtual on purpose: a renderer
        /// that forgot to say which layer it is would otherwise be silently
        /// unreachable by every layer call. A host's own renderer returns
        /// @ref RendererLayer::CUSTOM.
        virtual RendererLayer GetLayer() const = 0;

    protected:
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
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_BASE_RENDERER_H_
