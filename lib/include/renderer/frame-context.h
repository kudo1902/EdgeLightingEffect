#ifndef _EDGE_LIGHTING_FRAME_CONTEXT_H_
#define _EDGE_LIGHTING_FRAME_CONTEXT_H_

#include <glm/glm.hpp>
#include <cstdint>

namespace EdgeLighting
{
    class GLState;

    /// Everything a renderer is told about ONE frame: where it draws, how big,
    /// and what time it is, built by @ref EdgeLightingEffect for
    /// @ref BaseRenderer::Update, @ref BaseRenderer::RenderOffscreen and
    /// @ref BaseRenderer::Render. No settings (those come through
    /// @ref BaseRenderer::OnConfigChanged), and the target so no pass asks GL
    /// for it. No GL header, so a host can include it beside its own.
    typedef struct FrameContext
    {
        /// The framebuffer the frame is drawn into, as a GL name (0 is the
        /// default framebuffer). Valid in @c RenderOffscreen and @c Render; 0
        /// in @c Update, which has no target yet.
        uint32_t targetFbo = 0;

        /// Window position of the effect's (0, 0) - the bottom-left corner of
        /// its frame, y up - in @ref targetFbo. (0, 0) when the effect owns the
        /// whole target. Same validity as @ref targetFbo.
        glm::ivec2 viewportOrigin{0};

        /// The effect's frame size in px: the viewport the effect draws into.
        /// Same validity as @ref targetFbo.
        glm::ivec2 viewportSize{0};

        /// The host's raw step since the previous @c Update, running on while the
        /// clock is paused. For housekeeping only (the coverage table's idle
        /// release), never a pixel: anything drawn reads @ref clockTime.
        float wallDeltaTime = 0.0f;

        /// Accumulated clock time in seconds, paused with the clock. A
        /// double, since an effect may run for days: never upload it to a
        /// shader as a float - reduce it on the CPU, in double, to the
        /// bounded phase the shader needs. A phase driven by a config rate is a
        /// @ref PhaseAccumulator, which integrates the rate (animation/clock.h):
        /// `time * rate` races whenever the rate moves.
        double clockTime = 0.0;

        /// The effect's fixed-function state cache for this frame (gl/gl-state.h,
        /// opaque here). Valid in @c RenderOffscreen and @c Render, nullptr in
        /// @c Update; reach it through @ref BaseRenderer::EnterGLState, which also
        /// covers a renderer driven without an effect.
        GLState *glState = nullptr;
    } FrameContext;

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_FRAME_CONTEXT_H_
