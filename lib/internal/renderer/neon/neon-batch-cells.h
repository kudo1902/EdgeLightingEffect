#ifndef _EDGE_LIGHTING_NEON_BATCH_CELLS_H_
#define _EDGE_LIGHTING_NEON_BATCH_CELLS_H_

#include "renderer/neon/neon-batch-block.h"

#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>
#include <vector>

/// @file
/// The summed frame's blit, cut on the CPU into rectangles whose pixels all
/// need the same work. Deciding per pixel which rects light it (a loop, a
/// branch and a dependent fetch each) cost several times the single-rect blit
/// over the whole of every band, while the rects overlap on a small part of
/// it: so the pixels one rect can answer for alone are drawn by the ordinary
/// blit, and only the rest by neon-batch-blit.frag.

namespace EdgeLighting
{
    namespace NeonBatchCells
    {
        /// What the blit draws: triangles in the effect's frame, two floats a
        /// vertex. Together they cover every pixel in some rect's lit band and
        /// in no rect's ring, each once.
        typedef struct Plan
        {
            /// Per rect: pixels its own blit of the shared buffer answers for -
            /// the buffer is tonemap(sum E), so under that rect's mask it is the
            /// summed result wherever no other mask or light is at play.
            std::vector<float> plain[NEON_BATCH_RECTS];
            /// Pixels where a mask meets another rect's light or fill, which
            /// take the windows and neon-batch.glsl's formula.
            std::vector<float> mixed;
        } Plan;

        /// The same pixels as @p box (lo, hi; half open over pixel centres) with
        /// whole-pixel edges, so no centre lies on an edge and the rasteriser
        /// agrees with the shaders' box tests.
        inline glm::vec4 Snap(const glm::vec4 &box)
        {
            return glm::vec4(std::ceil(box.x - 0.5f), std::ceil(box.y - 0.5f), std::ceil(box.z - 0.5f),
                             std::ceil(box.w - 0.5f));
        }

        inline bool Holds(const glm::vec4 &box, const glm::vec2 &p)
        {
            return p.x >= box.x && p.y >= box.y && p.x < box.z && p.y < box.w;
        }

        /// Whether rect @p r's glow mask is 1 everywhere: no side to hide, no
        /// cutoff.
        inline bool IsUncut(const NeonBatchRect &r)
        {
            const float neutral = 0.5f * static_cast<float>(CUTOFF_NEUTRALISED);
            return r.shape.y == 0.0f && r.cut.x >= neutral && r.cut.z >= neutral;
        }

        /// A box holding every pixel rect @p r's opaque fill paints; @p frame
        /// where the fill has no outer edge.
        inline glm::vec4 FillReach(const NeonBatchRect &r, const glm::vec4 &frame)
        {
            const int mode = static_cast<int>(r.shape.w);
            const bool insideOnly = mode == 2; // OpaqueMode::INSIDE
            const bool outerEdge = r.fillCut.z < 0.5f * static_cast<float>(CUTOFF_NEUTRALISED);
            if (mode == 0)
            {
                return glm::vec4(0.0f);
            }
            if (!insideOnly && !outerEdge)
            {
                return frame;
            }
            const float grow = 2.0f + (insideOnly ? 0.0f : r.fillCut.z + r.fillCut.w);
            const glm::vec2 centre(r.centerHalf.x, r.centerHalf.y);
            const glm::vec2 extent = glm::vec2(r.centerHalf.z, r.centerHalf.w) + glm::vec2(grow);
            return glm::vec4(centre - extent, centre + extent);
        }

        inline void PushBox(std::vector<float> &out, const glm::vec4 &box)
        {
            const float v[12] = {box.x, box.y, box.z, box.y, box.z, box.w,
                                 box.x, box.y, box.z, box.w, box.x, box.w};
            out.insert(out.end(), v, v + 12);
        }

        /// @param block    The rects, their band and ring boxes already @ref Snap'ed.
        /// @param windows  Per rect, a box holding every pixel its window can
        ///                 light in the shared buffer.
        /// @param viewport The frame, px.
        inline Plan Build(const NeonBatchBlockData &block, const glm::vec4 (&windows)[NEON_BATCH_RECTS],
                          const glm::vec2 &viewport)
        {
            const int count = std::min(static_cast<int>(block.info.x), static_cast<int>(NEON_BATCH_RECTS));
            const glm::vec4 frame(0.0f, 0.0f, viewport.x, viewport.y);
            glm::vec4 window[NEON_BATCH_RECTS];
            glm::vec4 fill[NEON_BATCH_RECTS];
            std::vector<float> xs{frame.x, frame.z};
            std::vector<float> ys{frame.y, frame.w};
            for (int k = 0; k < count; ++k)
            {
                const NeonBatchRect &r = block.rects[k];
                window[k] = Snap(windows[k]);
                fill[k] = Snap(FillReach(r, frame));
                for (const glm::vec4 &box : {r.bandOuter, r.bandHole, r.ringOuter, r.ringHole, window[k], fill[k]})
                {
                    xs.push_back(glm::clamp(box.x, frame.x, frame.z));
                    xs.push_back(glm::clamp(box.z, frame.x, frame.z));
                    ys.push_back(glm::clamp(box.y, frame.y, frame.w));
                    ys.push_back(glm::clamp(box.w, frame.y, frame.w));
                }
            }
            for (std::vector<float> *edges : {&xs, &ys})
            {
                std::sort(edges->begin(), edges->end());
                edges->erase(std::unique(edges->begin(), edges->end()), edges->end());
            }

            // Which list a cell at @p p belongs to; nullptr for none.
            Plan plan;
            auto ownerOf = [&](const glm::vec2 &p) -> std::vector<float> *
            {
                unsigned bands = 0;
                unsigned lights = 0;
                bool cut = false;
                for (int k = 0; k < count; ++k)
                {
                    const NeonBatchRect &r = block.rects[k];
                    if (Holds(r.ringOuter, p) && !Holds(r.ringHole, p))
                    {
                        return nullptr;
                    }
                    bands |= (Holds(r.bandOuter, p) && !Holds(r.bandHole, p)) ? 1u << k : 0u;
                    if (Holds(window[k], p))
                    {
                        lights |= 1u << k;
                        cut = cut || !IsUncut(r);
                    }
                }
                if (bands == 0)
                {
                    return nullptr;
                }
                int owner = 0;
                while ((bands & (1u << owner)) == 0)
                {
                    ++owner;
                }
                // A fill in front of any rect lit here masks that rect alone.
                for (int j = 1; j < count; ++j)
                {
                    if ((lights & ((1u << j) - 1u)) != 0 && Holds(fill[j], p))
                    {
                        return &plan.mixed;
                    }
                }
                const bool alone = (lights | bands) == (1u << owner);
                return (!cut || alone) ? &plan.plain[owner] : &plan.mixed;
            };

            for (size_t y = 0; y + 1 < ys.size(); ++y)
            {
                // Runs along the row: cells sharing an owner become one box.
                std::vector<float> *run = nullptr;
                float from = 0.0f;
                for (size_t x = 0; x + 1 < xs.size(); ++x)
                {
                    std::vector<float> *owner =
                        ownerOf(glm::vec2((xs[x] + xs[x + 1]) * 0.5f, (ys[y] + ys[y + 1]) * 0.5f));
                    if (owner != run)
                    {
                        if (run)
                        {
                            PushBox(*run, glm::vec4(from, ys[y], xs[x], ys[y + 1]));
                        }
                        run = owner;
                        from = xs[x];
                    }
                }
                if (run)
                {
                    PushBox(*run, glm::vec4(from, ys[y], xs.back(), ys[y + 1]));
                }
            }
            return plan;
        }
    }
}

#endif // _EDGE_LIGHTING_NEON_BATCH_CELLS_H_
