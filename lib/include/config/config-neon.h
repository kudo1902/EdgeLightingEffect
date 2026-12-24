#ifndef _EDGE_LIGHTING_CONFIG_NEON_H_
#define _EDGE_LIGHTING_CONFIG_NEON_H_

// The neon layer: one NeonRectConfig per rect and the NeonConfig group that
// holds them. Include config/config.h, which includes this.

#include "config/config-types.h"
#include "config/color-transition.h"
#include <vector>

namespace EdgeLighting
{
    /// ONE neon rect: its geometry and everything that describes how its glow
    /// looks - the unit @c NeonRectConfig::rects holds, one or more of, back to front.
    ///
    /// The renderer composites three layers: a crisp **filament** (the bright
    /// line), a sharp coloured **halo** around it, and a wide soft background
    /// **bloom**. All three are summed in HDR and tone-mapped together.
    typedef struct NeonRectConfig
    {
        /// The id of the @ref Shape this rect is drawn on (its outline, its
        /// side, its switch). 0 means the first shape; an id no shape carries
        /// resolves to the first shape as well (@ref Config::ResolveShape). Two
        /// rects may name one shape.
        uint32_t shapeId = 0;

        /// Per-rect switch: a disabled rect is not drawn and holds no buffers,
        /// and does not count as "behind" for @c OpaqueMode::ALL. Default on.
        /// The LAYER's switch is @c NeonConfig::enable.
        bool enable = true;

        /// Number of perimeter gather samples per fragment. Capped at
        /// @c NEON_MAX_LOOP_SAMPLES - the UBO and the shader's array are both
        /// sized by it - and clamped to >= 1 at upload time. Lower is faster
        /// and makes the halo grainier, since the gap between lit samples
        /// grows.
        int numSamples = NEON_MAX_LOOP_SAMPLES;

        /// Width in texels of the baked colour-ring LUT. Floored at 4 and not
        /// capped above; a power of two is not required (the demos offer 32-256).
        /// 256 resolves any gradient the eye can; a smaller ring bakes faster
        /// and costs less texture memory. A change to this SNAPS rather than
        /// cross-fading - two rings of different length cannot be blended
        /// element-wise (see @ref GradientRingLUT).
        int gradientLutSize = 256;

        // --- Compositing ---

        /// Where (if anywhere) an opaque background fill is drawn behind the
        /// neon emission. NONE keeps the effect purely additive over whatever
        /// was previously in the framebuffer; the other modes rasterise a
        /// coloured shape defined by @c opaqueInsideCutoff /
        /// @c opaqueOutsideCutoff (see the @c OpaqueMode enum for exact
        /// geometry). The neon glow composites on top of the fill inside the
        /// band.
        OpaqueMode opaqueMode = OpaqueMode::NONE;

        /// Fill colour for the opaque-mode background pass. Applied whenever
        /// @c opaqueMode != NONE. Linear RGBA in [0,1]; only @c .rgb is used
        /// today - the @c .a channel is reserved for a later premultiplied
        /// partial-fill pass and is applied by neither the renderer nor the
        /// shader yet. Default is black.
        glm::vec4 opaqueColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);

        /// Inside cutoff of the opaque FILL (rect interior side). See
        /// @ref Cutoff for the fields. Caps @c OpaqueMode::INSIDE / @c BOTH
        /// fills: solid down to @c d = -size, then fading over the next
        /// @c softness px toward the centre, gone at @c d = -(size + softness).
        /// The ramp is floored to 1 px so a 0 cannot stair-step.
        /// @c enable = false leaves the interior uncapped: an INSIDE fill then
        /// covers the whole rect.
        ///
        /// Independent of the glow's @c insideCutoff: the fill can be bounded
        /// where the glow is not, and the reverse, and each of its two sides
        /// feathers at its own rate. Neither field touches the glow.
        ///
        /// Default off, like the glow's pair - so under @c OpaqueMode::BOTH
        /// with both left off, the fill covers the whole viewport.
        Cutoff opaqueInsideCutoff = {false, 0.0f, 0.0f};

        /// Outside cutoff of the opaque FILL (rect exterior side). Mirror of
        /// @c opaqueInsideCutoff: caps @c OpaqueMode::OUTSIDE / @c BOTH fills -
        /// solid out to @c d = +size, gone at @c d = +(size + softness).
        /// @c enable = false lets an OUTSIDE fill run to the viewport edge.
        Cutoff opaqueOutsideCutoff = {false, 0.0f, 0.0f};

        // --- Filament (the bright line itself) ---

        /// Width of the bright filament line in pixels.
        /// Sets the line *width*; peak brightness stays constant regardless of value.
        float lineWidth = 4.0f;

        /// Filament brightness falloff shape from the axis outward. The shader
        /// uses a generalized Gaussian `exp(-ln(2) * (ad/sigma)^N)` where
        /// N = 2 * filamentFalloff and sigma = half-brightness radius. Peak
        /// brightness on the axis (ad = 0) is always exactly 1.0; this value
        /// controls how the sides fall off:
        ///   0.5 = Laplace-like (N=1) - heavier tails, very smooth peak
        ///   1.0 = pure Gaussian (N=2) - clean smooth falloff (default)
        ///   2.0 = platykurtic (N=4) - flatter top, sharper shoulder
        ///   >3  = near-rectangular (N>=6) - plateau IS the line, edges crisp
        /// The Gaussian has no power-law tail, so the filament reads as a
        /// cleaner thin line even at wider lineWidth values. Lower values
        /// give a smoother, softer roll-off; higher values sharpen the edge.
        float filamentFalloff = 1.0f;

        // --- Glow ---

        /// Master brightness multiplier applied to the arc emission
        /// (filament + halo + bloom). Multiplies the whole effect uniformly -
        /// use per-arc @c Arc::intensity to fade an individual slice while
        /// others stay lit. Segments deliberately bypass this multiplier so
        /// a segment can shine on a dark arc.
        float intensity = 1.0f;
        /// Halo reach in pixels - how far the coloured glow spreads from the line.
        /// Also sets the wider background bloom (6x this) and how far the glow
        /// reaches in all (the draw quad's margin). Not the colour blend: that
        /// kernel scales with the perimeter (COLOR_BLEND_PERIM_FRAC).
        float glowRadius = 5.0f;
        /// Strength of the wide soft background spill layered on top of the halo.
        /// 0 = halo only, ~0.3 = subtle ambient bleed, 1.0+ = strong wash.
        float bloomStrength = 0.30f;
        /// Inside cutoff of the GLOW (rect interior side). See @ref Cutoff for
        /// the fields. The emission is untouched down to
        /// @c d = -insideCutoff.size, fades to zero over the next
        /// @c insideCutoff.softness px, and is culled past that.
        /// @c insideCutoff.enable = false leaves the interior uncapped. Does
        /// NOT shape the opaque fill - that is @c opaqueInsideCutoff.
        Cutoff insideCutoff = {false, 0.0f, 0.0f};

        /// Outside cutoff of the GLOW (rect exterior side). Mirror of
        /// @c insideCutoff. Also sizes the neon draw quad so far-exterior
        /// pixels are rasteriser-culled. @c outsideCutoff.enable = false leaves
        /// the exterior uncapped (natural halo / bloom decay bounds the
        /// emission instead). Does NOT shape the opaque fill - that is
        /// @c opaqueOutsideCutoff.
        Cutoff outsideCutoff = {false, 0.0f, 0.0f};

        // --- Color ---
        /// Blend space for interpolating between colour stops.
        BlendSpace blendSpace = BlendSpace::RGB;
        /// Colour stops around the perimeter
        /// (1 stop = solid, 2 = gradient, 3+ = multi-stop circular).
        std::vector<ColorStop> colorStops = {
            {0.00f, glm::vec4(1.0f, 0.0f, 0.0f, 1.0f)},
            {0.25f, glm::vec4(0.0f, 1.0f, 0.0f, 1.0f)},
            {0.50f, glm::vec4(0.0f, 0.0f, 1.0f, 1.0f)},
            {0.75f, glm::vec4(1.0f, 1.0f, 0.0f, 1.0f)},
        };

        // --- Animation ---

        /// Hue rotation rate in revolutions per second around the perimeter. 0 = static.
        float hueRotationRate = 0.5f;

        // --- Travelling segments (spatial brightness bumps) ---
        //
        // Zero or more Gaussian-shaped brightness peaks ride on top of the base
        // neon line. Each entry has its own position / length / boost. The
        // shader sums the per-entry bell weights, so peaks can overlap.
        // Empty vector (default) means "no boost anywhere" - the feature costs
        // one skip in the gather loop and is otherwise free.
        //
        // Drive an entry's `position` over time with @ref MakeSegmentTravel or
        // @ref MakeSegmentBounce (by the entry's id) for a moving spot; keep
        // another entry static for a fixed hotspot, etc.

        /// The segment boosts, each addressed by its stable @c SegmentBoost::id
        /// (animations bind by the id; the index is only
        /// a position and moves when an earlier segment is erased). At most
        /// @c MAX_SEGMENT_BOOSTS reach the shader. Drive an entry's position
        /// with @ref MakeSegmentTravel / @ref MakeSegmentBounce, which take the
        /// id of the segment they own: two animations on two ids never clobber
        /// each other.
        std::vector<SegmentBoost> segmentBoosts;

        // --- Arc gating (which slices of the perimeter are "on") ---
        //
        // Each @ref Arc in @c arcs is a slice of the perimeter that
        // emits: it starts at @c Arc::start and extends @c length of the
        // perimeter forwards (wrapping over 0/1 if needed). Overlapping arcs
        // resolve winner-take-all in the shader - the arc with the largest
        // effective mask (arcMask * intensity) at a sample owns its colour
        // and intensity there.
        //
        //   arcs = { {0, 1, 1} }         → full perimeter lit (default)
        //   arcs = { {0, 0.5, 1} }       → first half lit
        //   arcs = { {0.8, 0.4, 1} }     → wraps: lit from 0.8 to 0.2
        //   arcs = { {0, 0.3, 1},
        //            {0.5, 0.3, 0.5} }   → two independent slices, second dimmer
        //
        // The @ref MakeOutlineTracer / @ref MakeArcWipe animations drive the arc with
        // id 1 (the default arc's) unless given another id.
        static constexpr int MAX_ARCS_CAP = MAX_ARCS;
        std::vector<Arc> arcs = {DefaultArc()};

        // --- Colour transition ---

        /// Seconds to cross-fade the baked gradient when the colour stops (or
        /// blend space) change. 0 = instant snap (the old behaviour). Because
        /// the fade blends the whole 256-texel LUT rather than pairing stops,
        /// it works even when the two stop sets differ in count or position.
        /// The fade runs on the effect's CLOCK: a fade in flight freezes when
        /// the clock pauses, and a colour edit made while it is paused snaps.
        float colorTransitionDuration = 0.3f;

        /// The cross-fade in flight toward @c colorStops, DERIVED: stamped into the
        /// ACTIVE config by EdgeLightingEffect and evaluated at the clock time, so a
        /// paused clock freezes it. Outside the field table (nothing for a host to
        /// set; SetConfig strips it) and compared by hand in operator==.
        ColorTransition colorTransition;

        /// Derived from the field table (config/config-fields.h), defined in config-equality.cpp.
        bool operator==(const NeonRectConfig &o) const;
        bool operator!=(const NeonRectConfig &o) const { return !(*this == o); }
    } NeonRectConfig;

    /// The most neon rects one effect draws (@c NeonConfig::rects past it are
    /// ignored, logged). A library limit no shader reads; cost grows about
    /// linearly with the count. Only the backmost four drawing rects add their
    /// glows; each later one composites over them.
    constexpr int MAX_NEON_RECTS = 16;

    /// The neon LAYER: its switch, the resolution scale every rect shares, and
    /// the rects in z-order (index 0 backmost). Overlapping glows ADD before one
    /// tone map for the backmost four drawing rects (in half float); later rects
    /// composite over them. An EMPTY @c rects is legal and draws no neon (D10):
    /// everything reading the group is safe on it, and the layers that follow a
    /// shape are unaffected.
    typedef struct NeonConfig
    {
        /// The layer's switch: enable or disable the neon renderer. The glow is
        /// drawn while this is on AND some rect is enabled
        /// (@c Config::IsAnyNeonEnabled).
        bool enable = false;

        // --- Resolution and cost knob ---

        /// The fraction of the viewport the glow is shaded at, clamped to (0, 1] at
        /// draw time; default 0.5 (I57). The gather runs at its own coarser scale;
        /// the shaded buffer is bilinear-blitted back everywhere but a thin ring
        /// round the edge, re-shaded at FULL resolution, so the filament, the cut and
        /// the cutoffs are full resolution at any value.
        ///
        /// Quality: within 2/255 of 1.0 down to 0.125 on the scenes of
        /// docs/pages/neon-resolution-scale-comparison.html, except a small rect; the
        /// error grows as the rect shrinks (a 20 x 17 rect reads 18 / 53 / 93 at
        /// 0.5 / 0.25 / 0.125).
        ///
        /// Cost: only the shading pass scales with it - not the gather, the coverage
        /// table, the ring or the blit - so it pays on frames whose config animates,
        /// barely on still or hue frames, and little below ~0.35.
        ///
        /// Memory: the reduced buffer covers the whole viewport at this scale
        /// (RGBA16F, RGBA8 fallback; it is the neon's shared buffer), plus the
        /// gather and coverage tables. Released when the layer is disabled.
        ///
        /// The LAYER's, shared by every rect: their buffers are windows of one grid.
        float resolutionScale = 0.5f;


        /// The rects, back to front. See the type's comment for the empty case.
        std::vector<NeonRectConfig> rects = std::vector<NeonRectConfig>(1);

        /// Derived from the field table (config/config-fields.h), defined in config-equality.cpp.
        bool operator==(const NeonConfig &o) const;
        bool operator!=(const NeonConfig &o) const { return !(*this == o); }
    } NeonConfig;

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_CONFIG_NEON_H_
