// CPU tests for the uniform handles (gl/uniform.h). No GL context: the value
// cache and the null handle are exercised, which never reach a GL function. A
// handle that resolves and uploads is covered by `neon-scale-check uniforms`.
#include "gl/uniform.h"

#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include <limits>
#include <type_traits>
#include <utility>

using namespace EdgeLighting;

namespace
{
    template <typename H, typename V, typename = void>
    struct CanSet : std::false_type
    {
    };

    template <typename H, typename V>
    struct CanSet<H, V, std::void_t<decltype(std::declval<H &>().Set(std::declval<V>()))>> : std::true_type
    {
    };
}

TEST(UniformValueCache, FirstValueUploadsEvenWhenItIsZero)
{
    UniformValueCache<float> cache;
    EXPECT_TRUE(cache.Update(0.0f));
}

TEST(UniformValueCache, SameValueIsSkippedAndNewValueUploads)
{
    UniformValueCache<glm::vec3> cache;
    EXPECT_TRUE(cache.Update(glm::vec3(1, 2, 3)));
    EXPECT_FALSE(cache.Update(glm::vec3(1, 2, 3)));
    EXPECT_TRUE(cache.Update(glm::vec3(1, 2, 4)));
    EXPECT_FALSE(cache.Update(glm::vec3(1, 2, 4)));
    EXPECT_TRUE(cache.Update(glm::vec3(1, 2, 3)));
}

TEST(UniformValueCache, NanIsNeverEqualSoItUploadsEveryTime)
{
    UniformValueCache<float> cache;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    EXPECT_TRUE(cache.Update(nan));
    EXPECT_TRUE(cache.Update(nan));
}

TEST(UniformValueCache, MatrixCompareIsPerElement)
{
    UniformValueCache<glm::mat4> cache;
    glm::mat4 m(1.0f);
    EXPECT_TRUE(cache.Update(m));
    EXPECT_FALSE(cache.Update(m));
    m[3][1] = 0.5f;
    EXPECT_TRUE(cache.Update(m));
}

TEST(Uniform, DefaultHandleIsNullAndIgnoresEveryWrite)
{
    // Reaching GL here would call a null glad pointer and crash the test.
    Uniform<int> i;
    Uniform<float> f;
    Uniform<glm::vec2> v2;
    Uniform<glm::vec3> v3;
    Uniform<glm::vec4> v4;
    Uniform<glm::mat4> m4;
    EXPECT_TRUE(i.IsNull());
    i.Set(3);
    f.Set(1.0f);
    v2.Set(glm::vec2(1));
    v3.Set(glm::vec3(1));
    v4.Set(glm::vec4(1));
    m4.Set(glm::mat4(1.0f));
}

TEST(Uniform, ARemovedUniformResolvesToTheNullLocation)
{
    Uniform<float> removed(-1);
    EXPECT_TRUE(removed.IsNull());
    removed.Set(2.0f);
    EXPECT_EQ(removed.GetLocation(), -1);
}

TEST(Uniform, AResolvedHandleIsNotNull)
{
    Uniform<float> found(4);
    EXPECT_FALSE(found.IsNull());
    EXPECT_EQ(found.GetLocation(), 4);
}

TEST(Uniform, AValueOfAnotherTypeIsACompileError)
{
    static_assert(CanSet<Uniform<float>, float>::value, "the declared type sets");
    static_assert(!CanSet<Uniform<float>, int>::value, "an int to a float uniform is refused");
    static_assert(!CanSet<Uniform<int>, bool>::value, "a bool to an int uniform is refused");
    static_assert(!CanSet<Uniform<int>, float>::value, "a float to an int uniform is refused");
    static_assert(CanSet<Uniform<glm::vec2>, glm::vec2>::value, "a vec2 sets");
    SUCCEED();
}

TEST(UniformArray, NullHandleAndEmptyCountsAreNoOps)
{
    UniformArray<glm::vec4> array;
    const glm::vec4 values[2] = {glm::vec4(1), glm::vec4(2)};
    EXPECT_TRUE(array.IsNull());
    array.Set(values, 2);
    array.Set(values, 0);
    array.Set(nullptr, 2);
}
