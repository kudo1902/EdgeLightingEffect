// The config a neon rect's passes read. An animated value reaches the renderer
// unclamped (only SetConfig applies the field table's range), so the instance floors
// the two the shader's grade cannot take below 0. CPU only: nothing is initialised.
#include "renderer/neon/neon-instance.h"
#include "renderer/neon/neon-programs.h"

#include <gtest/gtest.h>

using namespace EdgeLighting;

namespace
{
    /// The intensity and bloom strength the passes are given for @p rect.
    glm::vec2 GainsReadFor(const NeonRectConfig &rect)
    {
        NeonPrograms programs;
        NeonDetail::EmissionAtlas atlas;
        NeonInstance instance(programs, atlas, 0);
        NeonLayerInputs layer;
        layer.enable = true;
        instance.OnConfigChanged(rect, Shape(), layer);
        return {instance.mCurrentConfig.neon.intensity, instance.mCurrentConfig.neon.bloomStrength};
    }
} // namespace

TEST(NeonInstanceConfigTest, ANegativeIntensityOrBloomIsReadAsZero)
{
    for (const float negative : {-1.0e-3f, -0.02f, -3.0f, -1.0e20f})
    {
        // Arrange
        NeonRectConfig rect;
        rect.enable = true;
        rect.intensity = negative;
        rect.bloomStrength = negative;

        // Act
        const glm::vec2 gains = GainsReadFor(rect);

        // Assert
        EXPECT_EQ(gains.x, 0.0f) << "intensity " << negative;
        EXPECT_EQ(gains.y, 0.0f) << "bloomStrength " << negative;
    }
}

TEST(NeonInstanceConfigTest, IntensityAndBloomFromZeroUpAreReadAsTheyAre)
{
    for (const float gain : {0.0f, 1.0e-3f, 1.0f, 5000.0f})
    {
        NeonRectConfig rect;
        rect.enable = true;
        rect.intensity = gain;
        rect.bloomStrength = gain;

        const glm::vec2 gains = GainsReadFor(rect);

        EXPECT_EQ(gains.x, gain);
        EXPECT_EQ(gains.y, gain);
    }
}
