// CPU tests for the GLState cache (gl/gl-state.h) against a FAKE driver table:
// which calls an Apply issues, and that a Forget, a Capture and a Restore do
// what the effect relies on. No GL context - the table is the seam.
#include "gl/gl-state.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace EdgeLighting;

namespace
{
    // The fake GL: a state it mutates, and a log of the calls that reached it.
    struct FakeGL
    {
        PipelineState state;
        std::vector<std::string> calls;
        uint32_t depthFunc = 0;

        static FakeGL *&Self()
        {
            static FakeGL *self = nullptr;
            return self;
        }

        static const GLStateDriver &Driver()
        {
            static const GLStateDriver driver = {
                [](uint32_t cap, bool on)
                {
                    FakeGL &g = *Self();
                    g.calls.push_back(std::string(on ? "enable " : "disable ") + std::to_string(cap));
                    switch (cap)
                    {
                    case GL_BLEND: g.state.blendEnable = on; break;
                    case GL_CULL_FACE: g.state.cullEnable = on; break;
                    case GL_DEPTH_TEST: g.state.depthTest = on; break;
                    case GL_STENCIL_TEST: g.state.stencilTest = on; break;
                    case GL_SCISSOR_TEST: g.state.scissorEnable = on; break;
                    default: break;
                    }
                },
                [](uint32_t cap)
                {
                    FakeGL &g = *Self();
                    g.calls.push_back("isenabled");
                    switch (cap)
                    {
                    case GL_BLEND: return g.state.blendEnable != 0;
                    case GL_CULL_FACE: return g.state.cullEnable != 0;
                    case GL_DEPTH_TEST: return g.state.depthTest != 0;
                    case GL_STENCIL_TEST: return g.state.stencilTest != 0;
                    case GL_SCISSOR_TEST: return g.state.scissorEnable != 0;
                    default: return false;
                    }
                },
                [](uint32_t a, uint32_t b, uint32_t c, uint32_t d)
                {
                    FakeGL &g = *Self();
                    g.calls.push_back("blendfunc");
                    g.state.blendSrcRgb = a;
                    g.state.blendDstRgb = b;
                    g.state.blendSrcAlpha = c;
                    g.state.blendDstAlpha = d;
                },
                [](uint32_t rgb, uint32_t alpha)
                {
                    FakeGL &g = *Self();
                    g.calls.push_back("blendeq");
                    g.state.blendEquationRgb = rgb;
                    g.state.blendEquationAlpha = alpha;
                },
                [](bool r, bool g2, bool b, bool a)
                {
                    FakeGL &g = *Self();
                    g.calls.push_back("colormask");
                    g.state.colorMask[0] = r;
                    g.state.colorMask[1] = g2;
                    g.state.colorMask[2] = b;
                    g.state.colorMask[3] = a;
                },
                [](uint32_t face)
                {
                    FakeGL &g = *Self();
                    g.calls.push_back("cullface");
                    g.state.cullFace = face;
                },
                [](uint32_t winding)
                {
                    FakeGL &g = *Self();
                    g.calls.push_back("frontface");
                    g.state.frontFace = winding;
                },
                [](bool on)
                {
                    FakeGL &g = *Self();
                    g.calls.push_back("depthmask");
                    g.state.depthMask = on;
                },
                [](int x, int y, int w, int h)
                {
                    FakeGL &g = *Self();
                    g.calls.push_back("scissor");
                    g.state.scissorX = x;
                    g.state.scissorY = y;
                    g.state.scissorWidth = w;
                    g.state.scissorHeight = h;
                },
                [](uint32_t pname, int32_t *out)
                {
                    FakeGL &g = *Self();
                    g.calls.push_back("get");
                    switch (pname)
                    {
                    case GL_BLEND_SRC_RGB: out[0] = static_cast<int32_t>(g.state.blendSrcRgb); break;
                    case GL_BLEND_DST_RGB: out[0] = static_cast<int32_t>(g.state.blendDstRgb); break;
                    case GL_BLEND_SRC_ALPHA: out[0] = static_cast<int32_t>(g.state.blendSrcAlpha); break;
                    case GL_BLEND_DST_ALPHA: out[0] = static_cast<int32_t>(g.state.blendDstAlpha); break;
                    case GL_BLEND_EQUATION_RGB: out[0] = static_cast<int32_t>(g.state.blendEquationRgb); break;
                    case GL_BLEND_EQUATION_ALPHA: out[0] = static_cast<int32_t>(g.state.blendEquationAlpha); break;
                    case GL_CULL_FACE_MODE: out[0] = static_cast<int32_t>(g.state.cullFace); break;
                    case GL_FRONT_FACE: out[0] = static_cast<int32_t>(g.state.frontFace); break;
                    case GL_SCISSOR_BOX:
                        out[0] = g.state.scissorX;
                        out[1] = g.state.scissorY;
                        out[2] = g.state.scissorWidth;
                        out[3] = g.state.scissorHeight;
                        break;
                    default: break;
                    }
                },
                [](uint32_t pname, uint8_t *out)
                {
                    FakeGL &g = *Self();
                    g.calls.push_back("getb");
                    if (pname == GL_COLOR_WRITEMASK)
                    {
                        for (int i = 0; i < 4; ++i)
                        {
                            out[i] = g.state.colorMask[i];
                        }
                    }
                    else if (pname == GL_DEPTH_WRITEMASK)
                    {
                        out[0] = g.state.depthMask;
                    }
                },
            };
            return driver;
        }

        FakeGL() { Self() = this; }
        ~FakeGL() { Self() = nullptr; }
    };

    PipelineState Hostile()
    {
        PipelineState s = PipelineState::Opaque().WithBlend(GL_ZERO, GL_ONE, GL_ZERO, GL_ONE).WithMask(true, true, true, false);
        s.blendEquationRgb = GL_MAX;
        s.blendEquationAlpha = GL_MAX;
        s.cullEnable = 1;
        s.cullFace = GL_FRONT_AND_BACK;
        s.frontFace = GL_CW;
        s.depthTest = 1;
        s.depthMask = 0;
        s.stencilTest = 1;
        return s.WithScissor(5, 6, 70, 80);
    }
}

TEST(GLState, AFreshCacheSetsEveryFieldOnTheFirstApply)
{
    FakeGL gl;
    GLState cache(FakeGL::Driver());
    cache.Apply(PipelineState::PremultipliedOver());
    // blend on, funcs, equation, mask, cull enable + faces, depth enable + mask, stencil, scissor enable.
    EXPECT_FALSE(gl.calls.empty());
    EXPECT_EQ(gl.state.blendEnable, 1);
    EXPECT_EQ(gl.state.blendDstRgb, static_cast<uint32_t>(GL_ONE_MINUS_SRC_ALPHA));
    const size_t first = gl.calls.size();
    EXPECT_GE(first, 10u);
}

TEST(GLState, AnIdenticalApplyIssuesNothing)
{
    FakeGL gl;
    GLState cache(FakeGL::Driver());
    cache.Apply(PipelineState::PremultipliedOver());
    gl.calls.clear();
    cache.Apply(PipelineState::PremultipliedOver());
    EXPECT_TRUE(gl.calls.empty());
}

TEST(GLState, OnlyTheChangedFieldsAreSet)
{
    FakeGL gl;
    GLState cache(FakeGL::Driver());
    cache.Apply(PipelineState::PremultipliedOver());
    gl.calls.clear();
    cache.Apply(PipelineState::PremultipliedOver().WithMask(true, true, true, false));
    ASSERT_EQ(gl.calls.size(), 1u);
    EXPECT_EQ(gl.calls[0], "colormask");

    gl.calls.clear();
    cache.Apply(PipelineState::Screen());
    ASSERT_EQ(gl.calls.size(), 2u); // the factors, and the mask going back
    EXPECT_EQ(gl.calls[0], "blendfunc");
}

TEST(GLState, AnAlphaOnlyEquationDifferenceIssuesExactlyOneBlendEquationSeparate)
{
    FakeGL gl;
    GLState cache(FakeGL::Driver());
    cache.Apply(PipelineState::PremultipliedOver());
    gl.calls.clear();
    PipelineState alphaMax = PipelineState::PremultipliedOver();
    alphaMax.blendEquationAlpha = GL_MAX;
    cache.Apply(alphaMax);
    ASSERT_EQ(gl.calls.size(), 1u);
    EXPECT_EQ(gl.calls[0], "blendeq");
    EXPECT_EQ(gl.state.blendEquationRgb, static_cast<uint32_t>(GL_FUNC_ADD));
    EXPECT_EQ(gl.state.blendEquationAlpha, static_cast<uint32_t>(GL_MAX));

    // And back: one more call, nothing else.
    gl.calls.clear();
    cache.Apply(PipelineState::PremultipliedOver());
    ASSERT_EQ(gl.calls.size(), 1u);
    EXPECT_EQ(gl.calls[0], "blendeq");
}

// ClearBufferRect under an unknown box is not covered here: it clears through a
// real Framebuffer, so it needs a GL context, which these tests never create
// (it is exercised by `neon-scale-check host`, whose switch-off cases run it with the box
// unknown on the first frame).

TEST(GLState, FactorsAreNotSetWhileBlendingStaysOff)
{
    FakeGL gl;
    gl.state.blendSrcRgb = GL_SRC_COLOR; // something a host left behind
    GLState cache(FakeGL::Driver());
    cache.Capture();
    gl.calls.clear();
    cache.Apply(PipelineState::Opaque());
    EXPECT_TRUE(gl.calls.empty()); // blend already off: the stale factors are not ours to touch
    EXPECT_EQ(gl.state.blendSrcRgb, static_cast<uint32_t>(GL_SRC_COLOR));
}

TEST(GLState, ForgetMakesTheNextApplySetEverything)
{
    FakeGL gl;
    GLState cache(FakeGL::Driver());
    cache.Apply(PipelineState::Opaque());
    gl.calls.clear();
    cache.Apply(PipelineState::Opaque());
    EXPECT_TRUE(gl.calls.empty());

    cache.Forget();
    EXPECT_FALSE(cache.IsKnown());
    // The world changed behind the cache: a vandal turned blending on.
    gl.state.blendEnable = 1;
    gl.state.colorMask[3] = 0;
    cache.Apply(PipelineState::Opaque());
    EXPECT_EQ(gl.state.blendEnable, 0);
    EXPECT_EQ(gl.state.colorMask[3], 1);
    EXPECT_GE(gl.calls.size(), 8u);
}

TEST(GLState, CaptureReadsEverythingAndRestoreGivesItBack)
{
    FakeGL gl;
    gl.state = Hostile();
    GLState cache(FakeGL::Driver());
    const PipelineState captured = cache.Capture();
    EXPECT_EQ(captured, Hostile());

    // A frame's worth of states, the scissor box moved by a clear included.
    cache.Apply(PipelineState::Opaque());
    cache.Apply(PipelineState::PremultipliedOver().WithScissor(1, 1, 2, 2));
    cache.Apply(PipelineState::Screen().WithMask(false, false, true, true));
    EXPECT_NE(gl.state, Hostile());

    cache.Restore(captured);
    EXPECT_EQ(gl.state, Hostile());
}

TEST(GLState, RestoreAlsoPutsBackTheBoxOfADisabledScissor)
{
    FakeGL gl;
    gl.state = PipelineState::Opaque();
    gl.state.scissorX = 9;
    gl.state.scissorY = 9;
    gl.state.scissorWidth = 99;
    gl.state.scissorHeight = 99; // disabled, but the host keeps a box
    GLState cache(FakeGL::Driver());
    const PipelineState captured = cache.Capture();
    cache.Apply(PipelineState::Opaque().WithScissor(0, 0, 4, 4)); // a windowed clear
    cache.Apply(PipelineState::Opaque());
    cache.Restore(captured);
    EXPECT_EQ(gl.state, captured);
}

TEST(GLState, HostClipIsTheCapturedScissorAndOnCallerAppliesIt)
{
    FakeGL gl;
    gl.state = Hostile();
    GLState cache(FakeGL::Driver());
    cache.Capture();
    EXPECT_TRUE(cache.IsHostClipEnabled());
    const PipelineState s = cache.OnCaller(PipelineState::PremultipliedOver());
    EXPECT_EQ(s.scissorEnable, 1);
    EXPECT_EQ(s.scissorX, 5);
    EXPECT_EQ(s.scissorWidth, 70);

    FakeGL plain;
    GLState cache2(FakeGL::Driver());
    cache2.Capture();
    EXPECT_FALSE(cache2.IsHostClipEnabled());
    EXPECT_EQ(cache2.OnCaller(PipelineState::Opaque().WithScissor(1, 2, 3, 4)).scissorEnable, 0);
}

TEST(GLState, CaptureHostClipReadsOnlyTheScissor)
{
    FakeGL gl;
    gl.state = Hostile();
    GLState cache(FakeGL::Driver());
    cache.CaptureHostClip();
    EXPECT_FALSE(cache.IsKnown());
    EXPECT_TRUE(cache.IsHostClipEnabled());
    // One enable query and one box query: nothing else of the host's state.
    EXPECT_EQ(gl.calls.size(), 2u);
}

TEST(GLState, CaptureCostsAboutSixteenQueries)
{
    FakeGL gl;
    GLState cache(FakeGL::Driver());
    cache.Capture();
    EXPECT_GE(gl.calls.size(), 14u);
    EXPECT_LE(gl.calls.size(), 18u);
}
