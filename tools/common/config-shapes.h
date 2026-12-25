#ifndef _EDGE_LIGHTING_TOOLS_CONFIG_SHAPES_H_
#define _EDGE_LIGHTING_TOOLS_CONFIG_SHAPES_H_

// Building the several-rects scenes: every one of them puts rect i on shape i, and
// these keep the two lists in step.

#include "config/config.h"

#include <algorithm>

namespace EdgeLighting
{
    namespace ToolShapes
    {
        /// Gives rect @p index the outline @p shape, keeping its shape's id.
        inline void AssignShape(Config &config, size_t index, Shape shape)
        {
            const uint32_t id = config.shapes[index].id;
            shape.id = id;
            config.shapes[index] = shape;
            config.neon.rects[index].shapeId = id;
        }

        /// Appends @p rect drawn on its OWN new shape (@p shape, given the next free
        /// id) and returns the new rect's index.
        inline size_t AddRectOnShape(Config &config, NeonRectConfig rect, Shape shape)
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

        /// A shape from a geometry and the one-sided cut, its id left at the default.
        inline Shape MakeShape(const RectGeometry &geometry, GlowSide side = GlowSide::BOTH, float softness = 0.0f)
        {
            Shape shape;
            shape.geometry = geometry;
            shape.glowSide = side;
            shape.glowSideSoftness = softness;
            return shape;
        }
    } // namespace ToolShapes
} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_TOOLS_CONFIG_SHAPES_H_
