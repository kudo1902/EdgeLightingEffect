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

        /// How much of the beam's SPREAD loss to apply, as an exponent in
        /// [0, 2]. 1.0 is the physical falloff and the default; 0.0 removes it
        /// entirely.
        ///
        /// spotlight.frag carries `(apertureWidth / halfW)` - the beam's
        /// energy spread as the cone widens, which is what stops a wide beam
        /// reading as brighter than a narrow one at equal intensity. That term
        /// decays as 1/distance, and it is the reason a lamp fades out long
        /// before @c throwLength says it should: with the default aperture and
        /// a 26 degree beam it is already down to 5% at 1000 px, while the
        /// throw term at 3000 px of throw is still at 72%. **Raising
        /// throwLength cannot fix that** - even an infinite throw leaves the
        /// spread term in place.
        ///
        /// This exponent is the knob that can. The term becomes
        /// `pow(apertureWidth / halfW, spreadFalloff)`:
        ///
        ///   1.0 - inverse-linear spread. Physical, and what every lamp did
        ///         before this field existed.
        ///   0.5 - halves the decay in log terms; a lamp that read 78/255 at
        ///         1000 px reads 183.
        ///   0.0 - no spread loss at all. The cone still widens geometrically,
        ///         but brightness along the axis is then limited only by
        ///         @c throwLength. Searchlight, not lamp.
        ///   > 1 - decays FASTER than physical: a tighter pool of light with a
        ///         dimmer surround.
        ///
        /// Nothing about the near field moves: at the lamp `halfW` is
        /// `apertureWidth`, so the term is 1 at any exponent.
        ///
        /// **It costs fill.** The renderer solves where the falloff drops
        /// under half an 8-bit step and draws a strip that stops there, so
        /// lowering this grows the geometry to match - that is the light
        /// travelling further, and the fragments come with it. At 0 the solve
        /// falls back to the throw term alone, which at a long throw can be
        /// tens of thousands of px: bounded by the viewport when it draws, but
        /// no longer a small strip. Lower it with @c throwLength, not on top
        /// of it.
        ///
        /// Clamped to [0, 2] by the renderer. Negative is refused rather than
        /// honoured: it would make the beam BRIGHTEN with distance, which has
        /// no finite support and therefore no strip to draw.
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
        /// Linear RGB multiplied onto the blackbody colour @c colorTemp bakes.
        ///
        /// Blackbody radiation cannot produce a saturated green, cyan or
        /// magenta - the Kelvin curve runs amber to white to blue-white and
        /// nowhere else - so this is how a gelled or coloured lamp is reached.
        /// White (the default) leaves @c colorTemp's colour exactly as it was.
        ///
        /// Multiplies rather than replaces on purpose: a gel in front of a
        /// tungsten lamp and the same gel in front of a daylight lamp are
        /// different colours, and keeping both controls preserves that.
        ///
        /// NOT clamped, and values above 1 are legal - the renderer folds the
        /// brightest channel of @c colorTemp * @c tint into the bound it
        /// solves the geometry against, so a boosted tint grows the lit region
        /// instead of being clipped by a strip that was sized without it.
        /// An all-zero tint switches the lamp off as surely as
        /// @c intensity 0 does, and costs the same: no geometry at all.
        glm::vec3 tint = glm::vec3(1.0f, 1.0f, 1.0f);
        /// false skips the lamp without removing it from the list, so a host
        /// can keep indices (and any animation bound to them) stable.
        bool enable = true;

        /// Whether @c SpotlightConfig::clipArea cuts THIS lamp off.
        ///
        /// Per lamp rather than per layer because the two kinds of lamp in a
        /// rig want opposite answers: a lamp that exists to wash one panel
        /// should stop at its edge, while a lamp lighting the scene around it
        /// should cross the same boundary untouched. Default false, so adding
        /// a clip area to an existing rig changes nothing until a lamp asks
        /// for it.
        ///
        /// Named for the STATE it puts the lamp in, not for the thing doing
        /// the cutting: @c clipped is a lamp property, @c clipArea is the
        /// region. They used to both be called @c clip, one field apart, which
        /// made `light.clip` read like an area and `spotlight.clip` read like
        /// a flag.
        ///
        /// **The ONLY gate.** @ref ClipArea carries no enable flag of its own,
        /// so this bit alone decides whether the area touches this lamp - one
        /// place to look, and nothing that can be "on but dormant". The cost
        /// is that the area's own defaults are not a safe resting state: it is
        /// 0 x 0, and a zero-size @c KEEP_INSIDE area keeps nothing, so
        /// setting this before giving @c SpotlightConfig::clipArea a size
        /// blanks the lamp. Set the rectangle first.
        bool clipped = false;

        /// Derived from the field table (config/config-fields.h), defined in config-equality.cpp.
        bool operator==(const SpotLight &o) const;
        bool operator!=(const SpotLight &o) const { return !(*this == o); }
    } SpotLight;

    /// Spotlight renderer configuration: a list of independently placed lamps.
    ///
    /// The layer emits LIGHT ONLY - no backdrop, no fixture housings, no floor
    /// - and SCREENS over whatever is behind it, `dst + src * (1 - dst)`:
    /// light only adds, but overlapping lamps approach full scale instead of
    /// clipping. Nothing is occluded by the rect: a cone crosses the frame
    /// freely.
    ///
    /// The one thing that DOES stop light is @c clip - an explicit area, opted
    /// into per lamp by @c SpotLight::clipped. That is a cut, not a shadow:
    /// nothing in the scene casts it and nothing in the scene blocks it.
    typedef struct SpotlightConfig
    {
        bool enable = false; ///< Enable or disable the spotlight renderer

        /// The lamps. Entries past @c SPOT_MAX_LAMPS are ignored at draw
        /// time rather than rejected here, so a host can keep a longer list
        /// around and enable a subset.
        std::vector<SpotLight> lamps;

        /// The region that cuts this layer's light off, and which side of it
        /// survives. Applies only to lamps with @c SpotLight::clipped set -
        /// that bit is the whole gate, since @ref ClipArea has no enable of
        /// its own. With no lamp opted in this is inert, whatever it holds.
        ///
        /// The shape is shared (@ref ClipArea) rather than spotlight-specific;
        /// what IS specific to this layer is the per-lamp opt-in beside it,
        /// and that the @c KEEP_INSIDE case also narrows the strip geometry.
        ClipArea clipArea;

        /// Fraction of the viewport the lamps are rendered at before being
        /// bilinear-blitted back to full resolution. 1.0 draws straight onto
        /// the target framebuffer with no offscreen buffer and no blit; below
        /// that shades @c resolutionScale^2 as many fragments.
        ///
        /// **Lossless in shape, and cheaper only above a threshold.** The
        /// fragment stage works entirely in full-res lamp-local pixels that
        /// arrive interpolated, so drawing into a smaller buffer reproduces
        /// the same picture at lower resolution rather than a differently
        /// shaped one. The buffer is half float (RGBA8 where the driver will
        /// not render to it) and the blit dithers at full resolution, so the
        /// dark tail stays as smooth as at 1.0 rather than banding into
        /// blocky contours.
        ///
        /// But this layer does NOT shade the whole viewport: its strips are
        /// bounded to what each lamp lights, so a scale that quarters them
        /// still pays a full viewport of blit fragments. Measured at
        /// 1280x720, that only wins once the strips exceed about 4/3 of the
        /// viewport - roughly six lamps at default settings, or fewer with a
        /// large @c SpotLight::bloomRadius. Below that it costs more than it
        /// saves, which is why the default is 1.0 and why this is a knob
        /// rather than a policy. See docs/design/spotlight-renderer-plan.md.
        ///
        /// Clamped to (0, 1] at draw time. Above 1.0 is refused rather than
        /// supersampled: the point of the knob is to shade FEWER fragments.
        ///
        /// **Held at 1.0 while any enabled lamp has @c SpotLight::clipped
        /// set.** The clip is a per-fragment mask, so a reduced buffer
        /// resolves its boundary at that buffer's texel pitch and the blit
        /// smears the result: the edge moves by up to a destination pixel,
        /// light leaks outside a @c KEEP_INSIDE area, and
        /// @c ClipArea::edgeSoftness stops meaning anything below one buffer
        /// texel. Correctness wins over a saving this layer only sees on a
        /// large rig anyway. The value is kept, not rewritten - drop the clip
        /// and it takes effect again - and the renderer logs both transitions
        /// so the override is never silent.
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
