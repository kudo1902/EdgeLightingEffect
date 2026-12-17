#include "renderer/base-renderer.h"

#include "gl/gl-state.h"

namespace EdgeLighting
{
    // Out of line so the header needs no GL loader (a host's own GL headers
    // collide with it) and GLState may stay incomplete there.
    BaseRenderer::BaseRenderer() = default;
    BaseRenderer::~BaseRenderer() = default;

    GLState &BaseRenderer::AcquireGLState(const FrameContext &ctx)
    {
        if (ctx.glState != nullptr)
        {
            return *ctx.glState;
        }
        if (!mFallbackGLState)
        {
            mFallbackGLState = std::make_unique<GLState>();
        }
        mFallbackGLState->Forget();
        mFallbackGLState->CaptureHostClip();
        return *mFallbackGLState;
    }

} // namespace EdgeLighting
