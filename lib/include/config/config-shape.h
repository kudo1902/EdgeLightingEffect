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

    /// The most shapes one @ref Config holds: @c Config::shapes is capped at this
    /// by the generic collection surface (a limit of the library, no GLSL reads
    /// it). Eight is the four neon rects plus one for each other layer to follow.
    constexpr int MAX_SHAPES = 8;

    /// ONE outline the layers draw on or follow (E1): where it is, whether it is
    /// there, and which side of it the glow and the droplets live on.
    ///
    /// A neon rect names the shape it draws on by @c NeonRectConfig::shapeId; the
    /// droplets, the lens flare, the debug box and (optionally) the spotlight clip
    /// name the shape they follow the same way. Two rects may share a shape, and a
    /// shape no rect names is legal - other layers follow it and the neon draws
    /// nothing for it. An id of 0 means "the first shape"; an id no shape carries
    /// resolves to the first shape too (@ref Config::ResolveShape), and the layer
    /// logs it once per change.
    ///
    /// Leaving the list - an erase, or a resize that drops the tail - repoints
    /// every reference to the shape's id to 0, "the first shape", so a later grow
    /// that reuses the id cannot retarget them. Note that erasing the FIRST shape
    /// therefore moves every 0-reference (and every dangling one) to the NEW
    /// first shape.
    ///
    /// @c id is identity, not configuration (B6): read-only through the generic
    /// surface, handed out when the collection grows. @c enable false hides
    /// every follower except a spotlight clip, which stays so a lamp is never
    /// suddenly unclipped.
    typedef struct Shape
    {
        uint32_t id = 0;       ///< Stable identity; 0 = anonymous (never matched)
        RectGeometry geometry; ///< Place and shape of the outline
        bool enable = true;    ///< Hides every follower while false (see above)

        /// Restrict the glow (and the droplets' band) to one side of the line,
        /// or let it spill both ways. Moved here from @c NeonRectConfig so the
        /// layers that follow the shape read the same side.
        GlowSide glowSide = GlowSide::BOTH;
        /// TOTAL feather width in pixels of the one-sided cut, measured from
        /// the rect edge INTO the lit side. 0 = a pixel-tight edge (floored to
        /// the same 1 px analytic coverage the opaque fill uses at @c d = 0,
        /// so the cut is antialiased rather than stair-stepped); 2 = a subtle
        /// feather. Ignored when glowSide == BOTH.
        ///
        /// The feather reaches back across the line by half a pixel and no
        /// further - exactly as far as the fill's own box filter does - which
        /// is what keeps the glow registered with an @c OpaqueMode fill on the
        /// same side: @c GlowSide::OUTSIDE plus @c OpaqueMode::OUTSIDE share
        /// one edge at @c d = 0 at any softness.
        ///
        /// The cut is COVERAGE, applied to the graded output rather than to
        /// the linear emission. Multiplied in ahead of the tone map it would
        /// be largely undone by it - a half-covered pixel comes out at 94% of
        /// a full one, so the cut stair-steps, and a feather is not even
        /// monotonic (softness 4 reads 179, 215, 212, 186 over its first four
        /// pixels: brightening for two of them before it fades).
        ///
        /// Does NOT affect the inside/outside cutoff boundaries - those use
        /// @c Cutoff::softness so the two feathers can be tuned independently.
        float glowSideSoftness = 0.0f;

        /// Derived from the field table (config/config-fields.h), defined in config-equality.cpp.
        bool operator==(const Shape &o) const;
        bool operator!=(const Shape &o) const { return !(*this == o); }
    } Shape;

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_CONFIG_SHAPE_H_
