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
    }
}

#endif // _NEON_GEOMETRY_REGIONS_H_
