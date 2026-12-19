#ifndef _EDGE_LIGHTING_TOOLS_CONFIG_SHAPES_H_
#define _EDGE_LIGHTING_TOOLS_CONFIG_SHAPES_H_

#include "core/config.h"

#include <algorithm>

namespace EdgeLighting
{
    namespace ToolShapes
    {
        /// The shape of a rect-and-shape pair a scene builds with the rect's
        /// outline kept apart: geometry plus the one-sided cut.
        inline Shape MakeShape(const RectGeometry &geometry, GlowSide side = GlowSide::BOTH, float softness = 0.0f)
        {
            Shape shape;
            shape.geometry = geometry;
            shape.glowSide = side;
            shape.glowSideSoftness = softness;
            return shape;
        }

        /// Appends @p rect drawn on its OWN new shape (@p shape, given the next
        /// free id) and returns the new rect's index: the way every multi-rect
        /// scene builds a config, so rect i sits on shape i and the frames match
        /// those of the config that held the geometry on the rect.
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

        /// The shape rect @p index is drawn on (a mutable reference into
        /// @p config.shapes).
        inline Shape &ShapeOfRect(Config &config, size_t index)
        {
            const uint32_t id = config.neon.rects[index].shapeId;
            Shape *shape = config.GetShape(id);
            return shape ? *shape : config.shapes.front();
        }
    } // namespace ToolShapes
} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_TOOLS_CONFIG_SHAPES_H_
