#ifndef _EDGE_LIGHTING_CONFIG_H_
#define _EDGE_LIGHTING_CONFIG_H_

// The whole configuration. Each layer's part is a header of its own
// (config-types.h for the shared types, config-shape.h, config-neon.h,
// config-debug.h, config-droplets.h, config-lens-flare.h, config-spotlight.h);
// include this one.

#include "config/config-types.h"
#include "config/config-shape.h"
#include "config/config-neon.h"
#include "config/config-debug.h"
#include "config/config-droplets.h"
#include "config/config-lens-flare.h"
#include "config/config-spotlight.h"
#include <vector>

namespace EdgeLighting
{
    // -----------------------------------------------------------------------
    // Top-level configuration
    // -----------------------------------------------------------------------

    /// The shapes of a default @ref Config "Config": ONE, of id 1 and every default.
    inline std::vector<Shape> DefaultShapes()
    {
        Shape shape;
        shape.id = 1;
        return std::vector<Shape>(1, shape);
    }

    /// Top-level configuration for the EdgeLightingEffect pipeline.
    ///
    /// Holds one sub-config per renderer. Renderers are independent - enable
    /// any subset; their visual layers composite via additive blending.
    typedef struct Config
    {
        /// The outlines (E1): a vector so a scene can hold several, one default
        /// shape of id 1. Never indexed by a host: name a shape by id (@ref GetShape).
        std::vector<Shape> shapes = DefaultShapes();
        NeonConfig neon;           ///< The neon layer: its switch, its resolution scale and its rects (each names a shape)
        DebugConfig debug;         ///< LUT strip / colour-stop marker overlays
        DropletsConfig droplets;   ///< Rain-on-glass droplets settings
        LensFlareConfig lensFlare; ///< Sun + lens flare (rays, chromatic ghosts)
        SpotlightConfig spotlight; ///< Freely placed and aimed cones of light

        /// The neon rect at @p index, or nullptr when @p index is negative or
        /// past @c neon.rects (D10: an empty group has none). THE ONE place the
        /// animations turn a target index into a rect (step 5):
        /// a writer that gets nullptr does nothing.
        NeonRectConfig *GetNeonRect(int index)
        {
            return (index < 0 || static_cast<size_t>(index) >= neon.rects.size())
                       ? nullptr
                       : &neon.rects[static_cast<size_t>(index)];
        }
        const NeonRectConfig *GetNeonRect(int index) const
        {
            return (index < 0 || static_cast<size_t>(index) >= neon.rects.size())
                       ? nullptr
                       : &neon.rects[static_cast<size_t>(index)];
        }

        /// The rect at @p index, or a default-constructed one when there is
        /// none: for a reader that must not crash on a missing rect.
        const NeonRectConfig &GetNeonRectOrDefault(int index) const
        {
            static const NeonRectConfig DEFAULT_RECT;
            const NeonRectConfig *rect = GetNeonRect(index);
            return rect ? *rect : DEFAULT_RECT;
        }

        /// The shape with id @p id, or nullptr when none carries it. 0 is never
        /// found (an id of 0 is anonymous); for "0 means the first shape" use
        /// @ref ResolveShape.
        Shape *GetShape(uint32_t id)
        {
            if (id == 0)
            {
                return nullptr;
            }
            for (Shape &shape : shapes)
            {
                if (shape.id == id)
                {
                    return &shape;
                }
            }
            return nullptr;
        }
        const Shape *GetShape(uint32_t id) const
        {
            if (id == 0)
            {
                return nullptr;
            }
            for (const Shape &shape : shapes)
            {
                if (shape.id == id)
                {
                    return &shape;
                }
            }
            return nullptr;
        }

        /// The shape @p id names, with the fallbacks every layer shares: 0 or an
        /// id no shape carries gives the FIRST shape, and an empty @c shapes a
        /// static default @ref Shape. When @p dangling is given it is set true
        /// for a non-zero id that matched nothing, so a layer can log it once
        /// per change.
        const Shape &ResolveShape(uint32_t id, bool *dangling = nullptr) const
        {
            static const Shape DEFAULT_SHAPE = DefaultShapes().front();
            const Shape *found = GetShape(id);
            if (dangling)
            {
                *dangling = id != 0 && !found;
            }
            if (found)
            {
                return *found;
            }
            return shapes.empty() ? DEFAULT_SHAPE : shapes.front();
        }

        /// The shape @p rect is drawn on (@ref ResolveShape of its @c shapeId).
        const Shape &GetShapeOf(const NeonRectConfig &rect, bool *dangling = nullptr) const
        {
            return ResolveShape(rect.shapeId, dangling);
        }

        /// How many neon rects are drawn: @c neon.rects capped at @c MAX_NEON_RECTS.
        int GetDrawnNeonRectCount() const
        {
            const int count = static_cast<int>(neon.rects.size());
            return count < MAX_NEON_RECTS ? count : MAX_NEON_RECTS;
        }

        /// Whether the neon glow is on at all: the layer's switch AND some drawn
        /// rect that is on itself and sits on a shape that is on. What "the glow is visible" means for the debug overlays.
        bool IsAnyNeonEnabled() const
        {
            if (!neon.enable)
            {
                return false;
            }
            const int drawn = GetDrawnNeonRectCount();
            for (int i = 0; i < drawn; ++i)
            {
                const NeonRectConfig &rect = neon.rects[static_cast<size_t>(i)];
                if (rect.enable && GetShapeOf(rect).enable)
                {
                    return true;
                }
            }
            return false;
        }

        /// Derived from the field table (config/config-fields.h), defined in config-equality.cpp.
        bool operator==(const Config &o) const;
        bool operator!=(const Config &o) const { return !(*this == o); }
    } Config;

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_CONFIG_H_
