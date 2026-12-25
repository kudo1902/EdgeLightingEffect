#ifndef _NEON_GEOMETRY_ANNULUS_H_
#define _NEON_GEOMETRY_ANNULUS_H_

// The rect-centred annuli the neon draws (the glow quad, the edge ring, the
// blit): the boxes they are built from, the vertex emitter both partition
// halves share (PushAnnulus), the lit and ring extents, coverage tests between
// two annuli, and the ring field's packed layout.

#include "renderer/neon/neon-geometry-reach.h"
#include "renderer/neon/neon-geometry-regions.h"

namespace EdgeLighting
{
    namespace NeonGeometry
    {
        /// 1 - 1/sqrt(2): how far the largest axis-aligned box inside a rounded box
        /// sits in from its half-extents, per px of corner radius.
        inline constexpr float CORNER_INSET_FACTOR = 0.2928932f;

        /// Half-extents of the axis-aligned box containing every point within signed
        /// distance @p dist of a rounded box with half-extents (@p hw, @p hh). Clamped
        /// at 0.
        inline glm::vec2 GetCircumscribedBox(float hw, float hh, float dist)
        {
            return glm::max(glm::vec2(hw + dist, hh + dist), glm::vec2(0.0f));
        }

        /// Half-extents of an axis-aligned box contained in the set of points within
        /// signed distance @p dist (either sign) of a rounded box (@p hw, @p hh, corner
        /// radius @p r). Clamped at 0.
        inline glm::vec2 GetInscribedBox(float hw, float hh, float r, float dist)
        {
            const float inset = std::max(r + dist, 0.0f) * CORNER_INSET_FACTOR;
            return glm::max(glm::vec2(hw + dist - inset, hh + dist - inset), glm::vec2(0.0f));
        }

        /// Append the two triangles of [l, r] x [b, t], counter-clockwise.
        inline void PushRect(std::vector<float> &v, float l, float b, float r, float t)
        {
            const float quad[] = {l, t, l, b, r, b, l, t, r, b, r, t};
            v.insert(v.end(), std::begin(quad), std::end(quad));
        }

        /// Append the region inside the centred box @p outer and outside the centred
        /// box @p inner (half-extents) as up to four rectangles that tile it. @p inner
        /// is clipped to @p outer first; an empty @p inner gives the whole box.
        ///
        /// Every edge is one of the boxes' own floats, so two calls that share a box
        /// share its edges bit for bit: that is how the ring and the blit split the
        /// screen with no pixel drawn by both or neither.
        inline void PushAnnulus(std::vector<float> &v, glm::vec2 outer, glm::vec2 inner)
        {
            if (outer.x <= 0.0f || outer.y <= 0.0f)
            {
                return;
            }
            const float ix = std::min(inner.x, outer.x);
            const float iy = std::min(inner.y, outer.y);
            if (ix <= 0.0f || iy <= 0.0f)
            {
                PushRect(v, -outer.x, -outer.y, outer.x, outer.y);
                return;
            }
            if (iy < outer.y)
            {
                PushRect(v, -outer.x, iy, outer.x, outer.y);   // top: full width
                PushRect(v, -outer.x, -outer.y, outer.x, -iy); // bottom: full width
            }
            if (ix < outer.x)
            {
                PushRect(v, -outer.x, -iy, -ix, iy); // left: across the inner box only
                PushRect(v, ix, -iy, outer.x, iy);   // right
            }
        }

        /// How far either side of the rect edge the glow can be non-zero once the
        /// one-sided cut and the cutoffs are applied, in full-res px.
        typedef struct EdgeExtent
        {
            float in;  ///< Inward reach; CUTOFF_DISABLED_SIZE when nothing bounds it.
            float out; ///< Outward reach; CUTOFF_DISABLED_SIZE when nothing bounds it.
        } EdgeExtent;

        /// Slack, in full-res px, on @ref GetLitExtent "GetLitExtent": the half pixel
        /// the one-sided cut reaches back across the line, a diagonal's longer ramps,
        /// and rounding.
        inline constexpr float LIT_EDGE_SAFETY = 2.0f;

        /// The glow's lit band: past it (plus LIT_EDGE_SAFETY) the masks of neon.frag
        /// and neon-blit.frag are an exact 0, so drawing there is pure cost. A cutoff on
        /// the side glowSide culls is ignored, as those shaders ignore it.
        inline EdgeExtent GetLitExtent(const InstanceConfig &config)
        {
            const InstanceNeon &neon = config.neon;
            EdgeExtent lit{CUTOFF_DISABLED_SIZE, CUTOFF_DISABLED_SIZE};
            if (neon.glowSide == GlowSide::OUTSIDE)
            {
                lit.in = 0.0f;
            }
            else if (neon.insideCutoff.enable)
            {
                lit.in = GetCutoffEnd(neon.insideCutoff, CUTOFF_FLOOR_PX);
            }
            if (neon.glowSide == GlowSide::INSIDE)
            {
                lit.out = 0.0f;
            }
            else if (neon.outsideCutoff.enable)
            {
                lit.out = GetCutoffEnd(neon.outsideCutoff, CUTOFF_FLOOR_PX);
            }
            return lit;
        }

        /// The edge ring's extent either side of the rect edge, in full-res px:
        /// @ref GetRingWidth clipped to the lit band. The clip changes no pixel, since
        /// the blit gets what the ring gives up and its masks are 0 there too.
        inline EdgeExtent GetRingExtent(const InstanceConfig &config, float scale)
        {
            const float ringWidth = GetRingWidth(config, scale);
            const EdgeExtent lit = GetLitExtent(config);
            return {std::min(ringWidth, lit.in + LIT_EDGE_SAFETY), std::min(ringWidth, lit.out + LIT_EDGE_SAFETY)};
        }

        /// The area @p a covers, full-res px^2, the part off screen included.
        inline float GetAnnulusArea(const Annulus &a)
        {
            return 4.0f * (a.outer.x * a.outer.y - a.hole.x * a.hole.y);
        }

        /// Whether @p outer covers @p inner, each as @ref PushAnnulus draws it: a hole
        /// empty on either axis draws the whole box.
        inline bool AnnulusCovers(const Annulus &outer, const Annulus &inner)
        {
            const bool solid = outer.hole.x <= 0.0f || outer.hole.y <= 0.0f;
            const bool innerSolid = inner.hole.x <= 0.0f || inner.hole.y <= 0.0f;
            return glm::all(glm::lessThanEqual(inner.outer, outer.outer)) &&
                   (solid || (!innerSolid && glm::all(glm::greaterThanEqual(inner.hole, outer.hole))));
        }

        /// The packing for the ring @p ring centred at @p centerFull. The hole is
        /// conservative - only pixels more than a pixel inside it - so every pixel the
        /// ring can draw falls in a strip.
        inline RingFieldLayout ComputeRingFieldLayout(const Annulus &ring, const glm::vec2 &centerFull,
                                                      int viewportWidth, int viewportHeight)
        {
            RingFieldLayout layout;
            // The box, in viewport px: what the ring's outer box can reach, with a pixel
            // of slack, clipped to the viewport.
            const glm::ivec2 lo = glm::max(glm::ivec2(ClampToIntRange(glm::floor(centerFull - ring.outer))) - 1, glm::ivec2(0));
            const glm::ivec2 hi =
                glm::min(glm::ivec2(ClampToIntRange(glm::ceil(centerFull + ring.outer))) + 1, glm::ivec2(viewportWidth, viewportHeight));
            layout.size = glm::max(hi - lo, glm::ivec2(0));
            layout.origin = glm::vec2(lo) - centerFull;

            // The hole, in box px. With none, the bottom strip is the whole box.
            glm::ivec2 h0(0, layout.size.y);
            glm::ivec2 h1(0, layout.size.y);
            if (ring.hole.x > 1.0f && ring.hole.y > 1.0f)
            {
                const glm::ivec2 a =
                    glm::clamp(glm::ivec2(ClampToIntRange(glm::ceil(centerFull - ring.hole + 0.5f))) - lo, glm::ivec2(0), layout.size);
                const glm::ivec2 b =
                    glm::clamp(glm::ivec2(ClampToIntRange(glm::floor(centerFull + ring.hole - 1.5f))) + 1 - lo, glm::ivec2(0), layout.size);
                if (b.x > a.x && b.y > a.y)
                {
                    h0 = a;
                    h1 = b;
                }
            }
            layout.hole = glm::ivec4(h0, h1);

            // Bottom rows, the top's, then the side strips, transposed: each as many rows
            // as it is wide.
            const int bottom = h0.y;
            const int top = layout.size.y - h1.y;
            const int mid = h1.y - h0.y;
            const int left = (mid > 0) ? h0.x : 0;
            const int right = (mid > 0) ? layout.size.x - h1.x : 0;
            layout.rows = glm::ivec2(bottom + top, bottom + top + left);
            layout.atlas = glm::ivec2(std::max(layout.size.x, mid), bottom + top + left + right);
            return layout;
        }
    }
}

#endif // _NEON_GEOMETRY_ANNULUS_H_
