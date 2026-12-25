#ifndef _EDGE_LIGHTING_NEON_BATCH_BLOCK_H_
#define _EDGE_LIGHTING_NEON_BATCH_BLOCK_H_

#include "renderer/neon/neon-tuning.h"

#include <glm/glm.hpp>

namespace EdgeLighting
{
    /// One rect as the batched composites read it: the C++ twin of `BatchRect`
    /// in neon-batch.glsl. Every member is a vec4, so std140 and C++ lay it
    /// out alike; `neon-scale-check uniforms` holds the block's size to the
    /// driver's. Positions are in the effect's frame, px, y up.
    typedef struct NeonBatchRect
    {
        glm::vec4 centerHalf{0.0f}; ///< Centre, half size.
        glm::vec4 shape{0.0f};      ///< Corner radius, glowSide, glowSideSoftness, opaqueMode.
        glm::vec4 cut{0.0f};        ///< The glow's inside size, softness, outside size, softness.
        glm::vec4 fillCut{0.0f};    ///< The opaque fill's.
        glm::vec4 uvMap{0.0f};      ///< Rect-local px to the rect's window uv: scale, offset.
        glm::vec4 bandOuter{0.0f};  ///< Lit band: lo, hi.
        glm::vec4 bandHole{0.0f};
        glm::vec4 ringOuter{0.0f};  ///< Edge ring: lo, hi.
        glm::vec4 ringHole{0.0f};
        glm::vec4 tiles{0.0f};      ///< Crossing tiles: first, count.
    } NeonBatchRect;

    /// A piece of one rect's ring that a lower ring draws, shaded at full
    /// resolution into the crossing atlas (neon-batch-tiles.h).
    typedef struct NeonBatchTile
    {
        glm::vec4 box{0.0f};    ///< Frame px, lo, hi; whole pixels.
        glm::vec4 offset{0.0f}; ///< .xy: the atlas texel of p is floor(p) + .xy.
    } NeonBatchTile;

    /// The whole `BatchBlock`.
    typedef struct NeonBatchBlockData
    {
        glm::vec4 info{0.0f}; ///< .x: the number of rects, back to front.
        NeonBatchRect rects[NEON_BATCH_RECTS];
        NeonBatchTile tiles[NEON_BATCH_TILES];
    } NeonBatchBlockData;

    static_assert(sizeof(NeonBatchRect) == 10 * sizeof(glm::vec4), "std140: ten vec4s");
    static_assert(sizeof(NeonBatchTile) == 2 * sizeof(glm::vec4), "std140: two vec4s");
    static_assert(sizeof(NeonBatchBlockData) == sizeof(glm::vec4) + NEON_BATCH_RECTS * sizeof(NeonBatchRect) +
                                                    NEON_BATCH_TILES * sizeof(NeonBatchTile),
                  "BatchBlock has no padding");
}

#endif // _EDGE_LIGHTING_NEON_BATCH_BLOCK_H_
