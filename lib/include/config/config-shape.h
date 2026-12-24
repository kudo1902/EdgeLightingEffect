#ifndef _EDGE_LIGHTING_CONFIG_SHAPE_H_
#define _EDGE_LIGHTING_CONFIG_SHAPE_H_

// A rect's geometry and the Shape that carries it (E1): every outline a layer
// follows. Include config/config.h, which includes this.

#include "config/config-types.h"

namespace EdgeLighting
{
    /// Geometry of the target rectangle.
    typedef struct RectGeometry
    {
        float width = 800.0f;                       ///< Rectangle width in pixels
        float height = 600.0f;                      ///< Rectangle height in pixels
        glm::vec2 position = glm::vec2(0.0f, 0.0f); ///< Top-left corner in viewport coordinates
        float cornerRadius = 40.0f;                 ///< Corner radius in pixels (0 = sharp corners)
        /// Traversal direction around the perimeter.
        /// CW starts at top-left and goes top → right → bottom → left (clockwise).
        /// CCW starts at top-left and goes left → bottom → right → top (counter-clockwise).
        Winding winding = Winding::COUNTER_CLOCKWISE;

        /// Derived from the field table (config/config-fields.h), defined in config-equality.cpp.
        bool operator==(const RectGeometry &o) const;
        bool operator!=(const RectGeometry &o) const { return !(*this == o); }
    } RectGeometry;

    /// The most shapes one @ref Config holds (a library limit, no GLSL reads it).
    /// Sized as four rects plus one per other layer when four was the rect cap;
    /// rects may share a shape, so it does not bound MAX_NEON_RECTS.
    constexpr int MAX_SHAPES = 8;

    /// ONE outline the layers draw on or follow (E1): where it is, whether it is
    /// there, and which side the glow and the droplets live on.
    ///
    /// A neon rect names its shape by @c NeonRectConfig::shapeId; the droplets,
    /// the flare, the debug box and (opt in) the spotlight clip name the one they
    /// follow. Rects may share a shape; a shape no rect names is legal. Id 0, or
    /// an id no shape carries, resolves to the first shape (@ref Config::ResolveShape).
    /// A shape leaving the list (an erase, or a resize dropping the tail)
    /// repoints every reference to its id to 0 - so erasing the FIRST shape moves
    /// them to the new first shape. @c id is identity (B6), handed out when the
    /// collection grows. @c enable false hides every follower but a spotlight
    /// clip, so a lamp is never suddenly unclipped.
    typedef struct Shape
    {
        uint32_t id = 0;       ///< Stable identity; 0 = anonymous (never matched)
        RectGeometry geometry; ///< Place and shape of the outline
        bool enable = true;    ///< Hides every follower while false (see above)

        /// Restrict the glow (and the droplets' band) to one side of the line,
        /// or let it spill both ways. Moved here from @c NeonRectConfig so the
        /// layers that follow the shape read the same side.
        GlowSide glowSide = GlowSide::BOTH;
        /// Feather width in px of the one-sided cut, from the edge INTO the lit side;
        /// 0 is pixel-tight (floored to one px of analytic coverage, antialiased).
        /// It reaches half a pixel back across the line, as the opaque fill's box
        /// filter does, so a glow and a fill on the same side share one edge at any
        /// softness. Coverage on the graded output - multiplied into the linear
        /// emission the tone map would undo it and stair-step. Ignored with
        /// GlowSide::BOTH; the cutoffs have their own @c Cutoff::softness.
        float glowSideSoftness = 0.0f;

        /// Derived from the field table (config/config-fields.h), defined in config-equality.cpp.
        bool operator==(const Shape &o) const;
        bool operator!=(const Shape &o) const { return !(*this == o); }
    } Shape;

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_CONFIG_SHAPE_H_
