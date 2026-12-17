// CPU tests for PipelineState (gl/pipeline-state.h): the presets, the
// modifiers and the byte comparison. No GL context: nothing here calls GL.
#include "gl/pipeline-state.h"

#include <gtest/gtest.h>

#include <cstring>
#include <type_traits>

using namespace EdgeLighting;

TEST(PipelineState, HasNoPaddingAndIsPlainData)
{
    EXPECT_TRUE(std::has_unique_object_representations_v<PipelineState>);
    EXPECT_TRUE(std::is_trivially_copyable_v<PipelineState>);
    EXPECT_EQ(sizeof(PipelineState), 60u);
}

TEST(PipelineState, EveryPresetTurnsDepthStencilCullAndScissorOff)
{
    const PipelineState presets[] = {PipelineState::Opaque(), PipelineState::PremultipliedOver(),
                                     PipelineState::StraightOver(), PipelineState::Screen()};
    for (const PipelineState &p : presets)
    {
        EXPECT_EQ(p.depthTest, 0);
        EXPECT_EQ(p.stencilTest, 0);
        EXPECT_EQ(p.cullEnable, 0);
        EXPECT_EQ(p.scissorEnable, 0);
        EXPECT_EQ(p.blendEquationRgb, static_cast<uint32_t>(GL_FUNC_ADD));
        EXPECT_EQ(p.blendEquationAlpha, static_cast<uint32_t>(GL_FUNC_ADD));
        for (int i = 0; i < 4; ++i)
        {
            EXPECT_EQ(p.colorMask[i], 1);
        }
        EXPECT_EQ(p.reserved[0], 0);
        EXPECT_EQ(p.reserved[1], 0);
    }
}

TEST(PipelineState, PresetsNameTheirBlend)
{
    EXPECT_EQ(PipelineState::Opaque().blendEnable, 0);

    const PipelineState pm = PipelineState::PremultipliedOver();
    EXPECT_EQ(pm.blendEnable, 1);
    EXPECT_EQ(pm.blendSrcRgb, static_cast<uint32_t>(GL_ONE));
    EXPECT_EQ(pm.blendDstRgb, static_cast<uint32_t>(GL_ONE_MINUS_SRC_ALPHA));
    EXPECT_EQ(pm.blendSrcAlpha, static_cast<uint32_t>(GL_ONE));
    EXPECT_EQ(pm.blendDstAlpha, static_cast<uint32_t>(GL_ONE_MINUS_SRC_ALPHA));

    const PipelineState so = PipelineState::StraightOver();
    EXPECT_EQ(so.blendSrcRgb, static_cast<uint32_t>(GL_SRC_ALPHA));
    EXPECT_EQ(so.blendSrcAlpha, static_cast<uint32_t>(GL_SRC_ALPHA));

    const PipelineState sc = PipelineState::Screen();
    EXPECT_EQ(sc.blendEnable, 1);
    EXPECT_EQ(sc.blendSrcRgb, static_cast<uint32_t>(GL_ONE_MINUS_DST_COLOR));
    EXPECT_EQ(sc.blendDstRgb, static_cast<uint32_t>(GL_ONE));
    EXPECT_EQ(sc.blendSrcAlpha, static_cast<uint32_t>(GL_ONE_MINUS_DST_ALPHA));
    EXPECT_EQ(sc.blendDstAlpha, static_cast<uint32_t>(GL_ONE));
}

TEST(PipelineState, ModifiersReturnCopiesAndLeaveTheOriginal)
{
    const PipelineState base = PipelineState::PremultipliedOver();
    const PipelineState masked = base.WithMask(true, false, true, false);
    EXPECT_EQ(base.colorMask[1], 1);
    EXPECT_EQ(masked.colorMask[0], 1);
    EXPECT_EQ(masked.colorMask[1], 0);
    EXPECT_EQ(masked.colorMask[2], 1);
    EXPECT_EQ(masked.colorMask[3], 0);
    EXPECT_NE(base, masked);

    const PipelineState clipped = base.WithScissor(3, 4, 50, 60);
    EXPECT_EQ(base.scissorEnable, 0);
    EXPECT_EQ(clipped.scissorEnable, 1);
    EXPECT_EQ(clipped.scissorX, 3);
    EXPECT_EQ(clipped.scissorY, 4);
    EXPECT_EQ(clipped.scissorWidth, 50);
    EXPECT_EQ(clipped.scissorHeight, 60);
}

TEST(PipelineState, WithoutScissorAndWithoutBlendNormalise)
{
    // Two "off" states reached by different routes are the same bytes.
    EXPECT_EQ(PipelineState::Opaque().WithScissor(1, 2, 3, 4).WithoutScissor(), PipelineState::Opaque());
    EXPECT_EQ(PipelineState::Screen().WithoutBlend(), PipelineState::Opaque());
    EXPECT_EQ(PipelineState::PremultipliedOver().WithoutBlend().blendEnable, 0);
}

TEST(PipelineState, WithBlendTurnsBlendingOnAndLeavesTheEquation)
{
    const PipelineState s = PipelineState::Opaque().WithBlend(GL_ZERO, GL_ONE, GL_ZERO, GL_ONE);
    EXPECT_EQ(s.blendEnable, 1);
    EXPECT_EQ(s.blendSrcRgb, static_cast<uint32_t>(GL_ZERO));
    EXPECT_EQ(s.blendDstAlpha, static_cast<uint32_t>(GL_ONE));
    EXPECT_EQ(s.blendEquationRgb, static_cast<uint32_t>(GL_FUNC_ADD));
}

TEST(PipelineState, EqualityIsByteEqualityAndSeesEveryField)
{
    const PipelineState a = PipelineState::PremultipliedOver();
    PipelineState b = a;
    EXPECT_EQ(a, b);
    EXPECT_EQ(std::memcmp(&a, &b, sizeof(a)), 0);

    // Each field, changed alone, breaks equality.
    auto differs = [&](auto change)
    {
        PipelineState c = a;
        change(c);
        return c != a;
    };
    EXPECT_TRUE(differs([](PipelineState &s) { s.blendEnable = 0; }));
    EXPECT_TRUE(differs([](PipelineState &s) { s.blendSrcRgb = GL_ZERO; }));
    EXPECT_TRUE(differs([](PipelineState &s) { s.blendDstRgb = GL_ZERO; }));
    EXPECT_TRUE(differs([](PipelineState &s) { s.blendSrcAlpha = GL_ZERO; }));
    EXPECT_TRUE(differs([](PipelineState &s) { s.blendDstAlpha = GL_ZERO; }));
    EXPECT_TRUE(differs([](PipelineState &s) { s.blendEquationRgb = GL_MAX; }));
    EXPECT_TRUE(differs([](PipelineState &s) { s.blendEquationAlpha = GL_MAX; }));
    EXPECT_TRUE(differs([](PipelineState &s) { s.cullEnable = 1; }));
    EXPECT_TRUE(differs([](PipelineState &s) { s.cullFace = GL_FRONT; }));
    EXPECT_TRUE(differs([](PipelineState &s) { s.frontFace = GL_CW; }));
    EXPECT_TRUE(differs([](PipelineState &s) { s.depthTest = 1; }));
    EXPECT_TRUE(differs([](PipelineState &s) { s.depthMask = 0; }));
    EXPECT_TRUE(differs([](PipelineState &s) { s.stencilTest = 1; }));
    EXPECT_TRUE(differs([](PipelineState &s) { s.scissorEnable = 1; }));
    EXPECT_TRUE(differs([](PipelineState &s) { s.scissorX = 1; }));
    EXPECT_TRUE(differs([](PipelineState &s) { s.scissorHeight = 1; }));
    for (int i = 0; i < 4; ++i)
    {
        EXPECT_TRUE(differs([i](PipelineState &s) { s.colorMask[i] = 0; }));
    }
}
