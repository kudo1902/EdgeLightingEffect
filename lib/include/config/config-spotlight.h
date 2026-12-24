#ifndef _EDGE_LIGHTING_CONFIG_SPOTLIGHT_H_
#define _EDGE_LIGHTING_CONFIG_SPOTLIGHT_H_

// The spotlight layer: one SpotLight per lamp and the SpotlightConfig rig.
// Include config/config.h, which includes this.

#include "config/config-types.h"
#include <vector>

namespace EdgeLighting
{
    /// One spotlight: a cone of light with its own place and aim.
    ///
    /// Nothing here is derived from a @ref Shape (unless @c SpotlightConfig::clipFollowsShape is on, for the clip only). Unlike every other
    /// renderer in this library, the spotlight layer is not a perimeter effect
    /// - a lamp sits where the caller puts it and points where the caller aims
    /// it, and the rect is not involved in the light at all.
    typedef struct SpotLight
    {
        /// Lamp position in APP coordinates - the same space as
        /// @c RectGeometry::position: origin at the viewport's TOP-LEFT,
        /// +x right, +y DOWN.
        ///
        /// Deliberately NOT rect-local, which has one consequence worth
        /// stating plainly: moving @c RectGeometry::position moves the rect
        /// and leaves the lamps where they are. If a rig should travel with
        /// the frame, the caller moves it.
        glm::vec2 position = glm::vec2(0.0f, 0.0f);
        /// Direction the beam points, in degrees. 0 = +x (right), increasing
        /// CLOCKWISE on screen - which is what a +y-down space makes natural:
        /// 90 = straight down, 180 = left, 270 = up.
        float angle = 90.0f;
        /// Full field angle of the cone in degrees. The beam has no hard edge
        /// at this angle; it is the width of the gaussian, not a cut.
        float beamAngle = 26.0f;
        /// Distance in px along the axis at which the beam falls to 1/e of its
        /// peak. Not where it ends - the renderer solves for that.
        ///
        /// **Not the only thing that decides reach, and at long range not even
        /// the main one.** See @ref spreadFalloff.
        float throwLength = 215.0f;

        /// How much of the beam's SPREAD loss to apply: the term becomes
        /// `pow(apertureWidth / halfW, spreadFalloff)`, in [0, 2]. 1.0 (default) is
        /// the physical inverse-linear spread - the reason a lamp fades long before
        /// @c throwLength says, which no throw can fix; 0.5 halves the decay in log
        /// terms; 0 removes it (a searchlight, bounded only by the throw); above 1 a
        /// tighter pool. The near field is unchanged (the term is 1 at the lamp).
        /// It costs fill: the strip is solved to where the light drops under half a
        /// step, so a lower value draws further - lower it with @c throwLength, not
        /// on top of it. Clamped to [0, 2]; a negative value would brighten with
        /// distance, so has no strip.
        float spreadFalloff = 1.0f;
        /// Half-width of the beam at the lamp itself, in px. Also sets how
        /// tight the bright core is, since the cone's brightness carries a
        /// factor of @c apertureWidth / (width at this distance).
        float apertureWidth = 13.0f;
        /// Beam cross-section softness in [0, 1]. 0 is the tightest gaussian,
        /// 1 the broadest. There is no value that produces a visible beam
        /// EDGE - see spotlight.frag.
        float softness = 0.55f;
        /// Master brightness for this lamp.
        float intensity = 1.15f;
        /// Aperture glow strength - the bright spill right at the lamp.
        /// 0 removes the term, and removes its cost with it.
        float bloom = 0.4f;
        /// Aperture glow size in px.
        float bloomRadius = 20.0f;
        /// Colour temperature in Kelvin, baked to linear RGB on the CPU. Warm
        /// tungsten is around 2700-3200; 5600 is daylight; above ~6500 goes
        /// blue.
        float colorTemp = 5600.0f;
        /// Linear RGB multiplied onto the blackbody colour @c colorTemp bakes - how
        /// a gelled lamp reaches the greens, cyans and magentas the Kelvin curve
        /// cannot (a gel over tungsten and over daylight are different colours, so
        /// it multiplies). Not clamped: above 1 is legal and grows the solved strip
        /// to match. All zero switches the lamp off, drawing no geometry.
        glm::vec3 tint = glm::vec3(1.0f, 1.0f, 1.0f);
        /// false skips the lamp without removing it from the list, so a host
        /// can keep indices (and any animation bound to them) stable.
        bool enable = true;

        /// Whether @c SpotlightConfig::clipArea cuts THIS lamp off - per lamp,
        /// since a lamp washing one panel should stop at its edge while one lighting
        /// the scene should not. The ONLY gate (@ref ClipArea has no enable), default
        /// false. The area defaults to 0 x 0, and a zero-size KEEP_INSIDE area keeps
        /// nothing, so set the rectangle before this or the lamp goes dark.
        bool clipped = false;

        /// Derived from the field table (config/config-fields.h), defined in config-equality.cpp.
        bool operator==(const SpotLight &o) const;
        bool operator!=(const SpotLight &o) const { return !(*this == o); }
    } SpotLight;

    /// Spotlight layer: independently placed lamps in app coordinates, LIGHT
    /// ONLY (no backdrop, no fixtures), SCREENED over what is behind -
    /// `dst + src * (1 - dst)`, so overlapping lamps approach full scale instead
    /// of clipping. Nothing occludes a cone; the one thing that stops light is
    /// @c clipArea, a cut opted into per lamp by @c SpotLight::clipped.
    typedef struct SpotlightConfig
    {
        bool enable = false; ///< Enable or disable the spotlight renderer

        /// The lamps. Entries past @c SPOT_MAX_LAMPS are ignored at draw
        /// time rather than rejected here, so a host can keep a longer list
        /// around and enable a subset.
        std::vector<SpotLight> lamps;

        /// The region that cuts the light off, and which side survives - only for
        /// lamps with @c SpotLight::clipped set; inert with none. Under
        /// @c KEEP_INSIDE the strips are narrowed to it too.
        ClipArea clipArea;

        /// Fraction of the viewport the lamps are shaded at before a bilinear blit
        /// back; 1.0 (default) draws straight onto the target. Clamped to (0, 1].
        /// Lossless in shape (the shader works in full-res lamp-local px), half
        /// float with a full-resolution dither. But this layer already draws only
        /// what its lamps light, so the blit's full viewport of fragments is a floor:
        /// it wins only once the strips exceed about 4/3 of the viewport (roughly six
        /// default lamps). Measure before lowering it; see
        /// docs/guides/spotlight-renderer.md section 4.6.
        ///
        /// Held at 1.0 while any enabled lamp is @c clipped: a reduced buffer would
        /// resolve the clip at its own texel pitch (up to 101/255 off at 0.25). The
        /// value is kept and both transitions are logged.
        float resolutionScale = 1.0f;

        /// Whether @c clipArea takes its place and size from a shape: while on,
        /// the clip's position, width, height and corner radius are those of
        /// the shape @c clipShape names, and its @c edgeSoftness and @c mode
        /// stay its own. Off by default - the clip is then independent app
        /// coordinates, as it has always been. Moving the followed shape moves
        /// the clip (and, under @c ClipMode::KEEP_INSIDE, narrows the strips).
        /// A disabled shape does NOT unclip: the clip keeps following it, so a
        /// lamp is never suddenly lit everywhere.
        bool clipFollowsShape = false;

        /// The shape the clip follows while @c clipFollowsShape is on: a
        /// @c Shape::id, 0 meaning the first shape.
        uint32_t clipShape = 0;

        /// Derived from the field table (config/config-fields.h), defined in config-equality.cpp.
        bool operator==(const SpotlightConfig &o) const;
        bool operator!=(const SpotlightConfig &o) const { return !(*this == o); }
    } SpotlightConfig;

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_CONFIG_SPOTLIGHT_H_
