#ifndef _EDGE_LIGHTING_GL_STATE_H_
#define _EDGE_LIGHTING_GL_STATE_H_

#include "gl/gl-header.h"
#include "gl/pipeline-state.h"

#include <cstdint>
#include <cstring>

namespace EdgeLighting
{
    /// The GL entry points @ref GLState uses, as a table: the one seam a CPU test
    /// fakes to count calls (tests/gl-state-test.cpp). @ref GLStateDriver::Real
    /// is the table every renderer runs on. Plain function pointers, so a
    /// driver is a constant and a call costs what the GL call itself costs.
    typedef struct GLStateDriver
    {
        void (*SetEnabled)(uint32_t cap, bool on);
        bool (*IsEnabled)(uint32_t cap);
        void (*BlendFuncSeparate)(uint32_t srcRgb, uint32_t dstRgb, uint32_t srcAlpha, uint32_t dstAlpha);
        void (*BlendEquationSeparate)(uint32_t rgb, uint32_t alpha);
        void (*ColorMask)(bool r, bool g, bool b, bool a);
        void (*CullFace)(uint32_t face);
        void (*FrontFace)(uint32_t winding);
        void (*DepthMask)(bool on);
        void (*Scissor)(int x, int y, int width, int height);
        void (*GetIntegers)(uint32_t pname, int32_t *out);
        void (*GetBooleans)(uint32_t pname, uint8_t *out);

        /// The real GL. (A function-local static: no initialisation-order question.)
        static const GLStateDriver &Real();
    } GLStateDriver;

    /// What the library believes the GL fixed-function state is, and the one
    /// place it is changed: @ref Apply a @ref PipelineState and only the calls
    /// for the fields that differ are issued.
    ///
    /// Valid only within one frame. The host may change any of this between two
    /// frames, so the effect refreshes it at the top of every
    /// @c EdgeLightingEffect::Render (@ref Capture, or @ref Forget when it is
    /// told not to restore the host's state) and puts the host's state back at
    /// the end (@ref Restore). A host renderer registered in the stack can
    /// change anything behind the cache, so the effect @ref Forget s after it.
    ///
    /// Not thread safe, like the GL context it describes.
    class GLState
    {
    public:
        explicit GLState(const GLStateDriver &driver = GLStateDriver::Real()) : mDriver(&driver) {}

        /// Make GL's state @p wanted. Only the fields that differ from the
        /// cache are set; with nothing known (a fresh cache, after @ref Forget)
        /// every field is.
        void Apply(const PipelineState &wanted) { apply(wanted, false); }

        /// Read the whole current state from GL (about 16 queries), make it the
        /// cache and the host clip, and return it: what @ref Restore puts back.
        PipelineState Capture();

        /// Read only the host's scissor (enable and box) into the host clip,
        /// leaving the cache as it was. For a frame that restores nothing: the
        /// host's clip is an input to the frame, not state to give back.
        void CaptureHostClip();

        /// Put @p captured back: @ref Apply, and the scissor box too even when
        /// the test is off (a host may keep a box under a disabled test).
        void Restore(const PipelineState &captured) { apply(captured, true); }

        /// The cache no longer describes GL: the next @ref Apply sets every
        /// field. Called when something that is not this class may have changed
        /// the state.
        void Forget()
        {
            mKnown = false;
            mBoxKnown = false;
        }

        /// Whether the cache holds a state (false after @ref Forget).
        bool IsKnown() const { return mKnown; }

        /// Whether the scissor box in @ref GetCurrent is what GL holds (it need
        /// not be while the scissor test is off and nothing has read the box).
        bool IsBoxKnown() const { return mBoxKnown; }

        /// What the cache believes. Meaningful only while @ref IsKnown.
        const PipelineState &GetCurrent() const { return mCurrent; }

        /// The host's own scissor, as last captured: what a draw onto the
        /// caller's framebuffer is clipped by.
        bool IsHostClipEnabled() const { return mHostClip.scissorEnable != 0; }
        const PipelineState &GetHostClipState() const { return mHostClip; }

        /// @p state with the scissor the host asked for: ON with its box when
        /// the host had a scissor, else OFF. Every composite onto the caller's
        /// framebuffer goes through this; an offscreen pass does not.
        PipelineState OnCaller(const PipelineState &state) const
        {
            if (mHostClip.scissorEnable == 0)
            {
                return state.WithoutScissor();
            }
            return state.WithScissor(mHostClip.scissorX, mHostClip.scissorY, mHostClip.scissorWidth,
                                     mHostClip.scissorHeight);
        }

    private:
        void apply(const PipelineState &wanted, bool restore);

        const GLStateDriver *mDriver;
        PipelineState mCurrent;
        PipelineState mHostClip; ///< Only its scissor fields are used.
        bool mKnown = false;
        /// Whether the box in mCurrent is what GL holds. Separate from mKnown:
        /// a scissor that is off need not have its box tracked, and Forget
        /// leaves it unknown.
        bool mBoxKnown = false;
    };

    // ---- Implementation (header-only, like the other GL wrappers) -------

    inline const GLStateDriver &GLStateDriver::Real()
    {
        static const GLStateDriver real = {
            [](uint32_t cap, bool on)
            {
                if (on)
                {
                    glEnable(cap);
                }
                else
                {
                    glDisable(cap);
                }
            },
            [](uint32_t cap) { return glIsEnabled(cap) == GL_TRUE; },
            [](uint32_t a, uint32_t b, uint32_t c, uint32_t d) { glBlendFuncSeparate(a, b, c, d); },
            [](uint32_t rgb, uint32_t alpha) { glBlendEquationSeparate(rgb, alpha); },
            [](bool r, bool g, bool b, bool a)
            { glColorMask(r ? GL_TRUE : GL_FALSE, g ? GL_TRUE : GL_FALSE, b ? GL_TRUE : GL_FALSE, a ? GL_TRUE : GL_FALSE); },
            [](uint32_t face) { glCullFace(face); },
            [](uint32_t winding) { glFrontFace(winding); },
            [](bool on) { glDepthMask(on ? GL_TRUE : GL_FALSE); },
            [](int x, int y, int w, int h) { glScissor(x, y, w, h); },
            [](uint32_t pname, int32_t *out) { glGetIntegerv(pname, out); },
            [](uint32_t pname, uint8_t *out) { glGetBooleanv(pname, out); },
        };
        return real;
    }

    inline PipelineState GLState::Capture()
    {
        PipelineState s;
        int32_t v[4] = {0, 0, 0, 0};
        uint8_t b[4] = {1, 1, 1, 1};

        s.blendEnable = mDriver->IsEnabled(GL_BLEND) ? 1 : 0;
        mDriver->GetIntegers(GL_BLEND_SRC_RGB, &v[0]);
        s.blendSrcRgb = static_cast<uint32_t>(v[0]);
        mDriver->GetIntegers(GL_BLEND_DST_RGB, &v[0]);
        s.blendDstRgb = static_cast<uint32_t>(v[0]);
        mDriver->GetIntegers(GL_BLEND_SRC_ALPHA, &v[0]);
        s.blendSrcAlpha = static_cast<uint32_t>(v[0]);
        mDriver->GetIntegers(GL_BLEND_DST_ALPHA, &v[0]);
        s.blendDstAlpha = static_cast<uint32_t>(v[0]);
        mDriver->GetIntegers(GL_BLEND_EQUATION_RGB, &v[0]);
        s.blendEquationRgb = static_cast<uint32_t>(v[0]);
        mDriver->GetIntegers(GL_BLEND_EQUATION_ALPHA, &v[0]);
        s.blendEquationAlpha = static_cast<uint32_t>(v[0]);

        mDriver->GetBooleans(GL_COLOR_WRITEMASK, b);
        for (int i = 0; i < 4; ++i)
        {
            s.colorMask[i] = b[i] ? 1 : 0;
        }

        s.cullEnable = mDriver->IsEnabled(GL_CULL_FACE) ? 1 : 0;
        mDriver->GetIntegers(GL_CULL_FACE_MODE, &v[0]);
        s.cullFace = static_cast<uint32_t>(v[0]);
        mDriver->GetIntegers(GL_FRONT_FACE, &v[0]);
        s.frontFace = static_cast<uint32_t>(v[0]);

        s.depthTest = mDriver->IsEnabled(GL_DEPTH_TEST) ? 1 : 0;
        uint8_t depthMask = 1;
        mDriver->GetBooleans(GL_DEPTH_WRITEMASK, &depthMask);
        s.depthMask = depthMask ? 1 : 0;
        s.stencilTest = mDriver->IsEnabled(GL_STENCIL_TEST) ? 1 : 0;

        s.scissorEnable = mDriver->IsEnabled(GL_SCISSOR_TEST) ? 1 : 0;
        mDriver->GetIntegers(GL_SCISSOR_BOX, v);
        s.scissorX = v[0];
        s.scissorY = v[1];
        s.scissorWidth = v[2];
        s.scissorHeight = v[3];

        mCurrent = s;
        mKnown = true;
        mBoxKnown = true;
        mHostClip = s.scissorEnable ? PipelineState().WithScissor(s.scissorX, s.scissorY, s.scissorWidth,
                                                                    s.scissorHeight)
                                    : PipelineState();
        return s;
    }

    inline void GLState::CaptureHostClip()
    {
        int32_t box[4] = {0, 0, 0, 0};
        const bool enabled = mDriver->IsEnabled(GL_SCISSOR_TEST);
        if (enabled)
        {
            mDriver->GetIntegers(GL_SCISSOR_BOX, box);
        }
        mHostClip = enabled ? PipelineState().WithScissor(box[0], box[1], box[2], box[3]) : PipelineState();
    }

    inline void GLState::apply(const PipelineState &w, bool restore)
    {
        // Nothing known: set every field, whatever the target holds. A cache
        // that knows its state sets only the fields that differ - and, of the
        // fields that only mean something under a switch (the blend factors
        // under blend, the cull faces under cull, the depth mask under the
        // depth test, the scissor box under the scissor), only while the
        // switch is on in the wanted state. A restore puts all of them back.
        const bool all = !mKnown;
        const PipelineState &c = mCurrent;
        PipelineState next = w;

        if (all || c.blendEnable != w.blendEnable)
        {
            mDriver->SetEnabled(GL_BLEND, w.blendEnable != 0);
        }
        if (all || restore || w.blendEnable != 0)
        {
            if (all || c.blendSrcRgb != w.blendSrcRgb || c.blendDstRgb != w.blendDstRgb ||
                c.blendSrcAlpha != w.blendSrcAlpha || c.blendDstAlpha != w.blendDstAlpha)
            {
                mDriver->BlendFuncSeparate(w.blendSrcRgb, w.blendDstRgb, w.blendSrcAlpha, w.blendDstAlpha);
            }
            if (all || c.blendEquationRgb != w.blendEquationRgb || c.blendEquationAlpha != w.blendEquationAlpha)
            {
                mDriver->BlendEquationSeparate(w.blendEquationRgb, w.blendEquationAlpha);
            }
        }
        else
        {
            next.blendSrcRgb = c.blendSrcRgb;
            next.blendDstRgb = c.blendDstRgb;
            next.blendSrcAlpha = c.blendSrcAlpha;
            next.blendDstAlpha = c.blendDstAlpha;
            next.blendEquationRgb = c.blendEquationRgb;
            next.blendEquationAlpha = c.blendEquationAlpha;
        }

        if (all || std::memcmp(c.colorMask, w.colorMask, sizeof(w.colorMask)) != 0)
        {
            mDriver->ColorMask(w.colorMask[0] != 0, w.colorMask[1] != 0, w.colorMask[2] != 0, w.colorMask[3] != 0);
        }

        if (all || c.cullEnable != w.cullEnable)
        {
            mDriver->SetEnabled(GL_CULL_FACE, w.cullEnable != 0);
        }
        if (all || restore || w.cullEnable != 0)
        {
            if (all || c.cullFace != w.cullFace)
            {
                mDriver->CullFace(w.cullFace);
            }
            if (all || c.frontFace != w.frontFace)
            {
                mDriver->FrontFace(w.frontFace);
            }
        }
        else
        {
            next.cullFace = c.cullFace;
            next.frontFace = c.frontFace;
        }

        if (all || c.depthTest != w.depthTest)
        {
            mDriver->SetEnabled(GL_DEPTH_TEST, w.depthTest != 0);
        }
        if (all || restore || w.depthTest != 0)
        {
            if (all || c.depthMask != w.depthMask)
            {
                mDriver->DepthMask(w.depthMask != 0);
            }
        }
        else
        {
            next.depthMask = c.depthMask;
        }

        if (all || c.stencilTest != w.stencilTest)
        {
            mDriver->SetEnabled(GL_STENCIL_TEST, w.stencilTest != 0);
        }

        if (all || c.scissorEnable != w.scissorEnable)
        {
            mDriver->SetEnabled(GL_SCISSOR_TEST, w.scissorEnable != 0);
        }
        bool boxKnown = mBoxKnown;
        if (restore || w.scissorEnable != 0)
        {
            if (!mBoxKnown || c.scissorX != w.scissorX || c.scissorY != w.scissorY ||
                c.scissorWidth != w.scissorWidth || c.scissorHeight != w.scissorHeight)
            {
                mDriver->Scissor(w.scissorX, w.scissorY, w.scissorWidth, w.scissorHeight);
            }
            boxKnown = true;
        }
        else
        {
            // The box under a disabled test: left as GL holds it.
            next.scissorX = c.scissorX;
            next.scissorY = c.scissorY;
            next.scissorWidth = c.scissorWidth;
            next.scissorHeight = c.scissorHeight;
        }

        mCurrent = next;
        mKnown = true;
        mBoxKnown = boxKnown;
    }

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_GL_STATE_H_
