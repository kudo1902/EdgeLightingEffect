#ifndef _EDGE_LIGHTING_NEON_SHADE_UNIFORMS_H_
#define _EDGE_LIGHTING_NEON_SHADE_UNIFORMS_H_

#include "gl/uniform-set.h"

#include <glm/glm.hpp>

namespace EdgeLighting
{
    /// Every VALUE the neon's shading passes (pass 1b, the field bake, the edge
    /// ring) are handed as a uniform, in one list, so that the pass's reuse key
    /// is built from exactly what the shader reads: a uniform that is uploaded
    /// is a uniform that is keyed. Texture units are not here (a texture is
    /// named by its Stamp in the key), and neither is the map onto the gather
    /// buffer (uGatherUVScale / uGatherUVOffset), which the key names beside
    /// the gather's stamp: the ring sets it from another region than pass 1b.
    ///
    /// The list is the value half of NeonUniforms::Shade, in the order the
    /// upload sets them. Add a uniform to the shading and it joins this list
    /// and the key moves with it.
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
