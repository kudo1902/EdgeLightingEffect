#ifndef _EDGE_LIGHTING_PIPELINE_STATE_H_
#define _EDGE_LIGHTING_PIPELINE_STATE_H_

#include "gl/gl-header.h"

#include <cstdint>
#include <cstring>
#include <type_traits>

namespace EdgeLighting
{
    /// The fixed-function state a draw (or a clear) depends on, as ONE value.
    ///
    /// Why it exists (D4 of docs/design/render-kit-plan.md): every pass used to
    /// set the few calls it remembered it needed and rely on the host for the
    /// rest, so a host with culling on, an alpha-less colour mask, a stray blend
    /// equation or a stencil test drew a wrong frame. A pass now names its WHOLE
    /// state - @ref Opaque, @ref PremultipliedOver, @ref Screen, with the
    /// modifiers below - and @ref GLState applies it, issuing only the GL calls
    /// for the fields that differ from what it knows.
    ///
    /// The value is plain data, compared byte for byte: every field is an
    /// integer, there is no padding (@c static_assert below) and the reserved
    /// bytes are always 0, so two states are equal exactly when their bytes are.
    ///
    /// Not here, on purpose: polygon mode, @c GL_FRAMEBUFFER_SRGB and
    /// sample-alpha-to-coverage do not exist on OpenGL ES 3.0, which this
    /// library also targets, and nothing in it draws with them. The viewport and
    /// the framebuffer are the effect's own (@ref FrameContext, @c RestoreTarget);
    /// the program, vertex array, texture bindings and array buffer are not
    /// captured (they are bound before every draw that reads them).
    ///
    /// Also not here, and so neither set nor captured nor restored: the depth
    /// function, the stencil function, operations and masks, polygon offset,
    /// @c GL_RASTERIZER_DISCARD, sample alpha-to-coverage and sample coverage,
    /// dither, and the indexed per-draw-buffer blend and colour masks. The
    /// library changes none of these, so they must be sane in the host: a host's
    /// rasterizer discard, alpha-to-coverage or indexed masks still reach every
    /// draw (the enabled tests above are off, so the depth and stencil
    /// functions are never consulted).
    ///
    /// A preset sets every field and always leaves depth test, stencil test,
    /// culling and the scissor OFF, blending per its name and the colour mask
    /// open. The scissor is the one field a pass sets back from the host: a draw
    /// onto the caller's framebuffer is clipped by the host's own box
    /// (@ref GLState::GetHostClip), which is what lets a host confine the effect
    /// to a panel.
    typedef struct PipelineState
    {
        // Blend (GL_BLEND factors and equations are two pairs: colour and alpha).
        uint32_t blendSrcRgb = GL_ONE;
        uint32_t blendDstRgb = GL_ZERO;
        uint32_t blendSrcAlpha = GL_ONE;
        uint32_t blendDstAlpha = GL_ZERO;
        uint32_t blendEquationRgb = GL_FUNC_ADD;
        uint32_t blendEquationAlpha = GL_FUNC_ADD;

        // Face culling: the faces and winding matter only while cullEnable is set.
        uint32_t cullFace = GL_BACK;
        uint32_t frontFace = GL_CCW;

        // Scissor box in window coordinates. Meaningful only while
        // scissorEnable is set; presets leave it 0.
        int32_t scissorX = 0;
        int32_t scissorY = 0;
        int32_t scissorWidth = 0;
        int32_t scissorHeight = 0;

        // Flags: 0 or 1.
        uint8_t blendEnable = 0;
        uint8_t cullEnable = 0;
        uint8_t depthTest = 0;
        /// The depth write mask. Irrelevant while depthTest is off (GL writes no
        /// depth then), so a preset leaves GL's default and a draw of ours never
        /// changes it.
        uint8_t depthMask = 1;
        uint8_t stencilTest = 0;
        uint8_t scissorEnable = 0;
        uint8_t colorMask[4] = {1, 1, 1, 1};

        /// Keeps the struct free of padding and compares as zero.
        uint8_t reserved[2] = {0, 0};

        // ---- Presets -----------------------------------------------------

        /// No blending: the destination is overwritten. Every offscreen pass.
        static PipelineState Opaque() { return PipelineState(); }

        /// Premultiplied-alpha "over", colour and alpha alike: the library's
        /// own composites onto the caller's framebuffer.
        static PipelineState PremultipliedOver()
        {
            return Opaque().WithBlend(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        }

        /// Straight-alpha "over", colour and alpha alike.
        static PipelineState StraightOver()
        {
            return Opaque().WithBlend(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        }

        /// The spotlight's screen: dst + src * (1 - dst), in alpha as well as
        /// colour (see SpotlightRenderer).
        static PipelineState Screen()
        {
            return Opaque().WithBlend(GL_ONE_MINUS_DST_COLOR, GL_ONE, GL_ONE_MINUS_DST_ALPHA, GL_ONE);
        }

        // ---- Modifiers: each returns a modified copy ---------------------

        /// Blending ON with these factors (equation stays FUNC_ADD).
        PipelineState WithBlend(uint32_t srcRgb, uint32_t dstRgb, uint32_t srcAlpha, uint32_t dstAlpha) const
        {
            PipelineState s = *this;
            s.blendEnable = 1;
            s.blendSrcRgb = srcRgb;
            s.blendDstRgb = dstRgb;
            s.blendSrcAlpha = srcAlpha;
            s.blendDstAlpha = dstAlpha;
            return s;
        }

        /// Blending OFF; the factors are put back to GL's defaults so that two
        /// "no blend" states compare equal whatever they were derived from.
        PipelineState WithoutBlend() const
        {
            PipelineState s = *this;
            s.blendEnable = 0;
            s.blendSrcRgb = GL_ONE;
            s.blendDstRgb = GL_ZERO;
            s.blendSrcAlpha = GL_ONE;
            s.blendDstAlpha = GL_ZERO;
            return s;
        }

        PipelineState WithMask(bool r, bool g, bool b, bool a) const
        {
            PipelineState s = *this;
            s.colorMask[0] = r ? 1 : 0;
            s.colorMask[1] = g ? 1 : 0;
            s.colorMask[2] = b ? 1 : 0;
            s.colorMask[3] = a ? 1 : 0;
            return s;
        }

        /// Scissor ON with this box.
        PipelineState WithScissor(int x, int y, int width, int height) const
        {
            PipelineState s = *this;
            s.scissorEnable = 1;
            s.scissorX = x;
            s.scissorY = y;
            s.scissorWidth = width;
            s.scissorHeight = height;
            return s;
        }

        /// Scissor OFF (the box is zeroed, so equal states compare equal).
        PipelineState WithoutScissor() const
        {
            PipelineState s = *this;
            s.scissorEnable = 0;
            s.scissorX = 0;
            s.scissorY = 0;
            s.scissorWidth = 0;
            s.scissorHeight = 0;
            return s;
        }

        // ---- Equality: bytes --------------------------------------------

        friend bool operator==(const PipelineState &a, const PipelineState &b)
        {
            return std::memcmp(&a, &b, sizeof(PipelineState)) == 0;
        }
        friend bool operator!=(const PipelineState &a, const PipelineState &b) { return !(a == b); }
    } PipelineState;

    // A state is compared and copied as bytes: every byte belongs to a field.
    static_assert(sizeof(PipelineState) == 8 * sizeof(uint32_t) + 4 * sizeof(int32_t) + 12,
                  "PipelineState must have no padding");
    static_assert(std::has_unique_object_representations_v<PipelineState>,
                  "PipelineState is compared with memcmp");
    static_assert(std::is_trivially_copyable_v<PipelineState>, "PipelineState is a plain value");

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_PIPELINE_STATE_H_
