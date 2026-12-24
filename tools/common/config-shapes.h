#ifndef _EDGE_LIGHTING_TOOLS_CONFIG_SHAPES_H_
#define _EDGE_LIGHTING_TOOLS_CONFIG_SHAPES_H_

// How a tool scene writes the outline of a neon rect, against a library with or
// without E1's shapes.
//
// With shapes (the in-tree build) the outline - geometry, one-sided cut and its
// softness - lives in Config::shapes, and a rect names one by id. A checkout
// from before E1 keeps all three on the rect itself. The tools are built
// standalone against such a checkout to measure "before" numbers, so every scene
// goes through the accessors below instead of naming either layout: `Sh(c, i)`
// is the outline of rect i, `ShapeAt` / `ShapeOf` read one, `AddRectOnShape` and
// `AssignShape` write one. The convention both layouts share is "rect i sits on
// shape i" (every scene that has several rects gives each its own shape), which
// is what lets a pre-E1 rect stand in for its shape.
//
// The layout is picked by the build: neon-scale-check's CMake defines
// EL_TOOLS_PRE_SHAPES when the library it links has no `Shape` (it probes
// config/config.h, as it does for every other optional mode). The modes that only
// make sense with shapes are compiled out the same way.

#include "config/config.h"

#include <algorithm>
#include <type_traits>

namespace EdgeLighting
{
    namespace ToolShapes
    {
#ifndef EL_TOOLS_PRE_SHAPES

        typedef Shape ShapeData;

        /// The outline of rect @p index, writable in place.
        inline ShapeData &Sh(Config &config, size_t index)
        {
            return config.shapes[index];
        }
        inline const ShapeData &Sh(const Config &config, size_t index)
        {
            return config.shapes[index];
        }

        /// A copy of the outline of rect @p index (the shape slot i is rect i's).
        inline ShapeData ShapeAt(const Config &config, size_t index)
        {
            return config.shapes[index];
        }

        /// A copy of the outline @p rect is drawn on.
        inline ShapeData ShapeOf(const Config &config, const NeonRectConfig &rect)
        {
            return config.GetShapeOf(rect);
        }

        /// Gives rect @p index the outline @p shape, keeping its shape's id.
        inline void AssignShape(Config &config, size_t index, ShapeData shape)
        {
            const uint32_t id = config.shapes[index].id;
            shape.id = id;
            config.shapes[index] = shape;
            config.neon.rects[index].shapeId = id;
        }

        /// Keeps only the first @p count shapes.
        inline void TruncateShapes(Config &config, size_t count)
        {
            config.shapes.resize(count);
        }

        /// Appends @p rect drawn on its OWN new shape (@p shape, given the next
        /// free id) and returns the new rect's index: the way every multi-rect
        /// scene builds a config, so rect i sits on shape i and the frames match
        /// those of the config that held the geometry on the rect.
        inline size_t AddRectOnShape(Config &config, NeonRectConfig rect, ShapeData shape)
        {
            uint32_t next = 1;
            for (const Shape &existing : config.shapes)
            {
                next = std::max(next, existing.id + 1);
            }
            shape.id = next;
            rect.shapeId = shape.id;
            config.shapes.push_back(shape);
            config.neon.rects.push_back(rect);
            return config.neon.rects.size() - 1;
        }

        /// Empties the shape and rect lists, so a scene can be rebuilt from
        /// AddRectOnShape.
        inline void ClearRects(Config &config)
        {
            config.shapes.clear();
            config.neon.rects.clear();
        }

#else // EL_TOOLS_PRE_SHAPES: the outline is on the rect

        /// The three fields a pre-E1 rect holds for its outline.
        typedef struct ShapeData
        {
            uint32_t id = 0; ///< Unused here; present so scenes can set it
            RectGeometry geometry;
            GlowSide glowSide = GlowSide::BOTH;
            float glowSideSoftness = 0.0f;
        } ShapeData;

        /// A view of rect @p index's outline fields: members are references into
        /// the rect, so `Sh(c, 0).geometry.width = w` writes the rect.
        template <bool IS_CONST>
        struct ShapeRef
        {
            typename std::conditional<IS_CONST, const RectGeometry &, RectGeometry &>::type geometry;
            typename std::conditional<IS_CONST, const GlowSide &, GlowSide &>::type glowSide;
            typename std::conditional<IS_CONST, const float &, float &>::type glowSideSoftness;
        };

        inline ShapeRef<false> Sh(Config &config, size_t index)
        {
            NeonRectConfig &rect = config.neon.rects[index];
            return ShapeRef<false>{rect.geometry, rect.glowSide, rect.glowSideSoftness};
        }
        inline ShapeRef<true> Sh(const Config &config, size_t index)
        {
            const NeonRectConfig &rect = config.neon.rects[index];
            return ShapeRef<true>{rect.geometry, rect.glowSide, rect.glowSideSoftness};
        }

        inline ShapeData OutlineOf(const NeonRectConfig &rect)
        {
            ShapeData shape;
            shape.geometry = rect.geometry;
            shape.glowSide = rect.glowSide;
            shape.glowSideSoftness = rect.glowSideSoftness;
            return shape;
        }

        inline ShapeData ShapeAt(const Config &config, size_t index)
        {
            return OutlineOf(config.neon.rects[index]);
        }

        inline ShapeData ShapeOf(const Config &, const NeonRectConfig &rect)
        {
            return OutlineOf(rect);
        }

        inline void ApplyOutline(NeonRectConfig &rect, const ShapeData &shape)
        {
            rect.geometry = shape.geometry;
            rect.glowSide = shape.glowSide;
            rect.glowSideSoftness = shape.glowSideSoftness;
        }

        inline void AssignShape(Config &config, size_t index, const ShapeData &shape)
        {
            ApplyOutline(config.neon.rects[index], shape);
        }

        inline void TruncateShapes(Config &, size_t)
        {
        }

        inline size_t AddRectOnShape(Config &config, NeonRectConfig rect, const ShapeData &shape)
        {
            ApplyOutline(rect, shape);
            config.neon.rects.push_back(rect);
            return config.neon.rects.size() - 1;
        }

        inline void ClearRects(Config &config)
        {
            config.neon.rects.clear();
        }

#endif // EL_TOOLS_PRE_SHAPES

        /// The shape of a rect-and-shape pair a scene builds with the rect's
        /// outline kept apart: geometry plus the one-sided cut.
        inline ShapeData MakeShape(const RectGeometry &geometry, GlowSide side = GlowSide::BOTH, float softness = 0.0f)
        {
            ShapeData shape;
            shape.geometry = geometry;
            shape.glowSide = side;
            shape.glowSideSoftness = softness;
            return shape;
        }
    } // namespace ToolShapes
} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_TOOLS_CONFIG_SHAPES_H_
