// CPU tests for the neon's per-rect uniform block: every shade uniform is
// either one of the three pass-level plain uniforms or reaches the block's
// bytes, so an uploaded value cannot go missing from the shader's block. The
// std140 offsets are pinned by static_asserts in the header; the driver's
// view of them is checked by `neon-scale-check uniforms`.
#include "renderer/neon/neon-rect-block.h"

#include <gtest/gtest.h>

#include <cstring>
#include <string>

using namespace EdgeLighting;

namespace
{
    bool BytesEqual(const NeonRectBlockData &a, const NeonRectBlockData &b)
    {
        return std::memcmp(&a, &b, sizeof(a)) == 0;
    }

    /// The values that differ per PASS, not per rect, and so are not in the block.
    bool IsPassLevel(const std::string &uniform)
    {
        return uniform == "uMVP" || uniform == "uResolutionScale" || uniform == "uBlitOwnsCut";
    }
}

TEST(NeonRectBlockTest, EveryPerRectUniformReachesTheBlock)
{
    const NeonRectBlockData base = PackNeonRect(NeonShadeUniforms{});
#define EL_TEST_MOVE(type, uniform, member)                                         \
    {                                                                               \
        NeonShadeUniforms moved;                                                    \
        moved.member = type(1);                                                     \
        const bool changed = !BytesEqual(PackNeonRect(moved), base);                \
        EXPECT_EQ(changed, !IsPassLevel(#uniform))                                  \
            << #uniform << (changed ? " is in the block but listed pass-level"      \
                                    : " is per-rect but never reaches the block"); \
    }
    NEON_SHADE_UNIFORMS(EL_TEST_MOVE)
#undef EL_TEST_MOVE
}

TEST(NeonRectBlockTest, EqualValuesGiveEqualBytes)
{
    NeonShadeUniforms a;
    NeonShadeUniforms b;
    a.glowRadius = b.glowRadius = 12.5f;
    EXPECT_TRUE(BytesEqual(PackNeonRect(a), PackNeonRect(b)));
}

TEST(NeonRectBlockTest, MembersLandAtTheirStd140Offsets)
{
    NeonShadeUniforms u;
    u.rectSize = glm::vec2(3.0f, 4.0f);
    u.quadMargin = 7.0f;
    u.glowCoverLayout = glm::vec4(1.0f, 2.0f, 5.0f, 6.0f);
    u.glowCoverSplit = glm::vec2(8.0f, 9.0f);
    const NeonRectBlockData block = PackNeonRect(u);
    const unsigned char *bytes = reinterpret_cast<const unsigned char *>(&block);
    auto at = [&](size_t offset)
    {
        float v = 0.0f;
        std::memcpy(&v, bytes + offset, sizeof(v));
        return v;
    };
    EXPECT_EQ(at(0), 3.0f);
    EXPECT_EQ(at(4), 4.0f);
    EXPECT_EQ(at(72), 7.0f);
    EXPECT_EQ(at(80), 1.0f);
    EXPECT_EQ(at(92), 6.0f);
    EXPECT_EQ(at(96), 8.0f);
    EXPECT_EQ(at(100), 9.0f);
}
