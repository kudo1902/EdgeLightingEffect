// CPU tests for the shade pass's NeonShadeUniforms: every member reaches the key.
#include "gl/pass-key.h"
#include "renderer/neon/neon-shade-uniforms.h"

#include <gtest/gtest.h>

using namespace EdgeLighting;

namespace
{
    PassKey KeyOf(const NeonShadeUniforms &u)
    {
        PassKey key;
        u.AppendTo(key);
        return key;
    }
}

TEST(NeonShadeUniformsTest, EqualValuesGiveEqualKeys)
{
    NeonShadeUniforms a;
    NeonShadeUniforms b;
    a.intensity = 1.5f;
    b.intensity = 1.5f;
    EXPECT_EQ(KeyOf(a), KeyOf(b));
}

TEST(NeonShadeUniformsTest, EveryMemberMovesTheKey)
{
    const NeonShadeUniforms base;
    const PassKey baseKey = KeyOf(base);
#define EL_TEST_MOVE(type, uniform, member)                              \
    {                                                                    \
        NeonShadeUniforms moved;                                         \
        moved.member = type(1);                                          \
        EXPECT_NE(KeyOf(moved), baseKey) << #uniform << " is not keyed"; \
    }
    NEON_SHADE_UNIFORMS(EL_TEST_MOVE)
#undef EL_TEST_MOVE
}

TEST(NeonShadeUniformsTest, SignedZeroIsAMiss)
{
    NeonShadeUniforms a;
    NeonShadeUniforms b;
    a.intensity = 0.0f;
    b.intensity = -0.0f;
    EXPECT_NE(KeyOf(a), KeyOf(b));
}
