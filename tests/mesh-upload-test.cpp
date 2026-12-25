// CPU test for the neon mesh's identical-upload skip (I130).
#include "renderer/neon/neon-rect-targets.h"

#include <gtest/gtest.h>

#include <vector>

using namespace EdgeLighting;

TEST(MeshUploadTest, IdenticalVerticesIntoALiveBufferAreRedundant)
{
    const std::vector<float> last{0.f, 1.f, 2.f, 3.f};
    const float next[] = {0.f, 1.f, 2.f, 3.f};
    EXPECT_TRUE(MeshUploadIsRedundant(last, true, next, 4));
}

TEST(MeshUploadTest, AChangedFloatOrCountIsNotRedundant)
{
    const std::vector<float> last{0.f, 1.f, 2.f, 3.f};
    const float changed[] = {0.f, 1.f, 2.f, 3.0001f};
    EXPECT_FALSE(MeshUploadIsRedundant(last, true, changed, 4));
    EXPECT_FALSE(MeshUploadIsRedundant(last, true, changed, 2));
}

TEST(MeshUploadTest, AnEmptyOrLostBufferIsNeverSkipped)
{
    // A context loss leaves the kept copy equal to the new vertices, but the
    // new buffer holds nothing: the upload must happen.
    const std::vector<float> last{0.f, 1.f};
    const float same[] = {0.f, 1.f};
    EXPECT_FALSE(MeshUploadIsRedundant(last, false, same, 2));
    EXPECT_FALSE(MeshUploadIsRedundant({}, false, same, 0));
}

TEST(MeshUploadTest, ComparesBytesNotValues)
{
    const std::vector<float> last{0.0f};
    const float negativeZero[] = {-0.0f};
    EXPECT_FALSE(MeshUploadIsRedundant(last, true, negativeZero, 1));
}
