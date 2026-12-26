#ifndef _EDGE_LIGHTING_NEON_RECT_BLOCK_H_
#define _EDGE_LIGHTING_NEON_RECT_BLOCK_H_

#include "renderer/neon/neon-shade-uniforms.h"
#include "renderer/neon/neon-tuning.h"

#include <cstddef>

namespace EdgeLighting
{
    /// One rect's values as the shading reads them: the C++ twin of `NeonRect` in
    /// neon-common.glsl, in std140. A disagreement with the shader is silent
    /// garbage, so the offsets are pinned here and `neon-scale-check uniforms`
    /// compares them with the driver's.
    ///
    /// Filled from @ref NeonShadeUniforms by @ref PackNeonRect, so an uploaded
    /// value is a keyed one. uMVP, uResolutionScale and uBlitOwnsCut belong to the
    /// pass and stay plain uniforms.
    typedef struct NeonRectData
    {
        float rectSize[2];
        float cornerRadius;
        float lineWidth;
        float filamentFalloff;
        float intensity;
        float huePhase;
        float glowRadius;
        float bloomStrength;
        int glowSide;
        float glowSideSoftness;
        float insideCutoff;
        float insideCutoffSoftness;
        float outsideCutoff;
        float outsideCutoffSoftness;
        int winding;
        int perimeterUnread;
        int uniformCover;
        float quadMargin;
        float cornerSkip;
        alignas(16) float glowCoverLayout[4];
        float glowCoverSplit[2];
        float pad[2]; ///< Rounds the struct to the 16 std140 pads an array element to.
    } NeonRectData;

    /// The whole block: one element per slot.
    typedef struct NeonRectBlockData
    {
        NeonRectData rects[NEON_RECT_SLOTS];
    } NeonRectBlockData;

    /// The members with their std140 byte offsets, X(name, offset), for the CPU
    /// test and the driver check.
#define NEON_RECT_BLOCK_MEMBERS(X)       \
    X(rectSize, 0)                       \
    X(cornerRadius, 8)                   \
    X(lineWidth, 12)                     \
    X(filamentFalloff, 16)               \
    X(intensity, 20)                     \
    X(huePhase, 24)                      \
    X(glowRadius, 28)                    \
    X(bloomStrength, 32)                 \
    X(glowSide, 36)                      \
    X(glowSideSoftness, 40)              \
    X(insideCutoff, 44)                  \
    X(insideCutoffSoftness, 48)          \
    X(outsideCutoff, 52)                 \
    X(outsideCutoffSoftness, 56)         \
    X(winding, 60)                       \
    X(perimeterUnread, 64)               \
    X(uniformCover, 68)                  \
    X(quadMargin, 72)                    \
    X(cornerSkip, 76)                    \
    X(glowCoverLayout, 80)               \
    X(glowCoverSplit, 96)

#define EL_RECT_OFFSET_CHECK(member, offset) \
    static_assert(offsetof(NeonRectData, member) == (offset), "NeonRectData::" #member " is off its std140 offset");
    NEON_RECT_BLOCK_MEMBERS(EL_RECT_OFFSET_CHECK)
#undef EL_RECT_OFFSET_CHECK
    static_assert(sizeof(NeonRectData) == 112, "std140 pads a struct array element to 112 bytes here");
    static_assert(sizeof(NeonRectBlockData) == 112 * NEON_RECT_SLOTS, "the block is one element per slot");

    /// The shading's per-rect values, for slot 0. Unused bytes are zero, so equal
    /// values give equal bytes and the upload is skipped.
    inline NeonRectBlockData PackNeonRect(const NeonShadeUniforms &u)
    {
        NeonRectBlockData block{};
        NeonRectData &r = block.rects[0];
        r.rectSize[0] = u.rectSize.x;
        r.rectSize[1] = u.rectSize.y;
        r.cornerRadius = u.cornerRadius;
        r.lineWidth = u.lineWidth;
        r.filamentFalloff = u.filamentFalloff;
        r.intensity = u.intensity;
        r.huePhase = u.huePhase;
        r.glowRadius = u.glowRadius;
        r.bloomStrength = u.bloomStrength;
        r.glowSide = u.glowSide;
        r.glowSideSoftness = u.glowSideSoftness;
        r.insideCutoff = u.insideCutoff;
        r.insideCutoffSoftness = u.insideCutoffSoftness;
        r.outsideCutoff = u.outsideCutoff;
        r.outsideCutoffSoftness = u.outsideCutoffSoftness;
        r.winding = u.winding;
        r.perimeterUnread = u.perimeterUnread;
        r.uniformCover = u.uniformCover;
        r.quadMargin = u.quadMargin;
        r.cornerSkip = u.cornerSkip;
        r.glowCoverLayout[0] = u.glowCoverLayout.x;
        r.glowCoverLayout[1] = u.glowCoverLayout.y;
        r.glowCoverLayout[2] = u.glowCoverLayout.z;
        r.glowCoverLayout[3] = u.glowCoverLayout.w;
        r.glowCoverSplit[0] = u.glowCoverSplit.x;
        r.glowCoverSplit[1] = u.glowCoverSplit.y;
        return block;
    }
}

#endif // _EDGE_LIGHTING_NEON_RECT_BLOCK_H_
