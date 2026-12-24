#include "renderer/neon/neon-rect-state.h"
#include "renderer/neon/mesh-upload.h"
#include "renderer/neon/neon-batch-cells.h"
#include "renderer/neon/neon-geometry.h"
#include "renderer/neon/neon-glow-cover-layout.h"
#include "util/geometry-utils.h"
#include "util/log-util.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace EdgeLighting
{
    namespace
    {
        using namespace NeonGeometry;
        using namespace NeonDetail;
    }

    void NeonDetail::Mesh::Upload(const float *data, size_t floatCount)
    {
        if (MeshUploadIsRedundant(last, vertexArray.HoldsData(), data, floatCount))
        {
            count = static_cast<int>(floatCount / 2);
            return;
        }
        vertexArray.SetVertexData(data, floatCount * sizeof(float), GL_DYNAMIC_DRAW);
        stamp.Bump();
        last.assign(data, data + floatCount);
        count = static_cast<int>(floatCount / 2);
    }

    void NeonDetail::Mesh::Draw()
    {
        vertexArray.DrawArrays(GL_TRIANGLES, count);
    }

    NeonDetail::LazyBake::Decision NeonDetail::LazyBake::Decide(const glm::ivec2 &frameViewport,
                                                                    uint64_t frameGradientVersion, bool firstFrame,
                                                                    float frameIntensity, bool intensityMoving)
    {
        if (frameViewport != viewport || frameGradientVersion != gradientVersion)
        {
            viewport = frameViewport;
            gradientVersion = frameGradientVersion;
            Invalidate();
        }
        Decision decision;
        if (current)
        {
            decision.use = true;
            if (frameIntensity != intensity)
            {
                // Scaled while the intensity moves below the bake's - whose
                // quad covers this one's - and baked again, exactly, when it
                // climbs past it or stops anywhere else.
                if (intensityMoving && frameIntensity >= 0.0f && frameIntensity < intensity)
                {
                    decision.gain = frameIntensity / intensity;
                }
                else
                {
                    decision.bake = true;
                }
            }
        }
        else if (settled)
        {
            decision.bake = true;
            decision.use = true;
        }
        else if (firstFrame)
        {
            decision.bake = true;
        }
        else
        {
            settled = true;
        }
        return decision;
    }

    bool NeonRectState::glowCoverUnread(const InstanceConfig &config) const
    {
        return !bypasses(NeonBypass::GLOW_COVER_UNREAD) && IsGlowCoverUnread(config.neon.segmentBoosts, config);
    }

    glm::vec2 NeonRectState::frameCentre(const glm::ivec2 &viewport) const
    {
        const InstanceConfig &config = mCurrentConfig;
        return glm::vec2(config.geometry.position.x + config.geometry.width * 0.5f,
                         static_cast<float>(viewport.y) - config.geometry.position.y - config.geometry.height * 0.5f);
    }

    glm::mat4 NeonRectState::frameMVP(const glm::ivec2 &viewport) const
    {
        return glm::ortho(0.0f, static_cast<float>(viewport.x), 0.0f, static_cast<float>(viewport.y), -1.0f, 1.0f) *
               glm::translate(glm::mat4(1.0f), glm::vec3(frameCentre(viewport), 0.0f));
    }
}
