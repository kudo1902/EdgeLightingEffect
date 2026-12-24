#ifndef _EDGE_LIGHTING_CONFIG_TYPES_H_
#define _EDGE_LIGHTING_CONFIG_TYPES_H_

// The types more than one part of the configuration shares: the winding, the
// glow side, a cutoff, the opaque and blend modes, a clip area, a colour stop,
// a segment boost and an arc. Include config/config.h, which includes this.

#include "config/capacities.h" // MAX_SEGMENT_BOOSTS + MAX_ARCS, tied to the shaders by lib/src/config/capacities-check.cpp
#include <glm/glm.hpp>
#include <cstdint>
#include <vector>

namespace EdgeLighting
{
    // -----------------------------------------------------------------------
    // Shared types
    // -----------------------------------------------------------------------

    /// Direction of traversal around the perimeter.
    typedef enum class Winding
    {
        CLOCKWISE,
        COUNTER_CLOCKWISE
    } Winding;

    /// Which side of the rectangle edge the neon glow is emitted from.
    typedef enum class GlowSide
    {
        BOTH,   ///< Glow on both sides of the line (default neon look)
        INSIDE, ///< Glow only inside the rectangle (outer half goes dark)
        OUTSIDE ///< Glow only outside the rectangle (interior goes dark)
    } GlowSide;

    /// A hard limit on one side of the rect edge. The glow takes a pair
    /// (@c NeonRectConfig::insideCutoff / @c outsideCutoff), the opaque fill
    /// another (@c opaqueInsideCutoff / @c opaqueOutsideCutoff); neither pair
    /// reaches the other layer.
    ///
    ///   enable   - true: the layer ends at @c size, faded over @c softness px
    ///              past it. false: uncapped - the glow decays on its own, an
    ///              INSIDE fill covers the rect and an OUTSIDE fill runs to the
    ///              viewport edge.
    ///   size     - px from the rect edge to where the feather STARTS (always
    ///              positive). The layer is untouched up to it. Past the glow's
    ///              reach it does nothing to the glow; an INSIDE fill stops
    ///              changing at min(width, height) / 2.
    ///   softness - feather width in px, running OUTWARD from @c size: full
    ///              strength at @c size, 50% at size + softness / 2, gone at
    ///              size + softness. The ramp's WIDTH is floored at one
    ///              destination pixel so the edge stays antialiased (0 is
    ///              pixel-tight, not hard); below the floor the ramp is centred on
    ///              size + softness / 2, so it starts up to half a pixel inside
    ///              @c size. The same at every resolution scale: the glow's edges
    ///              are drawn at full resolution, by the blit or the edge ring.
    ///
    /// On the glow a cutoff on the side @c Shape::glowSide already culls is
    /// ignored (the cut is the tighter bound; applying both cut into the band the
    /// blit rebuilds the cut from - docs/design/glow-side-comparison.md). The fill
    /// has no glow side, so its pair always applies.
    typedef struct Cutoff
    {
        bool enable = true;
        float size = 32.0f;
        float softness = 4.0f;

        /// Derived from the field table (config/config-fields.h), defined in config-equality.cpp.
        bool operator==(const Cutoff &o) const;
        bool operator!=(const Cutoff &o) const { return !(*this == o); }
    } Cutoff;

    /// Where the opaque-mode fill covers pixels. All modes fill @c
    /// NeonRectConfig::opaqueColor; the neon emission still composites on top of the
    /// fill inside the glow band. Cutoff distances come from the fill's OWN
    /// pair, @c NeonRectConfig::opaqueInsideCutoff / @c opaqueOutsideCutoff (both
    /// positive pixel values measured from the rect edge along their respective
    /// sides) - not from the glow's @c insideCutoff / @c outsideCutoff.
    typedef enum class OpaqueMode
    {
        NONE,    ///< No opaque pass; the effect composites transparently over whatever's behind it.
        OUTSIDE, ///< Fill only the outer half of the band: 0 <= d <= opaqueOutsideCutoff.
        INSIDE,  ///< Fill only the inner half of the band: -opaqueInsideCutoff <= d <= 0.
        BOTH,    ///< Fill the whole band: -opaqueInsideCutoff <= d <= +opaqueOutsideCutoff.
        ALL      ///< Fill the whole viewport (matches the old opaque=true + glowSide=BOTH behaviour).
    } OpaqueMode;

    /// Interpolation colour space for multi-stop blending.
    typedef enum class BlendSpace
    {
        RGB, ///< Blend directly in linear RGB.
        HSV, ///< Convert to HSV, interpolate, convert back (avoids muddy mid-tones).
        HSL  ///< Convert to HSL, interpolate; smoother mid-tones through neutral gray.
    } BlendSpace;

    /// Which side of a @ref ClipArea survives the cut.
    typedef enum class ClipMode
    {
        KEEP_INSIDE, ///< Output survives INSIDE the area and is cut off outside it.
        KEEP_OUTSIDE ///< Output survives OUTSIDE the area; the area is a hole in it.
    } ClipMode;

    /// A rounded-rectangle region, in APP coordinates, that cuts a layer's
    /// output off on the side @c mode names - shared, not a layer's own, though
    /// today only @c SpotlightConfig::clipArea takes one.
    ///
    /// Coverage on the shaded result, evaluated per fragment (rounded and
    /// feathered), so a clipped layer is the same layer with part missing; not a
    /// scissor. A consumer may also narrow its geometry to the area under
    /// @c KEEP_INSIDE. Its own rectangle by default; the spotlight can follow a
    /// shape instead (@c SpotlightConfig::clipFollowsShape).
    ///
    /// NO ENABLE FLAG: whether it bites is the consumer's opt-in
    /// (@c SpotLight::clipped). The default area is 0 x 0, and a zero-size
    /// KEEP_INSIDE area cuts an opted-in consumer to nothing, silently - set the
    /// rectangle before opting a lamp in.
    typedef struct ClipArea
    {
        /// TOP-LEFT corner of the area in APP coordinates - the same space as
        /// @c RectGeometry::position and @c SpotLight::position: origin at the
        /// viewport's top-left, +x right, +y DOWN.
        glm::vec2 position = glm::vec2(0.0f, 0.0f);
        /// Area size in px. **Zero is a meaningful value, not "unset":** under
        /// @c ClipMode::KEEP_INSIDE a zero-size area keeps nothing, so every
        /// consumer that opted in draws nothing at all. That is deliberate -
        /// treating a degenerate area as "no clip" would light the whole
        /// output instead, the opposite of what a caller that set width to 0
        /// asked for - but it does mean these two default to a state that
        /// blanks anything pointed at them. See the struct comment.
        float width = 0.0f;
        float height = 0.0f; ///< See @ref width.

        /// Corner rounding in px, clamped by the consumer to half the shorter
        /// side. 0 is a sharp rectangle.
        float cornerRadius = 0.0f;

        /// Width of the fade across the cut, in px. 0 is a hard edge, and on a
        /// smooth gradient a hard edge is a visibly aliased one - there is no
        /// contrast to hide the staircase the way a cut through a sharp
        /// feature would. 1.0 - the default - is a single pixel of feather,
        /// enough to antialias the boundary and nothing more. Larger values
        /// are a look, not a fix.
        float edgeSoftness = 1.0f;

        /// Whether the inside of the area survives, or the outside.
        ClipMode mode = ClipMode::KEEP_INSIDE;

        /// Derived from the field table (config/config-fields.h), defined in config-equality.cpp.
        bool operator==(const ClipArea &o) const;
        bool operator!=(const ClipArea &o) const { return !(*this == o); }
    } ClipArea;

    /// A colour stop along the perimeter.
    ///
    /// @c color.a is an EMISSION SCALE at this stop, not a blend opacity: the
    /// renderers bake it into their LUTs' alpha channel and the neon shaders
    /// multiply it into the FILAMENT's emission magnitude at that perimeter
    /// position: 1 = full brightness (default), 0 = no line there. It does NOT
    /// reach the halo or the bloom, which scale with a gathered coverage the
    /// emission table builds without alpha - an alpha-0 stretch keeps its full
    /// glow (V18 in docs/records/review-findings.md, open). To dim the glow along part
    /// of the ring, gate it with arcs or an arc's intensity instead. It interpolates linearly between stops in every
    /// @ref BlendSpace (the hue-space conversions apply to @c .rgb only).
    typedef struct ColorStop
    {
        float position;  ///< Normalised position along the perimeter [0-1].
        glm::vec4 color; ///< RGB colour + alpha emission scale at this stop.

        /// Derived from the field table (config/config-fields.h), defined in config-equality.cpp.
        bool operator==(const ColorStop &o) const;
        bool operator!=(const ColorStop &o) const { return !(*this == o); }
    } ColorStop;

    /// A travelling coloured light on the perimeter. Several can be active at
    /// once; each contributes additively to the shader output (independent of
    /// @c NeonRectConfig::intensity), so a segment can shine on a dark arc.
    ///
    /// The @c boost sets its peak brightness (was a multiplier under the old
    /// multiplicative model; now the segment's absolute amplitude in the
    /// additive compose). The @c length sets the segment's visible span on the
    /// perimeter - @c colorStops are laid across that span head-to-tail.
    ///
    /// If @c colorStops is empty, the segment inherits the base gradient at
    /// its current perimeter samples - so a plain boost without stops looks
    /// like a bright spot in the base colour, matching the old feel.
    typedef struct SegmentBoost
    {
        float position = 0.0f; ///< Centre in [0, 1) perimeter position.
        float length = 0.15f;  ///< Width as a fraction of the perimeter (~2σ).
        float boost = 0.0f;    ///< Peak brightness (absolute; added on top of the base arc).
        /// Colour stops laid across the segment's span, head-to-tail. Empty
        /// means "inherit the base gradient" - the segment then reads its
        /// colour from @c NeonRectConfig::colorStops at each perimeter sample it
        /// touches.
        std::vector<ColorStop> colorStops;
        /// Blend space for interpolating @c colorStops. Ignored when
        /// @c colorStops is empty (the base gradient's blend space applies).
        BlendSpace blendSpace = BlendSpace::RGB;
        /// Stable identity of this light among its rect's segments, so an owner can
        /// address "its" segment whatever other writers do to the list (util/light-ids.h
        /// hands ids out, one past the highest live). LAST member on purpose: the
        /// aggregate initialisers that name the render fields positionally stay valid.
        /// 0 means "no identity yet" (a hand-built element); never matched by a lookup.
        /// Compared by operator== (the table derives it) but never read by the renderer.
        uint32_t id = 0;

        /// Derived from the field table (config/config-fields.h), defined in config-equality.cpp.
        bool operator==(const SegmentBoost &o) const;
        bool operator!=(const SegmentBoost &o) const { return !(*this == o); }
    } SegmentBoost;

    /// A slice of the perimeter that is "on". Several can coexist; overlap
    /// resolves winner-take-all (the arc with the largest mask * intensity
    /// at a given sample owns the emission there), so two adjacent arcs of
    /// different colours crossfade smoothly at the seam because the arc mask
    /// is already smoothstepped one sample-wide.
    ///
    /// The @c intensity multiplier is independent of @c NeonRectConfig::intensity -
    /// dropping one arc's intensity to 0 leaves the others unaffected.
    ///
    /// If @c colorStops is empty, the arc inherits the base gradient at its
    /// current perimeter samples, matching the pre-multi-arc behaviour.
    typedef struct Arc
    {
        float start = 0.0f;     ///< Arc start in [0, 1) perimeter position.
        float length = 1.0f;    ///< Fraction of the perimeter lit (0 = off, 1 = full).
        float intensity = 1.0f; ///< Per-arc brightness multiplier (independent of NeonRectConfig::intensity).
        /// Colour stops laid across the arc's span, head-to-tail. Empty means
        /// "inherit the base gradient" - the arc then reads its colour from
        /// @c NeonRectConfig::colorStops at each perimeter sample it touches.
        std::vector<ColorStop> colorStops;
        /// Blend space for interpolating @c colorStops. Ignored when
        /// @c colorStops is empty (the base gradient's blend space applies).
        BlendSpace blendSpace = BlendSpace::RGB;
        /// Stable identity of this arc among its rect's arcs; see @c SegmentBoost::id.
        /// The default arc of @c NeonRectConfig::arcs carries id 1.
        uint32_t id = 0;

        /// Derived from the field table (config/config-fields.h), defined in config-equality.cpp.
        bool operator==(const Arc &o) const;
        bool operator!=(const Arc &o) const { return !(*this == o); }
    } Arc;

    /// The arc a fresh rect carries: the full ring, id 1. An aggregate cannot say
    /// "default but for the id" in one token, so the default of
    /// @c NeonRectConfig::arcs is this.
    inline Arc DefaultArc()
    {
        Arc arc;
        arc.id = 1;
        return arc;
    }

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_CONFIG_TYPES_H_
