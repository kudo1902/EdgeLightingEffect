#ifndef _EDGE_LIGHTING_CONFIG_LENS_FLARE_H_
#define _EDGE_LIGHTING_CONFIG_LENS_FLARE_H_

// The lens flare's configuration. Include config/config.h, which includes this.

#include "config/config-types.h"

namespace EdgeLighting
{
    /// Lens-flare renderer configuration. Draws a full lens flare (sun core
    /// with rays + hex-aperture chromatic ghosts) as a single fullscreen pass.
    /// See lens-flare.frag for the port notes and licence caveat.
    ///
    /// The sun rides the perimeter of the shape @c followShape names (same
    /// parameter space as @c SegmentBoost::position and @c Arc::start), so it
    /// animates with the neon's modulators and stays tied to that outline; a
    /// disabled shape hides the layer.
    typedef struct LensFlareConfig
    {
        bool enable = false;
        /// Sun position as a perimeter progress in [0, 1). 0 = top-left,
        /// winding follows @c RectGeometry::winding. The renderer converts
        /// this to a viewport pixel via @c GeometryUtils::GetPointOnRectangle.
        float perimeterPosition = 0.0f;
        /// Signed distance in pixels from the rect edge. Positive pushes the
        /// sun outward (away from the rect centre), negative pulls it inward.
        /// The sun rides the constant-distance offset of the rect - itself a
        /// rounded rect with radius @c cornerRadius + offset - and
        /// @c perimeterPosition advances by arc length along *that* curve, so
        /// the sun keeps a constant speed through the corners. An offset below
        /// -cornerRadius clamps the corners square rather than inverting them.
        float perimeterOffset = 0.0f;
        /// Radius scale for the sun disc. 1.0 = reference look; larger values
        /// grow the visible disc proportionally. Independent of @c intensity:
        /// the shader's sun terms carry a softening floor that gives each
        /// falloff a finite, size-invariant peak, so this sets the radius and
        /// @c intensity sets the brightness. (A raw power-law falloff is scale
        /// free, which made an uncompensated size scale behave as a second,
        /// non-linear brightness knob - see lens-flare.frag.)
        ///
        /// Does not scale the ray extent: the ray term has no distance falloff,
        /// so how far the rays reach is set by the shader's global envelope.
        /// Ghosts sit along the axis in normalised viewport space and are not
        /// affected by size either.
        float size = 1.0f;
        /// Warm tint applied to the sun core + rays. Ghosts stay procedural.
        glm::vec4 color = glm::vec4(1.0f, 0.92f, 0.75f, 1.0f);
        /// Master brightness multiplier.
        float intensity = 1.0f;
        /// Ghost / hex-aperture strength (0 = suppress ghosts, 1 = reference).
        float spread = 1.0f;
        /// Stretches the ghost placement along the sun-to-centre axis
        /// (1.0 = reference spacing). Because reference spacing is
        /// proportional to the sun-to-centre distance, ghosts crowd together
        /// when the sun sits near a screen edge (e.g. top-centre) and spread
        /// out at a corner; raise this to push them apart in the crowded case.
        /// Affects placement only - per-ghost colour and size are unchanged.
        float ghostSpacing = 1.0f;
        /// Uniform ghost size / falloff exponent shared by every ghost. The
        /// reference gave each ghost a random size in ~[1.4, 4.7]; this fixes
        /// them all to one value so they read as the same size. Larger = bigger
        /// softer ghosts. Default matches the reference's average look.
        float ghostSize = 2.2f;
        /// Signed shift of every ghost's distance along the sun-to-centre
        /// axis. dist 0 is the screen centre and dist ~ -1 sits on the sun, so
        /// 0.0 = reference (ghosts bloom around the centre) and negative values
        /// pull the whole cluster off centre and up against the sun / border
        /// edge. Default biases the ghosts toward the border.
        float ghostOffset = -1.5f;
        /// Colour the ghosts lean toward when @c ghostTint > 0 (linear RGB).
        glm::vec3 ghostColor = glm::vec3(1.0f, 1.0f, 1.0f);
        /// Blend from the procedural per-ghost rainbow (0.0 = reference look)
        /// to a single @c ghostColor for every ghost (1.0). Ghost brightness /
        /// falloff is unaffected; only the hue is tinted.
        float ghostTint = 0.0f;
        /// Ghost convergence / reference point in normalised screen coords
        /// (0..1, origin top-left, y-down). The ghosts pivot about this point
        /// and their sun->centre axis runs through it, instead of always using
        /// the screen centre. (0.5, 0.5) = screen centre = the historical look.
        /// The sun's own rays and vignette are unaffected.
        glm::vec2 flareCenter = glm::vec2(0.5f, 0.5f);
        /// Angular density of the ray pattern in [0, 1]. 0 = a single broad
        /// ray, 1 = the densest packed sunburst. The renderer quantises this
        /// to an integer slot count internally (so the shader's ray pattern
        /// closes cleanly at the 2 PI wrap); this field is a fraction so the
        /// caller doesn't have to think in slot counts.
        ///
        /// Not directly countable on screen: each slot's ray gets a random
        /// length in [0.15x, 1.0x] (see lens-flare.frag), so some slots
        /// produce visible spikes and others produce short stubs.
        float rayDensity = 0.25f;
        /// Sun / ray rotation rate in revolutions per second. 0 = static;
        /// positive = counter-clockwise (screen space, y-up). Ghosts stay
        /// anchored on the sun-to-centre axis and are not rotated.
        float rotationRate = 0.0f;

        /// Fraction of the viewport the flare is rendered at before being
        /// bilinear-blitted back to full resolution. 1.0 draws straight onto
        /// the target framebuffer with no offscreen buffer and no blit; below
        /// that costs @c resolutionScale^2 as many shaded fragments.
        ///
        /// Nearly lossless here, more so than for the neon: the flare is all
        /// smooth low-frequency light (soft glow, ghosts, rays) and the shader
        /// normalises every term by @c uResolution, so it is scale invariant -
        /// drawing into a smaller buffer reproduces the same picture rather
        /// than a differently-shaped one.
        ///
        /// Clamped to [MIN_RESOLUTION_SCALE, 1] at draw time. Above 1.0 is refused rather than
        /// supersampled: the point of the knob is to shade FEWER fragments,
        /// and honouring 2.0 would quietly allocate four times the viewport.
        float resolutionScale = 1.0f;

        /// The shape the sun rides: a @c Shape::id, 0 meaning the first shape.
        /// A disabled shape hides the layer.
        uint32_t followShape = 0;

        /// Derived from the field table (config/config-fields.h), defined in config-equality.cpp.
        bool operator==(const LensFlareConfig &o) const;
        bool operator!=(const LensFlareConfig &o) const { return !(*this == o); }
    } LensFlareConfig;

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_CONFIG_LENS_FLARE_H_
