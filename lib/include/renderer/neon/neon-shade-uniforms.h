#ifndef _EDGE_LIGHTING_NEON_SHADE_UNIFORMS_H_
#define _EDGE_LIGHTING_NEON_SHADE_UNIFORMS_H_

#include "gl/uniform-set.h"

#include <glm/glm.hpp>

namespace EdgeLighting
{
    /// Every value the neon's shading passes (pass 1b, the field bake, the edge
    /// ring) take, in one list that both sends them and builds the pass's reuse
    /// key, so an uploaded value is a keyed one. A new shading uniform joins it.
    ///
    /// Not here, and named by the key itself: the textures, by their Stamp, and the
    /// map onto the gather buffer, which the ring takes from another region.
#define NEON_SHADE_UNIFORMS(X)                       \
    X(glm::mat4, uMVP, mvp)                          \
    X(glm::vec2, uRectSize, rectSize)                \
    X(float, uCornerRadius, cornerRadius)            \
    X(float, uResolutionScale, resolutionScale)      \
    X(int, uBlitOwnsCut, blitOwnsCut)                \
    X(float, uLineWidth, lineWidth)                  \
    X(float, uFilamentFalloff, filamentFalloff)      \
    X(float, uIntensity, intensity)                  \
    X(float, uHuePhase, huePhase)                    \
    X(float, uGlowRadius, glowRadius)                \
    X(float, uBloomStrength, bloomStrength)          \
    X(int, uGlowSide, glowSide)                      \
    X(float, uGlowSideSoftness, glowSideSoftness)    \
    X(float, uInsideCutoff, insideCutoff)            \
    X(float, uInsideCutoffSoftness, insideCutoffSoftness)   \
    X(float, uOutsideCutoff, outsideCutoff)          \
    X(float, uOutsideCutoffSoftness, outsideCutoffSoftness) \
    X(int, uWinding, winding)                        \
    X(int, uPerimeterUnread, perimeterUnread)        \
    X(int, uUniformCover, uniformCover)              \
    X(glm::vec4, uGlowCoverLayout, glowCoverLayout)  \
    X(glm::vec2, uGlowCoverSplit, glowCoverSplit)    \
    X(float, uQuadMargin, quadMargin)                \
    X(float, uCornerSkip, cornerSkip)

    typedef struct NeonShadeUniforms
    {
        EL_UNIFORM_SET_MEMBERS(NEON_SHADE_UNIFORMS)
        EL_UNIFORM_SET_APPEND(NEON_SHADE_UNIFORMS)
    } NeonShadeUniforms;
}

#endif // _EDGE_LIGHTING_NEON_SHADE_UNIFORMS_H_
