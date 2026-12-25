#ifndef _EDGE_LIGHTING_NEON_BATCH_TILES_H_
#define _EDGE_LIGHTING_NEON_BATCH_TILES_H_

#include "renderer/neon/neon-batch-block.h"
#include "renderer/neon/neon-batch-cells.h"

#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>
#include <vector>

/// @file
/// Where two or more edge rings cross, the lowest index draws the pixel and
/// would read the other rects from their reduced windows: their lines go soft
/// for a ring's width. These are the pieces of each rect's ring that a LOWER
/// ring draws, computed on the CPU from the boxes the shaders test (snapped by
/// @ref EdgeLighting::NeonBatchCells::Snap), so that rect's full-resolution
/// light can be shaded into a tile of a crossing atlas and read from there.
///
/// A tile belongs to a rect, not to a crossing: E_k at full resolution is the
/// same whichever lower ring reads it, so no crossing needs an owner of its
/// own, and a rect's tiles never overlap.

namespace EdgeLighting
{
    namespace NeonBatchTiles
    {
        /// Whether two boxes (lo, hi) share area or an edge.
        inline bool Touches(const glm::vec4 &a, const glm::vec4 &b)
        {
            return a.x <= b.z && b.x <= a.z && a.y <= b.w && b.y <= a.w;
        }

        inline bool IsEmpty(const glm::vec4 &box)
        {
            return box.z <= box.x || box.w <= box.y;
        }

        inline glm::vec4 Intersect(const glm::vec4 &a, const glm::vec4 &b)
        {
            return glm::vec4(std::max(a.x, b.x), std::max(a.y, b.y), std::min(a.z, b.z), std::min(a.w, b.w));
        }

        /// The ring of @p r within @p frame as at most four disjoint boxes:
        /// bottom, top, left, right of the hole, or the outer box alone.
        inline void RingStrips(const NeonBatchRect &r, const glm::vec4 &frame, std::vector<glm::vec4> &out)
        {
            out.clear();
            auto push = [&](const glm::vec4 &box)
            {
                const glm::vec4 clipped = Intersect(box, frame);
                if (!IsEmpty(clipped))
                {
                    out.push_back(clipped);
                }
            };
            const glm::vec4 &o = r.ringOuter;
            const glm::vec4 &h = r.ringHole;
            if (IsEmpty(o))
            {
                return;
            }
            if (IsEmpty(h))
            {
                push(o);
                return;
            }
            push(glm::vec4(o.x, o.y, o.z, h.y));
            push(glm::vec4(o.x, h.w, o.z, o.w));
            push(glm::vec4(o.x, h.y, h.x, h.w));
            push(glm::vec4(h.z, h.y, o.z, h.w));
        }

        /// Replace boxes that touch by their bounding box until none do.
        inline void MergeTouching(std::vector<glm::vec4> &boxes)
        {
            for (size_t a = 0; a < boxes.size(); ++a)
            {
                for (size_t b = a + 1; b < boxes.size(); ++b)
                {
                    if (Touches(boxes[a], boxes[b]))
                    {
                        boxes[a] = glm::vec4(std::min(boxes[a].x, boxes[b].x), std::min(boxes[a].y, boxes[b].y),
                                             std::max(boxes[a].z, boxes[b].z), std::max(boxes[a].w, boxes[b].w));
                        boxes.erase(boxes.begin() + static_cast<std::ptrdiff_t>(b));
                        // The grown box may now touch one already passed, so
                        // start over.
                        a = static_cast<size_t>(-1);
                        break;
                    }
                }
            }
        }

        /// Fill @p block's tiles and each rect's (first, count) from the
        /// rects' ring boxes; a tile's offset is left 0 for @ref Pack.
        ///
        /// Within one strip of rect k the pieces that touch become their
        /// bounding box, which keeps a rect's tiles disjoint and inside its
        /// own ring. An annulus and a rectangle meet in at most two connected
        /// pieces, so each lower rect adds at most two per strip and four
        /// rects need at most NEON_BATCH_TILES = 4 * 2 * (1 + 2 + 3).
        ///
        /// @return the number of tiles.
        inline int Build(NeonBatchBlockData &block, const glm::vec2 &viewport)
        {
            const int count = std::min(static_cast<int>(block.info.x), static_cast<int>(NEON_BATCH_RECTS));
            const glm::vec4 frame(0.0f, 0.0f, viewport.x, viewport.y);
            std::vector<glm::vec4> own;
            std::vector<glm::vec4> lower;
            std::vector<glm::vec4> pieces;
            int used = 0;
            for (int k = 0; k < NEON_BATCH_RECTS; ++k)
            {
                const int first = used;
                if (k < count)
                {
                    RingStrips(block.rects[k], frame, own);
                    for (const glm::vec4 &strip : own)
                    {
                        pieces.clear();
                        for (int i = 0; i < k; ++i)
                        {
                            RingStrips(block.rects[i], frame, lower);
                            for (const glm::vec4 &other : lower)
                            {
                                const glm::vec4 piece = Intersect(strip, other);
                                if (!IsEmpty(piece))
                                {
                                    pieces.push_back(piece);
                                }
                            }
                        }
                        MergeTouching(pieces);
                        for (const glm::vec4 &piece : pieces)
                        {
                            if (used < NEON_BATCH_TILES)
                            {
                                block.tiles[used].box = piece;
                                block.tiles[used].offset = glm::vec4(0.0f);
                                ++used;
                            }
                        }
                    }
                }
                block.rects[k].tiles = glm::vec4(static_cast<float>(first), static_cast<float>(used - first), 0.0f, 0.0f);
            }
            return used;
        }

        /// Place @p block's first @p tiles tiles in one atlas, in shelves,
        /// tallest first, and write each one's offset: the atlas texel of a
        /// frame pixel is floor(p) + offset.
        ///
        /// @return the atlas size the tiles need.
        inline glm::ivec2 Pack(NeonBatchBlockData &block, int tiles)
        {
            int order[NEON_BATCH_TILES];
            glm::ivec2 size[NEON_BATCH_TILES];
            int widest = 0;
            long area = 0;
            for (int i = 0; i < tiles; ++i)
            {
                const glm::vec4 &box = block.tiles[i].box;
                order[i] = i;
                size[i] = glm::ivec2(static_cast<int>(box.z - box.x), static_cast<int>(box.w - box.y));
                widest = std::max(widest, size[i].x);
                area += static_cast<long>(size[i].x) * size[i].y;
            }
            std::stable_sort(order, order + tiles, [&](int a, int b) { return size[a].y > size[b].y; });
            // Roughly square, and never narrower than the widest tile.
            const int width = std::max(widest, static_cast<int>(std::ceil(std::sqrt(static_cast<double>(area)))));
            glm::ivec2 cursor(0);
            glm::ivec2 used(0);
            int shelf = 0;
            for (int n = 0; n < tiles; ++n)
            {
                const int i = order[n];
                if (cursor.x + size[i].x > width)
                {
                    cursor = glm::ivec2(0, cursor.y + shelf);
                    shelf = 0;
                }
                block.tiles[i].offset = glm::vec4(static_cast<float>(cursor.x) - block.tiles[i].box.x,
                                                  static_cast<float>(cursor.y) - block.tiles[i].box.y, 0.0f, 0.0f);
                shelf = std::max(shelf, size[i].y);
                used = glm::max(used, cursor + size[i]);
                cursor.x += size[i].x;
            }
            return used;
        }

        /// The atlas size to hold @p need when it is now @p now: whole steps,
        /// kept while it fits and is not far too big, so that a crossing that
        /// moves or breathes does not reallocate every frame.
        inline glm::ivec2 AtlasSize(const glm::ivec2 &now, const glm::ivec2 &need)
        {
            const glm::ivec2 rounded = (need + glm::ivec2(ATLAS_STEP - 1)) / ATLAS_STEP * ATLAS_STEP;
            const long nowArea = static_cast<long>(now.x) * now.y;
            const long wantArea = static_cast<long>(rounded.x) * rounded.y;
            const bool fits = now.x >= need.x && now.y >= need.y;
            if (fits && nowArea <= wantArea * ATLAS_SLACK)
            {
                return now;
            }
            // Growing keeps the other side, so two tiles taking turns to be
            // the larger settle on one size.
            const glm::ivec2 grown = glm::max(now, rounded);
            return static_cast<long>(grown.x) * grown.y <= wantArea * ATLAS_SLACK ? grown : rounded;
        }
    }
}

#endif // _EDGE_LIGHTING_NEON_BATCH_TILES_H_
