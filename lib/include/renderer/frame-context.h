#ifndef _EDGE_LIGHTING_FRAME_CONTEXT_H_
#define _EDGE_LIGHTING_FRAME_CONTEXT_H_

#include <glm/glm.hpp>
#include <cstdint>

namespace EdgeLighting
{
    class GLState;

    /// Everything a renderer is told about ONE frame, in one value:
    /// where it draws, how big, and what time it is. Handed to
    /// @ref BaseRenderer::Update, @ref BaseRenderer::RenderOffscreen and
    /// @ref BaseRenderer::Render by @ref EdgeLightingEffect, which builds it once
    /// per call and is the only one who does.
    ///
    /// It carries no settings: those arrive through
    /// @ref BaseRenderer::OnConfigChanged and nowhere else, so a renderer has one
    /// place its configuration comes from and the effect has one place that
    /// decides when it changed.
    ///
    /// It carries the TARGET so no pass has to ask GL for it: the effect states
    /// where the host wants the frame (a framebuffer, and a rectangle of it) and
    /// a pass that leaves that target restores exactly it, rather than capturing
    /// whatever happens to be bound. That is what lets a host draw the effect
    /// into part of a larger target, e.g. a panel of its window - see
    /// @ref EdgeLightingEffect::Render.
    ///
    /// No GL header: the framebuffer is an integer here, so this stays includable
    /// by a host whose own GL headers collide with the library's loader.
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

        /// WALL time: the host's raw step since the previous @c Update, which
        /// keeps running while the clock is paused (the clock's own advance is
        /// @ref clockTime). For resource housekeeping only - the neon's
        /// glow-coverage release timer - never for a pixel: anything drawn is a
        /// function of the config and @ref clockTime, so a paused clock freezes
        /// the frame. (The colour cross-fade used to read this and ran while
        /// paused; it is now a config overlay evaluated at the clock time.) A
        /// float, as the step always was: a timer has no use for more.
        float wallDeltaTime = 0.0f;

        /// Accumulated clock time in seconds, paused with the clock. A
        /// double, since an effect may run for days: never upload it to a
        /// shader as a float - reduce it on the CPU, in double, to the
        /// bounded phase the shader needs. A phase driven by a config rate is a
        /// @ref PhaseAccumulator, which integrates the rate (animation/clock.h):
        /// `time * rate` races whenever the rate moves.
        double clockTime = 0.0;

        /// The effect's cache of the GL fixed-function state, for this frame
        /// (gl/gl-state.h; an opaque pointer here so this header stays free of
        /// the GL loader). A pass @c Apply s its whole @ref PipelineState to it
        /// instead of calling glEnable / glBlendFunc. Valid in
        /// @c RenderOffscreen and @c Render; nullptr in @c Update, which draws
        /// nothing. A renderer driven without the effect (a tool, a test) is
        /// handed nullptr there too and uses @ref BaseRenderer::AcquireGLState.
        GLState *glState = nullptr;
    } FrameContext;

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_FRAME_CONTEXT_H_
