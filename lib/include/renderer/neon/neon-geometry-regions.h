#ifndef _NEON_GEOMETRY_REGIONS_H_
#define _NEON_GEOMETRY_REGIONS_H_

// Where the neon draws: the regions its offscreen buffers cover, and the annuli
// (glow quad, edge ring, blit) drawn into them and onto the caller's target.

#include "renderer/neon/neon-geometry-glow.h"
#include <glm/gtc/matrix_transform.hpp>

namespace EdgeLighting
{
    namespace NeonGeometry
    {
        // --- Buffer regions ----------------------------------------------------
        // Where the offscreen buffers sit: the region a buffer covers, the reduced
        // grid and its windows, the field's region, and the projections and UV maps a
        // pass draws or reads through. Also the guarded float-to-int conversions those
        // use, so a huge config cannot overflow a cast.

        /// How many reduced-buffer texels the blit's bilinear read reaches past a
        /// boundary: one for the filter, one for rounding and the density difference
        /// between the buffer and the exact scaled viewport.
        inline constexpr float FOOTPRINT_TEXELS = 2.0f;

        /// 2^24: up to here every integer is a float, and far past any texture. A cast
        /// of a larger value to int (a 1e10 px glow) is undefined.
        inline constexpr float INT_CONVERT_LIMIT = 16777216.0f;

        /// @p value clamped to +/- INT_CONVERT_LIMIT before a cast to int; NaN becomes
        /// 0. Every float-to-int conversion in this file goes through it.
        inline float ClampToIntRange(float value)
        {
            if (value != value)
            {
                return 0.0f;
            }
            return std::clamp(value, -INT_CONVERT_LIMIT, INT_CONVERT_LIMIT);
        }

        /// ClampToIntRange per component.
        inline glm::vec2 ClampToIntRange(const glm::vec2 &value)
        {
            return glm::vec2(ClampToIntRange(value.x), ClampToIntRange(value.y));
        }

        /// A buffer's texels along one axis at @p scale of @p viewport px: truncated,
        /// and at least one.
        inline int GetScaledExtent(int viewport, float scale)
        {
            return std::max(static_cast<int>(ClampToIntRange(static_cast<float>(viewport) * scale)), 1);
        }

        /// A region-sized buffer's texels per axis are a multiple of this, so a rect
        /// that moves or resizes reallocates it once per step, not every frame.
        inline constexpr int REGION_ALLOC_STEP = 16;

        /// What a region-sized reduced buffer's origin and far edge are snapped to; see
        /// @ref GetRegionLayout.
        inline constexpr int REGION_ORIGIN_SNAP = 32;

        /// A reduced buffer sized to the glow window @p window of a grid of @p grid
        /// texels, as the instances use once several rects draw: the window grown to
        /// multiples of REGION_ORIGIN_SNAP and clamped to the grid, so one reaching the
        /// viewport's edge ends where the grid does and a bilinear read clamps to the
        /// same texel.
        ///
        /// The snap is load-bearing: the buffer is drawn with the viewport shifted by
        /// minus the origin, and the GPU's interpolation is not shift invariant in the
        /// last bits unless the shift is a multiple of its tile size
        /// (docs/design/tuning-notes.md, "Neon geometry").
        inline ReducedLayout GetRegionLayout(const glm::ivec2 &grid, const glm::ivec4 &window)
        {
            ReducedLayout layout;
            layout.grid = grid;
            layout.origin = glm::ivec2(window.x / REGION_ORIGIN_SNAP * REGION_ORIGIN_SNAP,
                                       window.y / REGION_ORIGIN_SNAP * REGION_ORIGIN_SNAP);
            const glm::ivec2 end = glm::min(glm::ivec2((window.z + REGION_ORIGIN_SNAP - 1) / REGION_ORIGIN_SNAP *
                                                           REGION_ORIGIN_SNAP,
                                                       (window.w + REGION_ORIGIN_SNAP - 1) / REGION_ORIGIN_SNAP *
                                                           REGION_ORIGIN_SNAP),
                                            grid);
            layout.texels = end - layout.origin;
            return layout;
        }

        /// The region the gather buffer covers at @p scale: the box @p outer
        /// (half-extents in full-res px about the rect centre @p centerFull) clipped to
        /// the viewport grown by the bilinear footprint, FOOTPRINT_TEXELS.
        ///
        /// Never clip it at the viewport itself: a gather texel is ~10 px, and a reader
        /// on the edge would clamp to the last one across all of them.
        ///
        /// Texel centres stay where a viewport-sized buffer puts them. The count is
        /// that of the unsnapped box plus one, so it does not change as the rect moves,
        /// rounded up to REGION_ALLOC_STEP; the extra texels are cleared and never
        /// read.
        inline BufferRegion GetBufferRegion(const glm::vec2 &outer, const glm::vec2 &centerFull,
                                            int viewportWidth, int viewportHeight, float scale)
        {
            const float pitch = 1.0f / scale;
            const glm::vec2 viewport(static_cast<float>(viewportWidth), static_cast<float>(viewportHeight));
            const glm::vec2 reach(FOOTPRINT_TEXELS * pitch);
            // In viewport px from its lower-left corner, y up.
            const glm::vec2 lo = glm::max(centerFull - outer, -reach);
            const glm::vec2 hi = glm::min(centerFull + outer, viewport + reach);
            BufferRegion region;
            for (int axis = 0; axis < 2; ++axis)
            {
                // At least one texel, even when the box misses the viewport: the passes still
                // bind it.
                const float span = std::max(hi[axis] - lo[axis], 0.0f);
                const int wanted = static_cast<int>(ClampToIntRange(std::ceil(span / pitch))) + 1;
                const int rounded = (wanted + REGION_ALLOC_STEP - 1) / REGION_ALLOC_STEP * REGION_ALLOC_STEP;
                region.origin[axis] = std::floor(lo[axis] / pitch) * pitch - centerFull[axis];
                region.size[axis] = static_cast<float>(rounded) * pitch;
                region.texels[axis] = rounded;
            }
            return region;
        }

        /// The glow's field is used only where the glow quad fills at least this share
        /// of the field's box: a thin frame's box is mostly empty, and a field that
        /// size costs more memory than the shading it saves. At a half the field holds
        /// at most two texels per shaded one.
        inline constexpr float FIELD_MIN_FILL = 0.5f;

        /// The whole viewport at @p scale, for the rect centred at @p centerFull: what
        /// the reduced buffer covers, so a reader's uv is its pixel over the viewport.
        ///
        /// GetScaledExtent texels drawn through an ortho over the exact extent,
        /// viewport * scale. Mapping the truncated count instead would stretch the
        /// image from the viewport's origin by a visible fraction of a pixel.
        inline BufferRegion GetViewportRegion(const glm::vec2 &centerFull, int viewportWidth, int viewportHeight,
                                              float scale)
        {
            BufferRegion region;
            region.origin = -centerFull;
            region.size = glm::vec2(static_cast<float>(viewportWidth), static_cast<float>(viewportHeight));
            region.texels = glm::ivec2(GetScaledExtent(viewportWidth, scale), GetScaledExtent(viewportHeight, scale));
            return region;
        }

        /// The window (x0, y0, x1, y1) of @p whole's texel grid that holds the box
        /// @p outer (half-extents, full-res px about the rect's centre) plus a texel
        /// each side, its size rounded up to REGION_ALLOC_STEP within @p whole.
        inline glm::ivec4 GetSubWindow(const BufferRegion &whole, const glm::vec2 &outer)
        {
            glm::ivec4 window(0);
            for (int axis = 0; axis < 2; ++axis)
            {
                const int total = whole.texels[axis];
                // Before the first frame the viewport is 0 x 0 and there is no grid to place a
                // window on: all of it.
                if (whole.size[axis] <= 0.0f)
                {
                    window[axis] = 0;
                    window[axis + 2] = total;
                    continue;
                }
                const float pitch = whole.size[axis] / static_cast<float>(total);
                const int lo = std::clamp(
                    static_cast<int>(ClampToIntRange(std::floor((-outer[axis] - whole.origin[axis]) / pitch))) - 1, 0, total);
                const int hi = std::clamp(
                    static_cast<int>(ClampToIntRange(std::ceil((outer[axis] - whole.origin[axis]) / pitch))) + 1, 0, total);
                const int wanted = std::max(hi - lo, 1);
                const int count =
                    std::min((wanted + REGION_ALLOC_STEP - 1) / REGION_ALLOC_STEP * REGION_ALLOC_STEP, total);
                const int first = std::max(std::min(lo, total - count), 0);
                window[axis] = first;
                window[axis + 2] = first + count;
            }
            return window;
        }

        /// The region @p window (@ref GetSubWindow) of @p whole covers, on the same
        /// texel grid.
        inline BufferRegion GetWindowRegion(const BufferRegion &whole, const glm::ivec4 &window)
        {
            BufferRegion region;
            for (int axis = 0; axis < 2; ++axis)
            {
                const float pitch = whole.size[axis] / static_cast<float>(whole.texels[axis]);
                region.origin[axis] = whole.origin[axis] + static_cast<float>(window[axis]) * pitch;
                region.texels[axis] = window[axis + 2] - window[axis];
                region.size[axis] = static_cast<float>(region.texels[axis]) * pitch;
            }
            return region;
        }

        /// The region the glow's field covers: the glow quad's box @p glowOuter as a
        /// window of the reduced buffer's grid, so pass 1c writes each reduced texel
        /// from the field texel under it. Its own region, because one the size of the
        /// viewport would fail FIELD_MIN_FILL for any small rect.
        inline BufferRegion GetFieldRegion(const InstanceConfig &config, const glm::vec2 &glowOuter, int viewportWidth,
                                           int viewportHeight)
        {
            const glm::vec2 centerFull(config.geometry.position.x + config.geometry.width * 0.5f,
                                       static_cast<float>(viewportHeight) - config.geometry.position.y -
                                           config.geometry.height * 0.5f);
            const BufferRegion whole =
                GetViewportRegion(centerFull, viewportWidth, viewportHeight, GetClampedResolutionScale(config));
            return GetWindowRegion(whole, GetSubWindow(whole, glowOuter));
        }

        /// Whether a glow quad of @p glowArea full-res px, drawn at @p scale, fills
        /// FIELD_MIN_FILL of @p region.
        inline bool FieldFillsRegion(float glowArea, const BufferRegion &region, float scale)
        {
            const float box = static_cast<float>(region.texels.x) * static_cast<float>(region.texels.y);
            return glowArea * scale * scale >= FIELD_MIN_FILL * box;
        }

        /// The ortho that draws @p region, at @p scale, from rect-local SCALED
        /// px - the space every scaled quad is built in.
        inline glm::mat4 GetRegionProjection(const BufferRegion &region, float scale)
        {
            const glm::vec2 lo = region.origin * scale;
            const glm::vec2 hi = (region.origin + region.size) * scale;
            return glm::ortho(lo.x, hi.x, lo.y, hi.y, -1.0f, 1.0f);
        }

        /// The map from rect-local px onto @p region's uv, for a reader whose
        /// px are @p pxScale times full-res ones: the reduced scale for a pass
        /// drawn in scaled space, 1 for one on the caller's framebuffer.
        inline UVMap GetRegionUVMap(const BufferRegion &region, float pxScale)
        {
            return UVMap{glm::vec2(1.0f) / (region.size * pxScale), -region.origin / region.size};
        }

        // --- Annuli ------------------------------------------------------------
        // The rect-centred annuli the neon draws (the glow quad, the edge ring, the
        // blit): the boxes they are built from, the vertex emitter both partition
        // halves share (PushAnnulus), the lit and ring extents, coverage tests between
        // two annuli, and the ring field's packed layout.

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
    } // namespace NeonGeometry
} // namespace EdgeLighting

#endif // _NEON_GEOMETRY_REGIONS_H_
