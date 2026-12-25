#ifndef _NEON_GEOMETRY_REGIONS_H_
#define _NEON_GEOMETRY_REGIONS_H_

// Where the offscreen buffers sit: the region a buffer covers, the reduced
// grid and its windows, the field's region, and the projections and UV maps a
// pass draws or reads through. Also the guarded float-to-int conversions those
// use, so a huge config cannot overflow a cast.

#include "renderer/neon/neon-geometry-base.h"
#include <glm/gtc/matrix_transform.hpp>

namespace EdgeLighting
{
    namespace NeonGeometry
    {
        /// How many reduced-buffer texels the blit's bilinear read can reach
        /// past a boundary: one for the filter, one for the sub-0.2% density
        /// difference between the buffer and the exact scaled viewport and for
        /// rounding. Sizes the blit's outer frame past the glow's fade.
        inline constexpr float FOOTPRINT_TEXELS = 2.0f;

        /// The magnitude a float may have and still convert to int exactly: 2^24,
        /// the last power of two below which every integer is a float. Far beyond
        /// any texture, so on a valid config the clamp below never engages; a
        /// value past it (a 1e10 px glow, I119) would be undefined behaviour in
        /// the conversion, which saturates on arm64 and wraps elsewhere.
        inline constexpr float INT_CONVERT_LIMIT = 16777216.0f;

        /// @p value clamped to +/- INT_CONVERT_LIMIT in FLOAT, before any cast to
        /// int (NaN becomes 0). Every float-to-int conversion in this file goes
        /// through it.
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

        /// A buffer's size in texels at @p scale of a @p viewport px axis:
        /// truncated, and at least one - what a buffer covering the whole
        /// viewport at @p scale holds: the reduced buffer (GetViewportRegion).
        inline int GetScaledExtent(int viewport, float scale)
        {
            return std::max(static_cast<int>(ClampToIntRange(static_cast<float>(viewport) * scale)), 1);
        }

        /// An offscreen buffer bounded to a region is sized per axis to a
        /// multiple of this many texels. The region follows the rect's size
        /// and, for a rect partly off screen, its position; rounded, an
        /// animation of either reallocates the buffer once per this many texels
        /// of change instead of on every frame (Framebuffer::Resize
        /// reallocates on any size change).
        inline constexpr int REGION_ALLOC_STEP = 16;

        /// The multiple of texels a region-sized reduced buffer's origin and
        /// far edge are snapped to - see GetRegionLayout.
        inline constexpr int REGION_ORIGIN_SNAP = 32;

        /// A reduced buffer sized to the glow window @p window of a grid of
        /// @p grid texels (the instances' own buffers once several rects draw,
        /// plan section 5): the window with its corner snapped DOWN to a
        /// multiple of REGION_ORIGIN_SNAP and its far side snapped UP to one
        /// (or the grid's edge, so a window reaching the viewport's edge ends
        /// where the viewport-wide buffer does and a bilinear read clamps to
        /// the same texel). Why snap: the buffer is drawn through the grid's
        /// own projection with the viewport shifted by minus the origin, which
        /// keeps every vertex and texel centre where it is in a grid-sized
        /// buffer - but the GPU's varying interpolation is not shift
        /// invariant in the last float bits, and a shift that is not a multiple
        /// of its tile size moved a few texels by one 8-bit level (373 pixels
        /// in 1728 frames at 1 texel granularity, 7 at 32). The cost is under
        /// REGION_ORIGIN_SNAP texels of margin on each side, clamped to the
        /// grid.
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

        /// Where the gather buffer at @p scale has to sit for its readers: the
        /// box @p outer (half-extents in full-res px about the rect centre
        /// @p centerFull) clipped to the viewport - grown past the viewport's
        /// edge by the bilinear footprint (FOOTPRINT_TEXELS), since a fragment
        /// on the edge reads that far.
        ///
        /// The gather buffer used to cover the whole viewport, whatever the
        /// rect, and it is read only by pass 1 and the ring; a rect smaller
        /// than the screen needed a fraction of it. A rect small enough to
        /// gather at resolutionScale itself gathered into a whole viewport at
        /// that scale, RGBA16F, with two attachments under segments - four
        /// times the reduced buffer. (The reduced buffer had a region too until
        /// it became the shared buffer; it is the whole viewport now -
        /// GetViewportRegion - and the glow's field has a region of its grid,
        /// GetSubWindow / GetWindowRegion.)
        ///
        /// NEVER capped at the viewport: ending the buffer AT the viewport's
        /// edge, as the reduced buffer does, leaves a reader's bilinear
        /// footprint clamping to the last texel - harmless at the reduced
        /// buffer's pitch, but a gather texel is 1 / gatherScale px (11 px for
        /// an 800 x 500 rect), and a rect running off the bottom of the frame
        /// read 5/255 off 1.0 along the last rows from holding one gather value
        /// across them.
        ///
        /// The texel grid stays where a viewport-sized buffer would put it -
        /// texel centres (i + 0.5) / @p scale from the viewport's corner - so a
        /// reader still lands on the same texel centres. The texel COUNT comes
        /// from the unsnapped box plus one, which covers the box whatever its
        /// offset from that grid, so a rect that moves without reaching the
        /// viewport's edge keeps the same buffer. Rounding it up to
        /// REGION_ALLOC_STEP grows the region on its upper side; the texels
        /// past what was asked for are cleared and never read.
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
                // At least one texel even when the box misses the viewport
                // entirely: nothing reads it then, but the passes still bind it.
                const float span = std::max(hi[axis] - lo[axis], 0.0f);
                const int wanted = static_cast<int>(ClampToIntRange(std::ceil(span / pitch))) + 1;
                const int rounded = (wanted + REGION_ALLOC_STEP - 1) / REGION_ALLOC_STEP * REGION_ALLOC_STEP;
                region.origin[axis] = std::floor(lo[axis] / pitch) * pitch - centerFull[axis];
                region.size[axis] = static_cast<float>(rounded) * pitch;
                region.texels[axis] = rounded;
            }
            return region;
        }

        /// The hue-invariant field (pass 1f) is used only where the glow quad
        /// fills at least this share of the box the field has to cover. The
        /// field is a box - its texels sit on the viewport's pixels - while the
        /// quad may be a thin frame: the production band's quad is ~7% of its
        /// box, so its field was ~8 MB for a frame that measured 1.02x, the
        /// shading there being too little for the field to save. At a half the
        /// field holds at most two texels per shaded pixel, counted in the
        /// reduced buffer's texels.
        inline constexpr float FIELD_MIN_FILL = 0.5f;

        /// The whole viewport at @p scale, for the rect centred at
        /// @p centerFull: what the reduced buffer covers, as the neon's shared
        /// buffer (SharedBufferId::NEON) - so a reader's uv is its pixel over
        /// the viewport, wherever the rect is. @c floor(viewport * scale)
        /// texels (GetScaledExtent) drawn through an ortho over the EXACT
        /// scaled extent, viewport * scale.
        ///
        /// The exact extent is a global stretch, not a rounding detail. Map
        /// the truncated texel count instead and the round trip (draw at
        /// x * scale, blit back over the viewport) scales everything by
        /// viewport * scale / floor(viewport * scale), pushing it outward from
        /// the viewport origin by an amount that grows with distance from it:
        /// measured on a 1234 px viewport at scale 0.7, the outside-cutoff
        /// boundary landed 0.9 px past its stated size. With the exact extent
        /// the buffer just samples at floor(viewport * scale) / viewport rather
        /// than at `scale`, a sub-0.2% density difference.
        ///
        /// The reduced buffer used to cover a region round the rect, capped
        /// per axis to exactly this: a rect large enough to reach the
        /// viewport's edges - the production band - had this buffer already,
        /// and a smaller one had a window of this grid wherever
        /// @c viewport * scale is whole, so its texels hold the same values.
        inline BufferRegion GetViewportRegion(const glm::vec2 &centerFull, int viewportWidth, int viewportHeight,
                                              float scale)
        {
            BufferRegion region;
            region.origin = -centerFull;
            region.size = glm::vec2(static_cast<float>(viewportWidth), static_cast<float>(viewportHeight));
            region.texels = glm::ivec2(GetScaledExtent(viewportWidth, scale), GetScaledExtent(viewportHeight, scale));
            return region;
        }

        /// The window [x0, x1) x [y0, y1) of @p whole's texel grid that holds
        /// the box @p outer (half-extents, full-res px about the rect's
        /// centre) plus a texel each side, as x0, y0, x1, y1. Its size is
        /// rounded up to REGION_ALLOC_STEP (within @p whole, and at least one
        /// texel), so a buffer sized to it does not reallocate every frame
        /// under a moving or resizing rect, as GetBufferRegion's does not.
        inline glm::ivec4 GetSubWindow(const BufferRegion &whole, const glm::vec2 &outer)
        {
            glm::ivec4 window(0);
            for (int axis = 0; axis < 2; ++axis)
            {
                const int total = whole.texels[axis];
                // A viewport not known yet - OnConfigChanged asks for the
                // field's region at the last frame's viewport, 0 x 0 before the
                // first - has no grid to place a window on: all of it.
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

        /// The region @p window (GetSubWindow) of @p whole covers: whole texels
        /// of @p whole, so a buffer over it shares that grid texel for texel.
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

        /// The box the field covers: its OWN region, not the reduced buffer's
        /// - that is the whole viewport (GetViewportRegion), and a field that
        /// size would hold a small rect's glow in a fraction of its texels,
        /// fail FIELD_MIN_FILL and leave hue frames shading pass 1b directly.
        /// So the part of the reduced buffer's grid pass 1c writes: the glow
        /// quad's box @p glowOuter (@c mGlowBounds.outer) as a window of the
        /// viewport's (GetSubWindow) - whole texels of the same grid, so pass
        /// 1c still writes each texel of the reduced buffer from the field
        /// texel under it. The same window bounds the reduced buffer's clear
        /// (SharedBuffer::BeginWrite).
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

        /// Whether a glow quad of @p glowArea FULL-RES px, drawn at @p scale,
        /// fills enough of @p region for the field to be worth its memory
        /// (FIELD_MIN_FILL).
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
    }
}

#endif // _NEON_GEOMETRY_REGIONS_H_
