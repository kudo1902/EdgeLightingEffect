#ifndef _EDGE_LIGHTING_GL_STATE_SCOPE_H_
#define _EDGE_LIGHTING_GL_STATE_SCOPE_H_

#include "renderer/frame-context.h"
#include <memory>

namespace EdgeLighting
{
    class GLState;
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


} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_GL_STATE_SCOPE_H_
