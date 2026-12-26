#include "renderer/base-renderer.h"
#include "gl/gl-state-scope.h"

#include "gl/gl-state.h"
#include "gl/pipeline-state.h"

namespace EdgeLighting
{
    // Out of line so the header needs no GL loader (a host's own GL headers
    // collide with it) and GLState may stay incomplete there.
    BaseRenderer::BaseRenderer() = default;
    BaseRenderer::~BaseRenderer() = default;

    GLStateScope::GLStateScope(const FrameContext &ctx, std::unique_ptr<GLState> &fallback) : mContext(ctx)
    {
        if (ctx.glState != nullptr)
        {
            return;
        }
        if (!fallback)
        {
            fallback = std::make_unique<GLState>();
        }
        mContext.glState = fallback.get();
        mCaptured = std::make_unique<PipelineState>(fallback->Capture());
    }

    GLStateScope::~GLStateScope()
    {
        if (mCaptured)
        {
            mContext.glState->Restore(*mCaptured);
        }
    }

    GLStateScope BaseRenderer::EnterGLState(const FrameContext &ctx)
    {
        return GLStateScope(ctx, mFallbackGLState);
    }

} // namespace EdgeLighting
