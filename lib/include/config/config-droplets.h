#ifndef _EDGE_LIGHTING_CONFIG_DROPLETS_H_
#define _EDGE_LIGHTING_CONFIG_DROPLETS_H_

// The droplets layer's configuration. Include config/config.h, which includes this.

#include "config/config-types.h"

namespace EdgeLighting
{
    /// Rain-on-glass droplets configuration.
    ///
    /// Droplets live in a band that follows the rounded-rect perimeter, whose
    /// thickness is @c bandWidth and whose side comes from
    /// @c Shape::glowSide of the shape it follows. Rain falls with screen-space gravity, so it
    /// streaks down the vertical runs of the band and beads along the
    /// horizontal ones. Droplet size scales with @c bandWidth, so the effect
    /// holds up however thin the band is.
    ///
    /// Drops are self-lit (transparent body + crescent rim + specular dot);
    /// there is no framebuffer capture or refraction pass. Refraction had
    /// nothing to displace over the smooth neon gradient this band lives on,
    /// so the whole capture/lens/wet-glass path was removed.
    typedef struct DropletsConfig
    {
        bool enable = false; ///< Enable or disable the droplets renderer

        /// Rain amount [0-1]. Drives the density of all droplet layers:
        /// low values leave only static condensation, high values add two
        /// trickling layers with trails.
        float amount = 0.7f;
        /// Trickle speed multiplier. 1 = the reference pace; 0 freezes the rain.
        float speed = 1.0f;
        /// Number of droplet lanes across the band, clamped to >= 1.
        /// 1 = drops as wide as the band; 2 = two lanes of half-width drops,
        /// and so on. Cell size follows from this and @c bandWidth: one lane
        /// is @c bandWidth / @c lanes pixels wide, so drops fit the band at
        /// any thickness.
        int lanes = 1;

        /// Band thickness in pixels. This is the droplets' entire world: the
        /// field is parameterised across it, and droplet size scales with it.
        /// Which side of the rect edge the band occupies is taken from
        /// @c Shape::glowSide - OUTSIDE grows outward, INSIDE inward,
        /// BOTH straddles the edge centred on it.
        float bandWidth = 24.0f;
        /// Gap in pixels between the rect edge and the band's inner boundary.
        /// 0 puts the band flush against the edge.
        float bandOffset = 0.0f;
        /// Drop colour multiplier: .rgb tints the drop's faint body, .a scales the
        /// whole drop's visibility (colour and alpha together, premultiplied: 1 is
        /// full, 0 hides the layer). Slightly blue by default for a cold-water
        /// cast; white = untinted. The rim and specular highlights stay white so
        /// drops read against any glow colour.
        glm::vec4 tint = glm::vec4(0.85f, 0.90f, 1.0f, 1.0f);

        /// The shape the band follows: a @c Shape::id, 0 meaning the first
        /// shape. The band's place, size, corner radius and side all come from
        /// it, and a disabled shape hides the layer.
        uint32_t followShape = 0;

        /// Derived from the field table (config/config-fields.h), defined in config-equality.cpp.
        bool operator==(const DropletsConfig &o) const;
        bool operator!=(const DropletsConfig &o) const { return !(*this == o); }
    } DropletsConfig;

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_CONFIG_DROPLETS_H_
