#ifndef _NEON_GEOMETRY_H_
#define _NEON_GEOMETRY_H_

// The neon's pure CPU helpers, lifted out of neon-instance.cpp: bounds,
// extents, reach / margin / skip derivations, regions, windows, UV maps,
// annulus helpers, eligibility predicates and the uniform blocks' CPU mirrors.
// No GL calls, so they can be tested without a context.

#include "renderer/neon-instance.h"
#include "renderer/neon-tuning.h"
#include "util/geometry-utils.h"
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace EdgeLighting
{
    namespace NeonGeometry
    {
        // The value types the header declares for NeonRenderer's members
        // (neon-instance.h, NeonDetail), named here unqualified so the helpers
        // below spell them the same way as the member definitions.
        using NeonDetail::Annulus;
        using NeonDetail::BufferRegion;
        using NeonDetail::RingFieldLayout;
        using NeonDetail::ReducedLayout;
        using NeonDetail::GlowCoverLayout;
        using NeonDetail::UVMap;

        /// The size a disabled cutoff is handed to the shaders as, px. Disabled
        /// cutoffs collapse to this huge sentinel so the shader's smoothstep /
        /// discard math naturally no-ops on realistic geometry; only the CPU
        /// knows this number, shaders see it as a plain uniform.
        inline constexpr float CUTOFF_DISABLED_SIZE = 1.0e6f;

        /// Pixel distance the shaders should treat as a cutoff's boundary -
        /// @c Cutoff::size, where its fade STARTS - as uInsideCutoff /
        /// uOutsideCutoff, for the glow and the fill alike. The shaders place
        /// the fade from there themselves (see inMid / outMid in neon.frag and
        /// black-rect.frag): solid up to @c size, gone by @c size + @c softness.
        /// @return @c c.size, or @ref CUTOFF_DISABLED_SIZE when @p c is disabled.
        inline float GetCutoffSize(const Cutoff &c)
        {
            return c.enable ? c.size : CUTOFF_DISABLED_SIZE;
        }

        /// Pixel distance where a cutoff's fade ENDS and the layer is gone,
        /// for a shader that floors the fade's width at @p floorPx. Every CPU
        /// bound derived from a cutoff - the glow quad's outer cap and inner
        /// hole, the fill ring - asks this, so the geometry follows the rule
        /// the shaders use to place the fade and cannot drift from it.
        ///
        /// That rule, mirrored: the fade's midpoint is @c size + softness/2,
        /// and the floored width is laid symmetrically about it. So the end is
        ///
        ///     size + softness/2 + max(softness, floorPx)/2
        ///
        /// which is exactly @c size + @c softness at or above the floor, and
        /// half a floor past the midpoint below it. A negative softness is
        /// treated as 0, as the shaders do. The same sentinel when disabled.
        ///
        /// @p floorPx is the caller's best statement of the shader's floor in
        /// the same units as @c size. It cannot always be exact - the direct
        /// paths floor at fwidth(d), 1 px on a straight edge and up to 1.41 on
        /// a diagonal, which only the GPU sees - so callers carry slack on top.
        inline float GetCutoffEnd(const Cutoff &c, float floorPx)
        {
            const float softness = std::max(c.softness, 0.0f);
            return c.enable ? c.size + 0.5f * softness + 0.5f * std::max(softness, floorPx)
                            : CUTOFF_DISABLED_SIZE;
        }

        /// Slack, in full-res px, on the bounds @ref NeonInstance::setupGeometry
        /// derives for the glow quad's inner hole and for its outer edge under
        /// GlowSide::INSIDE.
        ///
        /// These bounds say where the shader's own discards stop drawing, and
        /// they are computed from the same expressions - but from a nominal
        /// one-pixel `fwidth`, where the shader's is 1.0 to 1.41 depending on
        /// which way the boundary faces. Rounding outward by a few px is free:
        /// the extra fragments shade to coverage 0, which this pass's
        /// premultiplied blend leaves the destination untouched by. Rounding
        /// inward would clip the glow, so this errs outward on purpose, exactly
        /// as FILL_EDGE_SAFETY does in @ref NeonInstance::setupFillGeometry.
        ///
        /// NOT applied to the outside-cutoff cap, which keeps its own +1: that
        /// one feeds the shader's fadeStart floor through uQuadMargin, so its
        /// value is load-bearing beyond bounding the rasteriser.
        inline constexpr float GLOW_EDGE_SAFETY = 3.0f;

        /// Does this config's opaque fill cover EVERY pixel at coverage 1?
        ///
        /// The question the fill passes actually need answered is not "which
        /// OpaqueMode did the host pick" but "is the coverage uniformly 1",
        /// because that is what decides between a scissored glClear and a
        /// shaded draw. ALL says so by definition. BOTH says so too whenever
        /// NEITHER of the fill's cutoffs is enabled - and since both default to
        /// disabled (@ref NeonRectConfig::opaqueInsideCutoff / opaqueOutsideCutoff),
        /// that is the state a host lands in by simply selecting BOTH. The
        /// glow's own cutoffs play no part: they no longer shape the fill.
        ///
        /// Trace it: a disabled cutoff arrives as CUTOFF_DISABLED_SIZE, so in
        /// black-rect.frag dIn = d + 1e6 is hugely positive and dOut = d - 1e6
        /// hugely negative, both smoothsteps saturate, and coverage is exactly
        /// 1 at every fragment. @ref setupFillGeometry independently
        /// degenerates its ring to a solid +-1e6 quad in the same case (the
        /// hole collapses to zero extent). The two together were drawing the
        /// whole viewport through the shader to write what a clear writes -
        /// measured at ~0.4 ms per frame at 3840x2160, the exact cost the ALL
        /// clear path exists to avoid.
        ///
        /// Deliberately NOT normalised into the stored config: the config
        /// getters round-trip @c opaqueMode, so a host that sets BOTH must
        /// read BOTH back. This is a render-time question, asked at both the
        /// geometry build and the draw so the two cannot disagree.
        ///
        /// The partial cases stay on the shader path, and must: BOTH with one
        /// cutoff enabled is bounded on that side, OUTSIDE with its cutoff
        /// disabled covers the viewport MINUS the rect interior, and INSIDE
        /// with its cutoff disabled covers only the interior. None of those is
        /// a clear.
        inline bool FillsWholeViewport(const NeonRectConfig &neon)
        {
            return neon.opaqueMode == OpaqueMode::ALL ||
                   (neon.opaqueMode == OpaqueMode::BOTH &&
                    !neon.opaqueInsideCutoff.enable && !neon.opaqueOutsideCutoff.enable);
        }

        /// CPU-side mirror of neon.frag's std140 `SegmentBlock`: the int is
        /// padded to 16 bytes and each vec3 element to a vec4 stride.
        typedef struct SegmentBlockData
        {
            int32_t count;                          ///< uSegmentCount: how many entries the shaders read.
            float pad[3];                           ///< std140 padding of the int to 16 bytes.
            glm::vec4 segments[MAX_SEGMENT_BOOSTS]; ///< (position, 1 / sigma, boost, own stops) each.
        } SegmentBlockData;

        static_assert(sizeof(SegmentBlockData) == 16 + 16 * MAX_SEGMENT_BOOSTS,
                      "SegmentBlockData must match the shader's std140 layout");

        /// CPU-side mirror of neon.frag's std140 `LoopSamplesBlock`. std140
        /// pads each vec2 to a 16-byte stride, so we store as vec4 and the
        /// shader reads .xy. Sized by NEON_MAX_LOOP_SAMPLES (neon-tuning.h),
        /// which also sizes the shader's uLoopSamples array.
        typedef struct LoopSamplesBlockData
        {
            glm::vec4 samples[NEON_MAX_LOOP_SAMPLES];
        } LoopSamplesBlockData;

        static_assert(sizeof(LoopSamplesBlockData) == 16 * NEON_MAX_LOOP_SAMPLES,
                      "LoopSamplesBlockData must match the shader's std140 layout");

        /// CPU-side mirror of neon.frag's std140 `ArcBlock`. Same layout
        /// pattern as SegmentBlockData: int padded to 16 bytes, then a vec4
        /// per array element (start, length, intensity, flags) - the flags
        /// being PackArcFlags' bitmask: own colour stops, and whether another
        /// arc abuts the start or the end.
        typedef struct ArcBlockData
        {
            int32_t count;            ///< uArcCount: how many entries the shaders read.
            float pad[3];             ///< std140 padding of the int to 16 bytes.
            glm::vec4 arcs[MAX_ARCS]; ///< (start, length, intensity, flags) each; see PackArcBlock.
        } ArcBlockData;

        static_assert(sizeof(ArcBlockData) == 16 + 16 * MAX_ARCS,
                      "ArcBlockData must match the shader's std140 layout");

        /// Smallest resolution scale the passes will honour. Not a taste
        /// judgement about how blurry is too blurry - it keeps the scaled
        /// buffer at least a pixel in each axis and keeps the shader's
        /// `constant * uResolutionScale` conversions away from zero, where the
        /// feather and gate divisions would blow up.
        inline constexpr float MIN_RESOLUTION_SCALE = 1.0e-3f;

        /// Packs @c uArcs[].w for arc @p i: bit 0 = the arc has its own colour
        /// stops; bits 1-8 (value 2 * q) = how far another arc abuts its START,
        /// bits 9+ (value 512 * q) = how far another arc abuts its END, each
        /// quantised to q in 0..255 (255 = fully abutting, 0 = free).
        ///
        /// The abutment amount chooses each endpoint's feather direction in the
        /// shaders' @c arcCoverContinuous (0 = ramp inward, 1 = ramp outward,
        /// in between the ramp slides), and getting that per-endpoint is what
        /// lets two arcs tile the ring without a seam notch while a lone arc
        /// still lights nothing outside its own span. Both properties matter:
        /// see the long note in neon.frag, and in particular why a symmetric
        /// feather cannot satisfy both at @c cornerRadius 0.
        ///
        /// The amount is 1 where another arc covers the perimeter immediately
        /// beside the endpoint and falls linearly to 0 over the endpoint's
        /// feather width of open gap. A hard on/off flip made the tip of a
        /// growing arc jump by its whole feather (and light the dark gap
        /// between the two ramps at once) the frame two arcs touched.
        ///
        /// It is a pure function of the arc set, so it is resolved here, once
        /// per frame, rather than by an O(arcs^2) scan in every fragment.
        ///
        /// @p arcs is the list as packed - only the first @p count entries are
        /// visible to the shader, so only they can abut. @p perimeter is the
        /// outline's length in px, to turn the feather widths into fractions.
        inline float PackArcFlags(const std::vector<Arc> &arcs, int i, int count, float perimeter)
        {
            // Perimeter-fraction slop. Endpoints that are meant to coincide are
            // usually authored as exact values or driven by an animation, so
            // this only has to absorb float round-trip error.
            constexpr float EPS = 1e-5f;
            const float tailReach = std::max(static_cast<float>(TAIL_FEATHER_PX) / std::max(perimeter, 1e-3f), EPS);
            const float headReach = std::max(static_cast<float>(HEAD_FEATHER_PX) / std::max(perimeter, 1e-3f), EPS);
            const Arc &a = arcs[i];
            float flags = a.colorStops.empty() ? 0.0f : 1.0f;

            float end = a.start + a.length;
            float tailAmount = 0.0f;
            float headAmount = 0.0f;
            for (int b = 0; b < count; ++b)
            {
                if (b == i)
                {
                    continue;
                }
                const Arc &o = arcs[b];
                // A dark arc is skipped by the shader's coverage loop, so it
                // cannot take over a neighbour's endpoint either.
                if (o.length <= 0.0f || o.intensity <= 0.0f)
                {
                    continue;
                }
                // Where a.start falls within o, measured forward from o.start.
                float rTail = a.start - o.start;
                rTail -= std::floor(rTail);
                // Covers strictly BEFORE a.start: rTail must be past o's start
                // (rTail > 0 excludes two arcs that merely share a start point)
                // and no further than its end.
                if (rTail > EPS && rTail <= o.length + EPS)
                {
                    tailAmount = 1.0f;
                }
                else
                {
                    // Open gap from o's end forward to a.start.
                    float gap = rTail - o.length;
                    gap -= std::floor(gap);
                    tailAmount = std::max(tailAmount, 1.0f - gap / tailReach);
                }
                // Where a's end falls within o. Covers strictly AFTER it when
                // the end lands inside o but not exactly on o's own end - an
                // arc finishing where this one finishes extends nothing.
                float rHead = end - o.start;
                rHead -= std::floor(rHead);
                // An end a float ulp short of o.start wraps to ~1; it is
                // meant to coincide with o.start, so take it as ~0.
                if (rHead > 1.0f - EPS)
                {
                    rHead -= 1.0f;
                }
                if (rHead < o.length - EPS)
                {
                    headAmount = 1.0f;
                }
                else
                {
                    // Open gap from a's end forward to o.start.
                    headAmount = std::max(headAmount, 1.0f - (1.0f - rHead) / headReach);
                }
            }
            const float qTail = std::round(std::min(std::max(tailAmount, 0.0f), 1.0f) * 255.0f);
            const float qHead = std::round(std::min(std::max(headAmount, 0.0f), 1.0f) * 255.0f);
            flags += 2.0f * qTail + 512.0f * qHead;
            return flags;
        }

        /// The std140 SegmentBlock for @p segments (a rect's
        /// segmentBoosts), as neon.frag, neon-emission.frag and neon-glow-cover.frag
        /// read it: vec4(position, invSigma, boost, hasStops), capped at the
        /// block's size. One packer for the upload and for the glow coverage
        /// table's dirty pieces, so the two cannot describe different blocks.
        inline SegmentBlockData PackSegmentBlock(const std::vector<SegmentBoost> &segments)
        {
            SegmentBlockData block = {};
            const int count = std::min(static_cast<int>(segments.size()), int(MAX_SEGMENT_BOOSTS));
            block.count = count;
            for (int i = 0; i < count; ++i)
            {
                const SegmentBoost &seg = segments[i];
                const float invSigma = 1.0f / std::max(seg.length * 0.5f, 1e-3f);
                // .w = hasOwnStops flag; the shader reads its colour from row
                // `i` of the segment LUT atlas when set, else falls back to the
                // base gradient at that sample.
                const float hasStops = seg.colorStops.empty() ? 0.0f : 1.0f;
                block.segments[i] = glm::vec4(seg.position, invSigma, seg.boost, hasStops);
            }
            return block;
        }

        /// The std140 ArcBlock for @p arcs: vec4(start, length, intensity,
        /// flags) - .w the PackArcFlags bitmask, not just hasStops - capped at
        /// the block's size. Shared for the reason PackSegmentBlock is.
        inline ArcBlockData PackArcBlock(const std::vector<Arc> &arcs, float perimeter)
        {
            ArcBlockData block = {};
            const int count = std::min(static_cast<int>(arcs.size()), int(MAX_ARCS));
            block.count = count;
            for (int i = 0; i < count; ++i)
            {
                const Arc &arc = arcs[i];
                block.arcs[i] = glm::vec4(arc.start, arc.length, arc.intensity, PackArcFlags(arcs, i, count, perimeter));
            }
            return block;
        }

        /// @c NeonConfig::resolutionScale, clamped to the range the passes can
        /// actually honour. Read through this everywhere rather than off the
        /// config: a zero or negative scale would give a zero-size buffer and a
        /// division by zero in the shader's constant conversions.
        ///
        /// Above 1.0 is refused rather than supersampled: the whole point of
        /// the knob is to draw FEWER fragments, and honouring 2.0 would quietly
        /// allocate a buffer four times the viewport.
        inline float GetClampedResolutionScale(const InstanceConfig &config)
        {
            return std::clamp(config.neon.resolutionScale, MIN_RESOLUTION_SCALE, 1.0f);
        }

        /// @c NeonRectConfig::numSamples clamped to [1, NEON_MAX_LOOP_SAMPLES] -
        /// the UBO and the shader array are sized by that ceiling, and a count
        /// of zero would leave the gather with nothing to normalise by.
        ///
        /// The emission pre-pass and the gather MUST be handed the same value,
        /// which is the reason this is one function and not two clamps at the
        /// two call sites: texel i in the table has to be sample i in the loop.
        inline int GetClampedNumSamples(const InstanceConfig &config)
        {
            return std::clamp(config.neon.numSamples, 1, int(NEON_MAX_LOOP_SAMPLES));
        }

        /// Floor, in FULL-RES px, under every glow cutoff ramp's width. Mirrors
        /// neon.frag's softFloor, which is what actually decides how far past a
        /// cutoff the feather runs and therefore how much quad the shader needs.
        /// Shared by the glow quad's outer cap (@ref GetGlowMargin) and its
        /// inner hole. Leave it out and the quad edge lands inside the feather,
        /// which is exactly the rectangular seam the +1 safety exists to prevent.
        ///
        /// ONE DESTINATION PIXEL ON BOTH PATHS. Below scale 1.0 the blit draws
        /// the cutoff masks at destination resolution and neon.frag only places
        /// its discards to agree with it, so the floor is a destination pixel
        /// there too. (It was CUTOFF_SOFT_FLOOR_PX / scale while the masks were
        /// drawn into the buffer.)
        ///
        /// Nominal, because the shader's is `sideAA` - fwidth(d), so it runs
        /// 1.0 to 1.41 depending on which way the boundary faces and cannot be
        /// known here. Under-stating it by the diagonal factor is absorbed by
        /// the safety margins: the fade can end up to ~0.2 px past what
        /// GetCutoffEnd reports on a diagonal, well inside the outer cap's
        /// 1 px and GLOW_EDGE_SAFETY's 3. Conservative in the direction that
        /// keeps the quad covering the band.
        inline constexpr float CUTOFF_FLOOR_PX = 1.0f;

        /// How far past the END of a cutoff's ramp neon.frag still draws, in
        /// FULL-RES px. Mirrors its `cutGuard`: for pass 1b, whose masks the
        /// blit applies (@p blitOwnsCut), the guard band the blit rebuilds the
        /// boundary from - stated in BUFFER px, so it divides back out - and
        /// nothing for the edge ring, which culls where its own masks end. The
        /// outer cap and the inner hole below both carry it; leave it off
        /// either and the quad clips the texels the blit needs.
        inline float GetCutoffGuardPx(float scale, bool blitOwnsCut)
        {
            return blitOwnsCut ? (static_cast<float>(BLIT_CUTOFF_GUARD_PX) / scale) : 0.0f;
        }

        /// The filament's half-width @c sigma and the distance @c reach where
        /// it is gone, in the px space of @p scale - buffer px below 1.0, the
        /// full-res values at 1.0 - exactly as neon.frag computes them there.
        typedef struct FilamentExtent
        {
            float sigma; ///< Half-brightness radius, floored as neon.frag floors it.
            float reach; ///< sigma times the falloff's reach in sigmas.
        } FilamentExtent;

        /// @ref FilamentExtent for @p config at @p scale. The glow quad needs
        /// it to clear the filament (@ref GetGlowMargin), and the edge ring
        /// sizes itself from the full-res one (@ref NeonInstance::setupRingGeometry).
        /// One function so the two cannot drift from each other or from
        /// neon.frag, whose sigma / reachSigmas this mirrors.
        inline FilamentExtent GetFilamentExtent(const InstanceConfig &config, float scale)
        {
            // The filament is sized by lineWidth, not glowRadius, so the quad must
            // clear it as well as the glow. Without it, glowRadius = 0 ("filament only")
            // produced a zero margin: the quad landed exactly on the rect and clipped
            // every exterior fragment, so the outside half of the filament
            // disappeared while the inside half stayed. Mirrors the shader's `sigma`.
            // Reach in sigmas depends on the falloff exponent, not a constant - a
            // soft filament's tail runs for hundreds of sigmas. Same expression as
            // the shaders' reachSigmas; see neon-tuning.h.
            const float filN = 2.0f * std::max(config.neon.filamentFalloff, 1e-3f);
            // The exponent is capped as the shader caps it (FILAMENT_EXP_MAX, see
            // neon-tuning.h): exact, and finite at the falloff's floor.
            const float filExp = std::min(1.0f / filN, float(FILAMENT_EXP_MAX));
            const float filSigmas = std::clamp(
                std::pow(std::log2(float(FILAMENT_GAIN) / float(FILAMENT_CUTOFF)), filExp),
                float(FILAMENT_REACH_MIN_SIGMAS), float(FILAMENT_REACH_MAX_SIGMAS));
            // FILAMENT_MIN_HALF_WIDTH is a full-res constant, so the stated half
            // width is taken in full-res px and scaled once - the same conversion
            // the shader does with uResolutionScale.
            //
            // The SAMPLING floor is then applied in BUFFER px, after the scale,
            // exactly as the shader's sigma does it: it is a property of the
            // buffer, not of the width the caller asked for. Scale it here too and
            // the quad is sized for a thinner filament than the shader draws,
            // which clips the outside half of a thin line at a reduced scale -
            // the same failure the lineWidth floor itself exists to prevent.
            //
            // It is not a fixed half width: what survives the blit depends on the
            // profile's SHAPE as well as its width, so the floor is stated as "the
            // profile must still be at FILAMENT_NYQUIST_MIN_SHARE of its peak
            // FILAMENT_NYQUIST_SAMPLE_PX out" and inverted for sigma. Mirrors
            // neon.frag exactly, gate included - at scale 1.0 the reduced buffer is
            // full size, the blit copies it 1:1, and the filament must not widen;
            // nor the ring's, which shades at 1.0 too. Change one and
            // the quad stops matching what the shader draws. See neon-tuning.h.
            const float filamentNyquist =
                (scale < 1.0f) ? (static_cast<float>(FILAMENT_NYQUIST_SAMPLE_PX) /
                                  std::pow(std::log2(1.0f / static_cast<float>(FILAMENT_NYQUIST_MIN_SHARE)),
                                           filExp))
                               : 0.0f;
            // The shader's sigma, term for term: max(max(halfWidth, max(minHalf,
            // 1e-3)), nyquist). The 1e-3 floor matters below scale 0.002, where
            // minHalf falls under it and a quad without it is half as wide as
            // the line the shader draws (V40).
            const float halfWidth = config.neon.lineWidth * 0.5f * scale;
            const float minHalf = static_cast<float>(FILAMENT_MIN_HALF_WIDTH) * scale;
            const float filamentSigma = std::max(std::max(halfWidth, std::max(minHalf, 1e-3f)), filamentNyquist);
            return {filamentSigma, filamentSigma * filSigmas};
        }

        /// The edge ring's half-width R, in FULL-RES px, at the scale @p scale
        /// is drawn at: how far either side of the rect edge the ring
        /// re-shades at full resolution.
        ///
        /// It has to cover the filament at BOTH resolutions: the real one the
        /// ring draws, and the one pass 1 drew into the reduced buffer, which is
        /// floored to what that buffer can sample and so reaches further
        /// whenever the line is thin - a 1 px line at scale 0.25 reaches 1 px at
        /// full res but 5.7 px as pass 1 drew it, and a ring sized for the
        /// first left the second showing just outside it. Each reach is where
        /// that filament has fallen to FILAMENT_CUTOFF of its gain, about 2/255
        /// after the grade, so the reach itself is the right width and nothing
        /// is capped. RING_GUARD_TEXELS then adds the reduced buffer's bilinear
        /// footprint. See neon-tuning.h for the calibration.
        ///
        /// Asked by @ref NeonInstance::setupRingGeometry to build the ring (and,
        /// through it, the gather pass's quad, which covers the ring).
        inline float GetRingWidth(const InstanceConfig &config, float scale)
        {
            const float fullReach = GetFilamentExtent(config, 1.0f).reach;
            const float reducedReach = GetFilamentExtent(config, scale).reach / scale; // buffer px -> full-res
            return std::max(fullReach, reducedReach) + static_cast<float>(RING_GUARD_TEXELS) / scale;
        }

        /// The glow's own reach, in the px space of @p scale: @ref GetGlowMargin
        /// before its outside-cutoff cap, and the value neon.frag recomputes as
        /// `reach` to place its pedestals. Past it the filament and every
        /// straight's bloom are exactly 0 by construction; the halo and the
        /// corner arcs' bloom are not quite - see @ref GetGlowInnerReach.
        inline float GetGlowReach(const InstanceConfig &config, float scale)
        {
            const float glowReach = config.neon.glowRadius * scale * float(GLOW_REACH_RADIUS_FACTOR) *
                                    (1.0f + config.neon.bloomStrength * config.neon.intensity);
            return std::max(glowReach, GetFilamentExtent(config, scale).reach);
        }

        /// How far past the rect edge the glow quad reaches, in the px space
        /// of @p scale: the margin @ref NeonInstance::setupGeometry builds the
        /// quad with and hands neon.frag as uQuadMargin. At @p scale 1.0 and
        /// without the blit's guard (@p blitOwnsCut false) it is the margin the
        /// edge ring fades against.
        ///
        /// Size the quad to cover the lit region: rect + glowReach, so geometry
        /// bounds the far region instead of a per-fragment discard
        /// (tiler-friendly). Factors come from the shared neon-tuning.h.
        ///
        /// glowRadius ONLY - deliberately not the old
        /// max(glowRadius * RADIUS, sampleSpacing * SPACING). sampleSpacing is
        /// perimeter / NEON_MAX_LOOP_SAMPLES, so the spacing term won on any
        /// reasonably large rect at default glowRadius and made the quad - and
        /// with it the distance the bloom got truncated at, and the brightness
        /// it still had there - track the rect size: the fade began at 250 px on
        /// a 200x150 rect and 1542 px on a 1920x1080 one. The bloom's reach is a
        /// function of glowRadius and nothing else, so that is all that sizes the
        /// quad now. It also caps the worst case: the old spacing term asked for
        /// a ~5800x4900 px quad on a 1920x1080 rect.
        ///
        /// The wide bloom (1/D tail) stays visible further out as bloomStrength /
        /// intensity rise, so grow the quad with them. The shader reproduces this
        /// exact expression to place its bloom pedestal, which is what lets the
        /// margin stay this tight without the truncation showing - keep the two
        /// in step.
        inline float GetGlowMargin(const InstanceConfig &config, float scale, bool blitOwnsCut)
        {
            float margin = GetGlowReach(config, scale);

            // Hard cap: when the outside cutoff is enabled the shader discards
            // emission past size + softness (the feather starts at size - see
            // GetCutoffEnd), so there's no point rasterising further. Disabled
            // outside cutoff leaves the natural glowRadius / bloom-driven margin
            // untouched. Add a 1 px safety so the shader's own softmask fades to
            // zero *before* the quad edge and no rectangular seam leaks through.
            //
            // The WHOLE expression is built in full-res px and scaled once, so the
            // safety margin is 1 FULL-RES px at every resolution scale. Adding the
            // +1 after the scale instead makes it 1 buffer px - 2 full-res px at
            // scale 0.5 - which pushes the quad edge out and with it the ramp the
            // shader fits between the cutoff boundary and uQuadMargin. Same units
            // on both sides is also what makes the shader's fadeStart floor engage
            // at the same cutoff size regardless of scale.
            //
            // Skipped under GlowSide::INSIDE, where neon.frag neutralises this
            // cutoff as subsumed by the cut - see the band-distance block there. A
            // cap derived from a mask the shader no longer applies would bound the
            // quad to a region the shader still lights, and on the scaled path the
            // region it would eat is the one-sided cut's guard band
            // (BLIT_SIDE_GUARD_PX), which the blit rebuilds that cut from. A small
            // enough cutoff lands inside it.
            if (config.neon.outsideCutoff.enable && config.neon.glowSide != GlowSide::INSIDE)
            {
                // Where neon.frag's outside fade ends, plus pass 1b's guard band
                // (none for the ring), plus the 1 px safety. The capped margin becomes
                // uQuadMargin, and neon.frag's fadeStart floor needs its cutEdge -
                // that same end, guard included - to sit strictly inside it; the +1
                // is what guarantees that. Drop it and the quad fade starts at
                // 0.8 * margin, inside the band.
                const float cutoffCap =
                    (GetCutoffEnd(config.neon.outsideCutoff, CUTOFF_FLOOR_PX) + GetCutoffGuardPx(scale, blitOwnsCut) +
                     1.0f) *
                    scale;
                margin = std::min(margin, cutoffCap);
            }
            return margin;
        }

        /// An upper bound, per colour channel, on what neon.frag multiplies its
        /// summed halo and bloom by - emitGlow plus the per-piece corrections
        /// in glowFix, which together come to each piece's own coverage times
        /// that piece's term. Both hues are unit magnitude (at most 1 in every
        /// channel), an arc's coverage is at most the brightest arc's
        /// intensity A and a segment's at most the summed boosts S, so the
        /// multiplier is at most
        ///
        ///     intensity * A + S * max(A, min(S, 1))
        ///
        /// the second term being segmentGlow at those two maxima. Takes the
        /// arcs as the shader is handed them (the first MAX_ARCS) and the segments
        /// likewise (the first MAX_SEGMENT_BOOSTS). A dark arc or a negative boost can only
        /// lower what the shader computes, so counting one high is safe.
        inline float GetGlowEmissionBound(const InstanceConfig &config, const std::vector<SegmentBoost> &segments)
        {
            float arcPeak = 0.0f;
            const size_t arcCount = std::min(config.neon.arcs.size(), static_cast<size_t>(MAX_ARCS));
            for (size_t i = 0; i < arcCount; ++i)
            {
                arcPeak = std::max(arcPeak, config.neon.arcs[i].intensity);
            }
            float boostSum = 0.0f;
            // Only the first MAX_SEGMENT_BOOSTS reach the shader (PackSegmentBlock
            // caps the same way), so a longer list must not widen the bound.
            const size_t segmentCount = std::min(segments.size(), static_cast<size_t>(MAX_SEGMENT_BOOSTS));
            for (size_t i = 0; i < segmentCount; ++i)
            {
                boostSum += std::max(segments[i].boost, 0.0f);
            }
            return std::max(config.neon.intensity, 0.0f) * arcPeak +
                   boostSum * std::max(arcPeak, std::min(boostSum, 1.0f));
        }

        /// The linear value under which neon.frag's grade writes less than half
        /// an 8-bit level - so an RGBA8 target stores 0, and a blend leaves the
        /// destination exactly as it was. The inverse of
        /// `(x / (x + TONE_MAP_SHOULDER))^GAMMA_EXPONENT` at 0.5 / 255, about
        /// 3.9e-4. The shader's alpha is its brightest channel, so it rounds to
        /// 0 with them.
        inline float GetGlowInvisibleLevel()
        {
            const float q = std::pow(0.5f / 255.0f, 1.0f / static_cast<float>(GAMMA_EXPONENT));
            return static_cast<float>(TONE_MAP_SHOULDER) * q / (1.0f - q);
        }

        /// neon.frag's halo and bloom, reduced to what the CPU's bounds on them
        /// need: the two kernel widths, the corner radius, the arcs' shared
        /// pedestal, and the factor each summed term is scaled by on its way
        /// to the tone map - all in FULL-RES px, at the `reach` the pass at
        /// @p scale computes. ONE mirror for @ref GetGlowInnerReach and
        /// @ref GetCornerSkip, so a change to the shader's terms has one place
        /// to follow it.
        typedef struct GlowBoundTerms
        {
            float reach;       ///< neon.frag's `reach`, full-res px.
            float kh;          ///< Halo kernel width.
            float bw;          ///< Bloom kernel width.
            float r;           ///< Corner radius as the shader is handed it.
            float arcPedestal; ///< The corner arcs' shared bloom pedestal (0 at r = 0).
            float haloScale;   ///< Summed halo -> pre-tone-map light, at the brightest emission.
            float bloomScale;  ///< Summed bloom -> pre-tone-map light, likewise.
        } GlowBoundTerms;

        /// The terms of neon.frag's halo and bloom for @p config at @p scale, at
        /// the brightest @p emission the config can carry
        /// (GetGlowEmissionBound): the reach, both kernel widths and the
        /// corner radius in full-res px, the corner arcs' shared bloom
        /// pedestal, and the gains each sum leaves the shader with - the glow
        /// gate, the halo and bloom normalisations, the bloom's renormalisation
        /// against its pedestal and its strength. Mirrors the shader term for
        /// term: change one of those there and this has to follow, or the two
        /// bounds built on it (GetGlowInnerReach, GetCornerSkip) clip a tail.
        inline GlowBoundTerms GetGlowBoundTerms(const InstanceConfig &config, float scale, float emission)
        {
            const InstanceNeon &neon = config.neon;
            GlowBoundTerms t;
            t.reach = GetGlowReach(config, scale) / scale;
            t.kh = std::max(neon.glowRadius, static_cast<float>(EMISSION_MIN_WIDTH));
            t.bw = std::max(neon.glowRadius * static_cast<float>(BLOOM_REACH_TO_GLOW),
                            static_cast<float>(EMISSION_MIN_WIDTH));
            t.r = GeometryUtils::GetEffectiveCornerRadius(config.geometry);

            // The bloom's renormalisation and the arcs' shared pedestal, exactly
            // as neon.frag derives them from `reach`.
            const float pi = glm::pi<float>();
            const float bloomPeak = static_cast<float>(BLOOM_NORM_FACTOR) * pi;
            const float bloomPed = bloomPeak * t.bw / std::sqrt(t.reach * t.reach + t.bw * t.bw);
            const float bloomGain = bloomPeak / std::max(bloomPeak - bloomPed, 1e-6f);
            const float arcC = std::sqrt(t.reach * t.reach + t.bw * t.bw);
            const float arcLamPed = std::sqrt((t.reach + t.r) * t.r);
            t.arcPedestal = (t.r > 0.0f) ? t.r / arcLamPed * t.bw / arcC * 2.0f *
                                               std::atan(arcLamPed * glm::half_pi<float>() / (2.0f * arcC))
                                         : 0.0f;

            // glowGate, and the gains each sum is scaled by on its way out.
            const float gate = std::clamp(neon.glowRadius / static_cast<float>(GLOW_GATE_FADE_PX), 0.0f, 1.0f);
            t.haloScale = emission * gate * static_cast<float>(HALO_NORM_FACTOR * HALO_GAIN);
            t.bloomScale = emission * gate * static_cast<float>(BLOOM_NORM_FACTOR) * bloomGain *
                           std::max(neon.bloomStrength, 0.0f);
            return t;
        }

        /// An upper bound on the light ONE corner arc adds, pre tone map, at a
        /// fragment no point of whose development lies nearer than @p dist.
        /// The arc is weighted r / lam over a span lam * HALF_PI
        /// (arcTangentSegment), so lam cancels: its halo is at most
        /// pi r kh^2 / (2 c^3) and its bloom pi r bw / (2 c^2), c measured from
        /// @p dist, the bloom less the shared pedestal. 0 at r = 0.
        inline float GetCornerArcBound(const GlowBoundTerms &t, float dist)
        {
            if (t.r <= 0.0f)
            {
                return 0.0f;
            }
            const float pi = glm::pi<float>();
            const float ch2 = dist * dist + t.kh * t.kh;
            const float halo = pi * t.r * t.kh * t.kh / (2.0f * ch2 * std::sqrt(ch2));
            const float bloom = std::max(pi * t.r * t.bw / (2.0f * (dist * dist + t.bw * t.bw)) - t.arcPedestal, 0.0f);
            return t.haloScale * halo + t.bloomScale * bloom;
        }

        /// How deep inside the rect edge, in FULL-RES px, the glow can still
        /// write a non-zero pixel, for a glow whose emission is at most
        /// @p emission (@ref GetGlowEmissionBound): the interior counterpart
        /// of the quad's margin. CUTOFF_DISABLED_SIZE when that is the middle.
        ///
        /// WHY THE INTERIOR NEEDS THIS. With no inside cutoff, every fragment
        /// inside the rect used to run the full shader - the gather loop
        /// included - whatever the glow did there. On a screen-sized rect most
        /// of the frame is interior, and nearly all of it is further from the
        /// edge than the glow reaches: measured at 1920 x 1080, a 1840 x 1000
        /// rect at glowRadius 2 shaded the whole interior to write zeros, and
        /// an inside cutoff placed past where anything was lit - changing no
        /// pixel - took the frame from 6.0 ms to 2.8 ms (AMD Radeon Pro 5300M).
        /// neon-perf-review.md section 6 had set this aside because the
        /// demo's rect is smaller than twice the glow reach.
        ///
        /// WHY NOT SIMPLY `reach`. Past neon.frag's `reach` the filament and
        /// every straight's bloom are exact zeros (the pedestals; bloomSegment
        /// falls monotonically with distance from its line). Two terms are not:
        ///
        ///   - the halo, which has no pedestal. Its 1/a^2 tail is invisible at
        ///     `reach` at intensity 1, but not at intensity 3 with bloom 0,
        ///     where `reach` stops growing with the brightness: measured lit to
        ///     1.9x `reach` inside the rect, up to 2/255.
        ///   - the corner arcs' bloom. Their ONE shared pedestal is exact for a
        ///     fragment outside an arc and too small on its concave side, where
        ///     arcTangentSegment develops the arc at the fragment's own radius:
        ///     measured lit to 1.3x `reach` inside a circle, up to 6/255.
        ///
        /// The outside does not see either - the quad-edge fade takes every
        /// term to 0 at the margin. The inside has no such fade, and adding one
        /// would change pixels, so the hole is cut where the glow is ALREADY
        /// below half a level instead: the smallest depth D at or past `reach`
        /// at which an upper bound on both terms falls under
        /// @ref GetGlowInvisibleLevel. Every bound holds for any fragment at
        /// least D inside the edge, which is every fragment the hole can hold:
        ///
        ///   - each straight is no brighter than its whole line,
        ///     2 kh^2 / (a^2 + kh^2), and every line is at least D away; the
        ///     two facing each other sum highest where one is as near as it can
        ///     be, so the pair is at most the near one at D and the far one at
        ///     the rect's width (height) less D;
        ///   - each corner arc is weighted r / lam over a span lam * HALF_PI
        ///     (arcTangentSegment), so lam cancels and its halo is at most
        ///     pi r kh^2 / (2 c^3), its bloom pi r bw / (2 c^2), c measured from
        ///     the arc - at least D away - and the bloom less the shader's
        ///     shared pedestal.
        ///
        /// The bound is loose by design - all four arcs at D, two lines at D -
        /// and lands ~20% past `reach` at the defaults on a 1840 x 1000 rect
        /// (368 px against 312, with the last lit pixel at 311). Never tighter
        /// than `reach`, which keeps the exact zeros above exact. Lengths
        /// enter as ratios, so one full-res solve serves every resolution
        /// scale; @p scale only places `reach` (the filament's Nyquist floor
        /// widens it below 1.0).
        ///
        /// A function of the geometry, the glow's shape and @p emission, all of
        /// which rebuild the quad - the first two through geometryDirty, the
        /// third through mGlowEmission (see @ref NeonInstance::OnConfigChanged).
        inline float GetGlowInnerReach(const InstanceConfig &config, float scale, float emission)
        {
            const GlowBoundTerms terms = GetGlowBoundTerms(config, scale, emission);
            const float reach = terms.reach; // neon.frag's `reach`, full-res px
            const float width = config.geometry.width;
            const float height = config.geometry.height;
            const float halfMin = std::min(width, height) * 0.5f;
            // No interior past the reach - nothing to bound, and the far lines
            // below assume a depth no larger than this.
            if (reach >= halfMin)
            {
                return reach;
            }

            const float kh = terms.kh;
            auto bound = [&](float depth)
            {
                const float ch2 = depth * depth + kh * kh;
                const float farW = width - depth;
                const float farH = height - depth;
                const float halo =
                    2.0f * kh * kh * (2.0f / ch2 + 1.0f / (farW * farW + kh * kh) + 1.0f / (farH * farH + kh * kh));
                return terms.haloScale * halo + 4.0f * GetCornerArcBound(terms, depth);
            };

            // Each term falls with depth over [reach, halfMin] - the far lines
            // rise, but never faster than their near partners fall - so the
            // bound is monotone and a bisection finds the crossing.
            const float level = GetGlowInvisibleLevel();
            if (bound(reach) <= level)
            {
                return reach;
            }
            if (bound(halfMin) > level)
            {
                return CUTOFF_DISABLED_SIZE;
            }
            float lo = reach;
            float hi = halfMin;
            while (hi - lo > 0.25f)
            {
                const float mid = 0.5f * (lo + hi);
                if (bound(mid) <= level)
                {
                    hi = mid;
                }
                else
                {
                    lo = mid;
                }
            }
            return hi;
        }

        /// How far outside a corner arc's circle, in the px space of @p scale,
        /// neon.frag may skip that arc altogether (uCornerSkip, addCornerPiece)
        /// for a glow whose emission is at most @p emission.
        ///
        /// Every point of an arc's development lies at least length(w) - r
        /// from the fragment, so @ref GetCornerArcBound bounds what the arc
        /// adds there. This is the smallest such distance at which that bound
        /// is under a QUARTER of @ref GetGlowInvisibleLevel: a fragment can be
        /// that far from all four arcs at once, and four skipped arcs together
        /// then add less than half an 8-bit level. The tone map is concave, so
        /// light that small moves no pixel by more than the rounding of the
        /// one it lands on - wherever it lands, over however much other light.
        ///
        /// The bloom term is what places it in practice: past this distance it
        /// is exactly 0, and the halo's 1/c^3 tail is already far under the
        /// budget. At the defaults it lands within a few px of `reach` (320 px
        /// against 312).
        ///
        /// A function of the glow's shape, the corner radius, @p emission and
        /// @p scale, all of which rebuild the quad, which is where it is taken.
        inline float GetCornerSkip(const InstanceConfig &config, float scale, float emission)
        {
            const GlowBoundTerms terms = GetGlowBoundTerms(config, scale, emission);
            const float budget = 0.25f * GetGlowInvisibleLevel();
            // GetCornerArcBound falls monotonically with distance, so a
            // doubling search brackets the crossing and a bisection finds it.
            // r = 0 never enters the corner block, and a zero bound skips from
            // the arc itself.
            float lo = 0.0f;
            float hi = std::max(terms.reach, 1.0f);
            if (GetCornerArcBound(terms, lo) <= budget)
            {
                return 0.0f;
            }
            while (GetCornerArcBound(terms, hi) > budget)
            {
                lo = hi;
                hi *= 2.0f;
                if (hi > CUTOFF_DISABLED_SIZE)
                {
                    return CUTOFF_DISABLED_SIZE * scale;
                }
            }
            while (hi - lo > 0.25f)
            {
                const float mid = 0.5f * (lo + hi);
                if (GetCornerArcBound(terms, mid) <= budget)
                {
                    hi = mid;
                }
                else
                {
                    lo = mid;
                }
            }
            return hi * scale;
        }

        /// 1 - 1/sqrt(2): how far a rounded box's corner arc pulls the largest
        /// axis-aligned rectangle inside it in from the box's half-extents, per
        /// px of corner radius. That rectangle touches the arc at 45 degrees.
        inline constexpr float CORNER_INSET_FACTOR = 0.2928932f;

        /// Half-extents of the axis-aligned box that CONTAINS every point
        /// within signed distance @p dist of a rounded box with half-extents
        /// (@p hw, @p hh): the box itself grown by @p dist (shrunk for a
        /// negative one). Clamped at 0.
        inline glm::vec2 GetCircumscribedBox(float hw, float hh, float dist)
        {
            return glm::max(glm::vec2(hw + dist, hh + dist), glm::vec2(0.0f));
        }

        /// Half-extents of an axis-aligned box CONTAINED in the set of points
        /// within signed distance @p dist of a rounded box (@p hw, @p hh,
        /// corner radius @p r): that set is a rounded box grown by @p dist with
        /// its radius grown to match, and its largest inscribed rectangle clears
        /// the corner arc by CORNER_INSET_FACTOR of that radius. The hole
        /// construction setupFillGeometry and the glow quad have always used,
        /// for either sign of @p dist. Clamped at 0.
        inline glm::vec2 GetInscribedBox(float hw, float hh, float r, float dist)
        {
            const float inset = std::max(r + dist, 0.0f) * CORNER_INSET_FACTOR;
            return glm::max(glm::vec2(hw + dist - inset, hh + dist - inset), glm::vec2(0.0f));
        }

        /// Append the two triangles of the rectangle [l, r] x [b, t], wound
        /// counter-clockwise like every other strip in this renderer.
        inline void PushRect(std::vector<float> &v, float l, float b, float r, float t)
        {
            const float quad[] = {l, t, l, b, r, b, l, t, r, b, r, t};
            v.insert(v.end(), std::begin(quad), std::end(quad));
        }

        /// Append the region inside the centred box @p outer and outside the
        /// centred box @p inner (both half-extents) as up to four rectangles
        /// that tile it without overlapping: top and bottom full width, left
        /// and right across the inner box's height only. @p inner is clipped
        /// to @p outer first, so this is the exact set difference whatever the
        /// two are - nothing for an empty @p outer, all of it for an empty
        /// @p inner.
        ///
        /// Every edge comes straight from the two boxes' own floats, so two
        /// calls that share a box share its edges bit for bit. That is what
        /// lets NeonInstance::setupRingGeometry split the screen between the
        /// ring and the blit with no pixel drawn by both and none by neither.
        inline void PushAnnulus(std::vector<float> &v, glm::vec2 outer, glm::vec2 inner)
        {
            if (outer.x <= 0.0f || outer.y <= 0.0f)
            {
                return;
            }
            const float ix = std::min(inner.x, outer.x);
            const float iy = std::min(inner.y, outer.y);
            if (ix <= 0.0f || iy <= 0.0f)
            {
                PushRect(v, -outer.x, -outer.y, outer.x, outer.y);
                return;
            }
            if (iy < outer.y)
            {
                PushRect(v, -outer.x, iy, outer.x, outer.y);   // top: full width
                PushRect(v, -outer.x, -outer.y, outer.x, -iy); // bottom: full width
            }
            if (ix < outer.x)
            {
                PushRect(v, -outer.x, -iy, -ix, iy); // left: across the inner box only
                PushRect(v, ix, -iy, outer.x, iy);   // right
            }
        }

        /// How far either side of the rect edge the glow can still be non-zero
        /// once the one-sided cut and the cutoffs have been applied, in
        /// full-res px: @c in toward the centre, @c out away from it.
        typedef struct EdgeExtent
        {
            float in;  ///< Inward reach; CUTOFF_DISABLED_SIZE when nothing bounds it.
            float out; ///< Outward reach; CUTOFF_DISABLED_SIZE when nothing bounds it.
        } EdgeExtent;

        /// Slack, in full-res px, on @ref GetLitExtent: the half pixel the
        /// one-sided cut reaches back across the line (up to 0.71 px on a
        /// diagonal, where fwidth is 1.41), the ~0.2 px a diagonal moves a
        /// cutoff ramp's end past what CUTOFF_FLOOR_PX predicts, and rounding.
        inline constexpr float LIT_EDGE_SAFETY = 2.0f;

        /// The glow's lit band, @ref EdgeExtent. Mirrors exactly what the
        /// masks in neon.frag and neon-blit.frag take to an EXACT zero: past
        /// the cut, `back` (half a destination pixel) on the side glowSide
        /// culls; past a cutoff, the end of its fade (@ref GetCutoffEnd). A
        /// cutoff on the side glowSide culls is neutralised exactly as those
        /// shaders neutralise it. So beyond this extent, plus LIT_EDGE_SAFETY,
        /// every pass that composites the glow writes 0 - and drawing there is
        /// pure cost, which is what @ref NeonInstance::setupRingGeometry stops
        /// paying for.
        inline EdgeExtent GetLitExtent(const InstanceConfig &config)
        {
            const InstanceNeon &neon = config.neon;
            EdgeExtent lit{CUTOFF_DISABLED_SIZE, CUTOFF_DISABLED_SIZE};
            if (neon.glowSide == GlowSide::OUTSIDE)
            {
                lit.in = 0.0f;
            }
            else if (neon.insideCutoff.enable)
            {
                lit.in = GetCutoffEnd(neon.insideCutoff, CUTOFF_FLOOR_PX);
            }
            if (neon.glowSide == GlowSide::INSIDE)
            {
                lit.out = 0.0f;
            }
            else if (neon.outsideCutoff.enable)
            {
                lit.out = GetCutoffEnd(neon.outsideCutoff, CUTOFF_FLOOR_PX);
            }
            return lit;
        }

        /// The edge ring's extent either side of the rect edge, in full-res px:
        /// @ref GetRingWidth, clipped to the lit band (@ref GetLitExtent plus
        /// LIT_EDGE_SAFETY). Past the lit band the ring would only shade
        /// pixels its own masks then take to zero - and the blit, which gets
        /// them instead, takes them to zero too - so the clip changes no
        /// pixel. What it changes is the bill: a one-sided glow drops the half
        /// of the ring on its dark side, and a cutoff band narrower than the
        /// ring drops what lies past the band.
        inline EdgeExtent GetRingExtent(const InstanceConfig &config, float scale)
        {
            const float ringWidth = GetRingWidth(config, scale);
            const EdgeExtent lit = GetLitExtent(config);
            return {std::min(ringWidth, lit.in + LIT_EDGE_SAFETY), std::min(ringWidth, lit.out + LIT_EDGE_SAFETY)};
        }

        /// How many reduced-buffer texels the blit's bilinear read can reach
        /// past a boundary: one for the filter, one for the sub-0.2% density
        /// difference between the buffer and the exact scaled viewport and for
        /// rounding. Sizes the blit's outer frame past the glow's fade.
        inline constexpr float FOOTPRINT_TEXELS = 2.0f;

        /// The corner radius the shaders draw, in full-res px: the effective
        /// radius, clamped to half the shorter side as neon-common.glsl's
        /// rectPerimeter clamps it.
        inline float GetDrawnCornerRadius(const InstanceConfig &config)
        {
            return std::clamp(GeometryUtils::GetEffectiveCornerRadius(config.geometry), 0.0f,
                              std::min(config.geometry.width, config.geometry.height) * 0.5f);
        }

        /// The rect's perimeter in full-res px, as neon-common.glsl's
        /// rectPerimeter measures it at scale 1.
        inline float GetPerimeter(const InstanceConfig &config)
        {
            const float r = GetDrawnCornerRadius(config);
            return 2.0f * (config.geometry.width + config.geometry.height - 4.0f * r) + glm::two_pi<float>() * r;
        }

        /// Whether no neon.frag program will read the glow coverage table this
        /// frame: one arc over the whole ring and no segments, neon.frag's
        /// `uniformCover`, where every piece's coverage IS the gathered one and
        /// every read is skipped. The bake is then skipped too - under an
        /// animation of anything but the arcs and segments (intensity, colour,
        /// geometry, glow), that is every frame's bake.
        ///
        /// The ONLY test of it: neon.frag takes this decision as a uniform
        /// (uUniformCover) rather than making its own, so the bake it skips
        /// and the reads the shader skips cannot fall out of step. It reads
        /// the inputs packLightBlockData packs - the segments and
        /// the arcs - and keeps its threshold a hair above arcCoverContinuous's
        /// full-ring 1 - 1e-6, so a length between the two counts as partial:
        /// the table is baked and read, which is the exact path, rather than
        /// assumed.
        inline bool IsGlowCoverUnread(const std::vector<SegmentBoost> &segments, const InstanceConfig &config)
        {
            return segments.empty() && config.neon.arcs.size() == 1 &&
                   config.neon.arcs[0].length >= 1.0f - 5e-7f;
        }

        /// Whether no neon.frag program reads the fragment's perimeter
        /// position (`uPerimeterUnread`): it feeds only the segment loop, the
        /// arc loop - where an arc over the whole ring returns before reading
        /// it, and an arc's own stops read it - and the gradient ring's alpha
        /// read, which a ring that is opaque at every texel answers with 1.0.
        /// So: no segments, every lit arc whole and without stops, and the
        /// ring as uploaded opaque (@p ringOpaque). Then the shader skips the
        /// filament's walk over the outline's pieces (perimeterAt and
        /// filamentPieceDistance) and the alpha read. Within 1 level on a
        /// handful of pixels a frame (the skipped walk drops its float
        /// arithmetic, so a pixel on a rounding boundary lands the other way)
        /// and the shared buffer within one half-float ulp - measured by
        /// `neon-scale-check mirrors` (`NeonBypass::PERIMETER_UNREAD`), not
        /// byte-identical as I45 first recorded.
        ///
        /// Like IsGlowCoverUnread it must never claim this where the shader
        /// would read: it tests the same arcs the block packs (capped at
        /// MAX_ARCS, dark ones skipped as the shader's loop skips them) and
        /// the length against 1 - 5e-7, a hair stricter than
        /// arcCoverContinuous's 1 - 1e-6.
        inline bool IsPerimeterUnread(const std::vector<SegmentBoost> &segments, const InstanceConfig &config,
                                      bool ringOpaque)
        {
            if (!segments.empty() || !ringOpaque)
            {
                return false;
            }
            const int count = std::min(static_cast<int>(config.neon.arcs.size()), int(MAX_ARCS));
            for (int i = 0; i < count; ++i)
            {
                const Arc &arc = config.neon.arcs[i];
                if (arc.intensity <= 0.0f)
                {
                    continue;
                }
                if (arc.length < 1.0f - 5e-7f || !arc.colorStops.empty())
                {
                    return false;
                }
            }
            return true;
        }

        /// Whether neon.frag's pre-tone-map output on this config is
        /// col * Fa + segColHue * Fs, with only the gathered hues col and
        /// segColHue moving with time - what both fields rest on
        /// (IsFieldEligible, IsRingFieldEligible). Segments are no bar: their
        /// hue is the second product, and the field carries Fs in a second
        /// channel (GetFieldFormat, D3). Not when time can move the
        /// colour-stop alpha neon.frag reads pointwise - the base ring's, which
        /// a stop-less segment inherits too: a rotating hue over a ring that is
        /// not opaque at every texel (@p ringOpaque, as uploaded).
        inline bool IsShadingFactorable(const InstanceConfig &config, bool ringOpaque)
        {
            const bool rotating = config.neon.hueRotationRate != 0.0f;
            return config.neon.enable && (!rotating || ringOpaque);
        }

        /// Whether this config's shading can be factored into the hue-invariant
        /// field (pass 1f) and its composite (pass 1c): IsShadingFactorable.
        /// The one-sided cut and the cutoffs are no bar: the blit applies both
        /// to whatever pass 1b's buffer holds.
        ///
        /// The composite stands in for pass 1b, which the offscreen reuse (mOffscreen.cache) already
        /// skips on every frame where nothing moved - so the only frames left
        /// for a field to serve are the ones where only the time moved, under a
        /// rotating hue, and (@p intensityMoving) the frames of an intensity
        /// animation (I56). Every other way a settled config redraws pass 1b (a
        /// cross-fade's ring upload, a viewport change) invalidates the field
        /// too. A field for a still config would cost its memory and its
        /// compile and never be read. A function of the config, the ring's
        /// upload and the intensity's motion.
        inline bool IsFieldEligible(const InstanceConfig &config, bool ringOpaque, bool intensityMoving)
        {
            return IsShadingFactorable(config, ringOpaque) &&
                   (config.neon.hueRotationRate != 0.0f || intensityMoving);
        }

        /// Whether the edge ring's shading can be factored into its own field
        /// (pass 1r) and composite (pass 2r): IsShadingFactorable. No rotating
        /// hue is needed: the ring is re-shaded on every frame, still frames
        /// included. A one-sided glow or a cutoff is no bar either: the ring
        /// applies both after its tone map, and so does its composite, from the
        /// pixel's own distance to the edge (neon-ring-field.frag).
        inline bool IsRingFieldEligible(const InstanceConfig &config, bool ringOpaque)
        {
            return IsShadingFactorable(config, ringOpaque);
        }

        /// The scale the GATHER runs at, at every resolutionScale: as coarse as
        /// the gather's own smoothness allows, never finer than @p scale nor
        /// than GATHER_MAX_SCALE.
        ///
        /// The gather produces the perimeter hue and the two gathered coverages,
        /// each a Lorentzian-weighted mean over the whole perimeter with kernel
        /// width kc = perimeter * COLOR_BLEND_PERIM_FRAC (neon.frag's `kc`) -
        /// and nowhere narrower: at a distance d from the line the kernel is
        /// sqrt(d^2 + kc^2) wide. So a grid GATHER_TEXELS_PER_KERNEL texels per
        /// kc carries it through a bilinear read, which the edge ring already
        /// relies on, and the loop - ~95% of the neon's cost when it ran inline
        /// - runs on that grid instead of on every texel the shading needs; for
        /// anything but a small rect that is far below 1 (0.11 for a 640 x 360
        /// rect). Floored at GATHER_MIN_SCALE so a very large rect does not pin
        /// a viewport-sized gather to a handful of texels, and capped at
        /// GATHER_MAX_SCALE so a tiny one does not gather its whole glow quad
        /// at full resolution - see neon-tuning.h for both.
        ///
        /// A function of the geometry and @p scale only, so it moves only under
        /// geometryDirty, which rebuilds the gather pass's quad with it. It
        /// moves continuously under a size animation; GetBufferRegion is what
        /// keeps that from reallocating the buffer every frame.
        inline float GetGatherScale(const InstanceConfig &config, float scale)
        {
            const float kc = std::max(GetPerimeter(config) * static_cast<float>(COLOR_BLEND_PERIM_FRAC),
                                      static_cast<float>(EMISSION_MIN_WIDTH));
            const float floorScale = std::min(static_cast<float>(GATHER_MIN_SCALE), scale);
            const float ceilScale = std::min(static_cast<float>(GATHER_MAX_SCALE), scale);
            return std::clamp(static_cast<float>(GATHER_TEXELS_PER_KERNEL) / kc, floorScale, ceilScale);
        }

        /// The magnitude a float may have and still convert to int exactly: 2^24,
        /// the last power of two below which every integer is a float. Far beyond
        /// any texture, so on a valid config the clamp below never engages; a
        /// value past it (a 1e10 px glow, I119) would be undefined behaviour in
        /// the conversion, which saturates on arm64 and wraps elsewhere.
        inline constexpr float INT_CONVERT_LIMIT = 16777216.0f;

        /// @p value clamped to +/- INT_CONVERT_LIMIT in FLOAT, before any cast to
        /// int (NaN becomes 0). Every float-to-int conversion in this file goes
        /// through it.
        inline float ClampToIntRange(float value)
        {
            if (value != value)
            {
                return 0.0f;
            }
            return std::clamp(value, -INT_CONVERT_LIMIT, INT_CONVERT_LIMIT);
        }

        /// ClampToIntRange per component.
        inline glm::vec2 ClampToIntRange(const glm::vec2 &value)
        {
            return glm::vec2(ClampToIntRange(value.x), ClampToIntRange(value.y));
        }

        /// A buffer's size in texels at @p scale of a @p viewport px axis:
        /// truncated, and at least one - what a buffer covering the whole
        /// viewport at @p scale holds: the reduced buffer (GetViewportRegion).
        inline int GetScaledExtent(int viewport, float scale)
        {
            return std::max(static_cast<int>(ClampToIntRange(static_cast<float>(viewport) * scale)), 1);
        }

        /// An offscreen buffer bounded to a region is sized per axis to a
        /// multiple of this many texels. The region follows the rect's size
        /// and, for a rect partly off screen, its position; rounded, an
        /// animation of either reallocates the buffer once per this many texels
        /// of change instead of on every frame (Framebuffer::Resize
        /// reallocates on any size change).
        inline constexpr int REGION_ALLOC_STEP = 16;

        /// The multiple of texels a region-sized reduced buffer's origin and
        /// far edge are snapped to - see GetRegionLayout.
        inline constexpr int REGION_ORIGIN_SNAP = 32;

        /// A reduced buffer sized to the glow window @p window of a grid of
        /// @p grid texels (the instances' own buffers once several rects draw,
        /// plan section 5): the window with its corner snapped DOWN to a
        /// multiple of REGION_ORIGIN_SNAP and its far side snapped UP to one
        /// (or the grid's edge, so a window reaching the viewport's edge ends
        /// where the viewport-wide buffer does and a bilinear read clamps to
        /// the same texel). Why snap: the buffer is drawn through the grid's
        /// own projection with the viewport shifted by minus the origin, which
        /// keeps every vertex and texel centre where it is in a grid-sized
        /// buffer - but the GPU's varying interpolation is not shift
        /// invariant in the last float bits, and a shift that is not a multiple
        /// of its tile size moved a few texels by one 8-bit level (373 pixels
        /// in 1728 frames at 1 texel granularity, 7 at 32). The cost is under
        /// REGION_ORIGIN_SNAP texels of margin on each side, clamped to the
        /// grid.
        inline ReducedLayout GetRegionLayout(const glm::ivec2 &grid, const glm::ivec4 &window)
        {
            ReducedLayout layout;
            layout.grid = grid;
            layout.origin = glm::ivec2(window.x / REGION_ORIGIN_SNAP * REGION_ORIGIN_SNAP,
                                       window.y / REGION_ORIGIN_SNAP * REGION_ORIGIN_SNAP);
            const glm::ivec2 end = glm::min(glm::ivec2((window.z + REGION_ORIGIN_SNAP - 1) / REGION_ORIGIN_SNAP *
                                                           REGION_ORIGIN_SNAP,
                                                       (window.w + REGION_ORIGIN_SNAP - 1) / REGION_ORIGIN_SNAP *
                                                           REGION_ORIGIN_SNAP),
                                            grid);
            layout.texels = end - layout.origin;
            return layout;
        }

        /// Where the gather buffer at @p scale has to sit for its readers: the
        /// box @p outer (half-extents in full-res px about the rect centre
        /// @p centerFull) clipped to the viewport - grown past the viewport's
        /// edge by the bilinear footprint (FOOTPRINT_TEXELS), since a fragment
        /// on the edge reads that far.
        ///
        /// The gather buffer used to cover the whole viewport, whatever the
        /// rect, and it is read only by pass 1 and the ring; a rect smaller
        /// than the screen needed a fraction of it. A rect small enough to
        /// gather at resolutionScale itself gathered into a whole viewport at
        /// that scale, RGBA16F, with two attachments under segments - four
        /// times the reduced buffer. (The reduced buffer had a region too until
        /// it became the shared buffer; it is the whole viewport now -
        /// GetViewportRegion - and the glow's field has a region of its grid,
        /// GetSubWindow / GetWindowRegion.)
        ///
        /// NEVER capped at the viewport: ending the buffer AT the viewport's
        /// edge, as the reduced buffer does, leaves a reader's bilinear
        /// footprint clamping to the last texel - harmless at the reduced
        /// buffer's pitch, but a gather texel is 1 / gatherScale px (11 px for
        /// an 800 x 500 rect), and a rect running off the bottom of the frame
        /// read 5/255 off 1.0 along the last rows from holding one gather value
        /// across them.
        ///
        /// The texel grid stays where a viewport-sized buffer would put it -
        /// texel centres (i + 0.5) / @p scale from the viewport's corner - so a
        /// reader still lands on the same texel centres. The texel COUNT comes
        /// from the unsnapped box plus one, which covers the box whatever its
        /// offset from that grid, so a rect that moves without reaching the
        /// viewport's edge keeps the same buffer. Rounding it up to
        /// REGION_ALLOC_STEP grows the region on its upper side; the texels
        /// past what was asked for are cleared and never read.
        inline BufferRegion GetBufferRegion(const glm::vec2 &outer, const glm::vec2 &centerFull,
                                            int viewportWidth, int viewportHeight, float scale)
        {
            const float pitch = 1.0f / scale;
            const glm::vec2 viewport(static_cast<float>(viewportWidth), static_cast<float>(viewportHeight));
            const glm::vec2 reach(FOOTPRINT_TEXELS * pitch);
            // In viewport px from its lower-left corner, y up.
            const glm::vec2 lo = glm::max(centerFull - outer, -reach);
            const glm::vec2 hi = glm::min(centerFull + outer, viewport + reach);
            BufferRegion region;
            for (int axis = 0; axis < 2; ++axis)
            {
                // At least one texel even when the box misses the viewport
                // entirely: nothing reads it then, but the passes still bind it.
                const float span = std::max(hi[axis] - lo[axis], 0.0f);
                const int wanted = static_cast<int>(ClampToIntRange(std::ceil(span / pitch))) + 1;
                const int rounded = (wanted + REGION_ALLOC_STEP - 1) / REGION_ALLOC_STEP * REGION_ALLOC_STEP;
                region.origin[axis] = std::floor(lo[axis] / pitch) * pitch - centerFull[axis];
                region.size[axis] = static_cast<float>(rounded) * pitch;
                region.texels[axis] = rounded;
            }
            return region;
        }

        /// The hue-invariant field (pass 1f) is used only where the glow quad
        /// fills at least this share of the box the field has to cover. The
        /// field is a box - its texels sit on the viewport's pixels - while the
        /// quad may be a thin frame: the production band's quad is ~7% of its
        /// box, so its field was ~8 MB for a frame that measured 1.02x, the
        /// shading there being too little for the field to save. At a half the
        /// field holds at most two texels per shaded pixel, counted in the
        /// reduced buffer's texels.
        inline constexpr float FIELD_MIN_FILL = 0.5f;

        /// The whole viewport at @p scale, for the rect centred at
        /// @p centerFull: what the reduced buffer covers, as the neon's shared
        /// buffer (SharedBufferId::NEON) - so a reader's uv is its pixel over
        /// the viewport, wherever the rect is. @c floor(viewport * scale)
        /// texels (GetScaledExtent) drawn through an ortho over the EXACT
        /// scaled extent, viewport * scale.
        ///
        /// The exact extent is a global stretch, not a rounding detail. Map
        /// the truncated texel count instead and the round trip (draw at
        /// x * scale, blit back over the viewport) scales everything by
        /// viewport * scale / floor(viewport * scale), pushing it outward from
        /// the viewport origin by an amount that grows with distance from it:
        /// measured on a 1234 px viewport at scale 0.7, the outside-cutoff
        /// boundary landed 0.9 px past its stated size. With the exact extent
        /// the buffer just samples at floor(viewport * scale) / viewport rather
        /// than at `scale`, a sub-0.2% density difference.
        ///
        /// The reduced buffer used to cover a region round the rect, capped
        /// per axis to exactly this: a rect large enough to reach the
        /// viewport's edges - the production band - had this buffer already,
        /// and a smaller one had a window of this grid wherever
        /// @c viewport * scale is whole, so its texels hold the same values.
        inline BufferRegion GetViewportRegion(const glm::vec2 &centerFull, int viewportWidth, int viewportHeight,
                                              float scale)
        {
            BufferRegion region;
            region.origin = -centerFull;
            region.size = glm::vec2(static_cast<float>(viewportWidth), static_cast<float>(viewportHeight));
            region.texels = glm::ivec2(GetScaledExtent(viewportWidth, scale), GetScaledExtent(viewportHeight, scale));
            return region;
        }

        /// The window [x0, x1) x [y0, y1) of @p whole's texel grid that holds
        /// the box @p outer (half-extents, full-res px about the rect's
        /// centre) plus a texel each side, as x0, y0, x1, y1. Its size is
        /// rounded up to REGION_ALLOC_STEP (within @p whole, and at least one
        /// texel), so a buffer sized to it does not reallocate every frame
        /// under a moving or resizing rect, as GetBufferRegion's does not.
        inline glm::ivec4 GetSubWindow(const BufferRegion &whole, const glm::vec2 &outer)
        {
            glm::ivec4 window(0);
            for (int axis = 0; axis < 2; ++axis)
            {
                const int total = whole.texels[axis];
                // A viewport not known yet - OnConfigChanged asks for the
                // field's region at the last frame's viewport, 0 x 0 before the
                // first - has no grid to place a window on: all of it.
                if (whole.size[axis] <= 0.0f)
                {
                    window[axis] = 0;
                    window[axis + 2] = total;
                    continue;
                }
                const float pitch = whole.size[axis] / static_cast<float>(total);
                const int lo = std::clamp(
                    static_cast<int>(ClampToIntRange(std::floor((-outer[axis] - whole.origin[axis]) / pitch))) - 1, 0, total);
                const int hi = std::clamp(
                    static_cast<int>(ClampToIntRange(std::ceil((outer[axis] - whole.origin[axis]) / pitch))) + 1, 0, total);
                const int wanted = std::max(hi - lo, 1);
                const int count =
                    std::min((wanted + REGION_ALLOC_STEP - 1) / REGION_ALLOC_STEP * REGION_ALLOC_STEP, total);
                const int first = std::max(std::min(lo, total - count), 0);
                window[axis] = first;
                window[axis + 2] = first + count;
            }
            return window;
        }

        /// The region @p window (GetSubWindow) of @p whole covers: whole texels
        /// of @p whole, so a buffer over it shares that grid texel for texel.
        inline BufferRegion GetWindowRegion(const BufferRegion &whole, const glm::ivec4 &window)
        {
            BufferRegion region;
            for (int axis = 0; axis < 2; ++axis)
            {
                const float pitch = whole.size[axis] / static_cast<float>(whole.texels[axis]);
                region.origin[axis] = whole.origin[axis] + static_cast<float>(window[axis]) * pitch;
                region.texels[axis] = window[axis + 2] - window[axis];
                region.size[axis] = static_cast<float>(region.texels[axis]) * pitch;
            }
            return region;
        }

        /// The box the field covers: its OWN region, not the reduced buffer's
        /// - that is the whole viewport (GetViewportRegion), and a field that
        /// size would hold a small rect's glow in a fraction of its texels,
        /// fail FIELD_MIN_FILL and leave hue frames shading pass 1b directly.
        /// So the part of the reduced buffer's grid pass 1c writes: the glow
        /// quad's box @p glowOuter (@c mGlowBounds.outer) as a window of the
        /// viewport's (GetSubWindow) - whole texels of the same grid, so pass
        /// 1c still writes each texel of the reduced buffer from the field
        /// texel under it. The same window bounds the reduced buffer's clear
        /// (SharedBuffer::BeginWrite).
        inline BufferRegion GetFieldRegion(const InstanceConfig &config, const glm::vec2 &glowOuter, int viewportWidth,
                                           int viewportHeight)
        {
            const glm::vec2 centerFull(config.geometry.position.x + config.geometry.width * 0.5f,
                                       static_cast<float>(viewportHeight) - config.geometry.position.y -
                                           config.geometry.height * 0.5f);
            const BufferRegion whole =
                GetViewportRegion(centerFull, viewportWidth, viewportHeight, GetClampedResolutionScale(config));
            return GetWindowRegion(whole, GetSubWindow(whole, glowOuter));
        }

        /// Whether a glow quad of @p glowArea FULL-RES px, drawn at @p scale,
        /// fills enough of @p region for the field to be worth its memory
        /// (FIELD_MIN_FILL).
        inline bool FieldFillsRegion(float glowArea, const BufferRegion &region, float scale)
        {
            const float box = static_cast<float>(region.texels.x) * static_cast<float>(region.texels.y);
            return glowArea * scale * scale >= FIELD_MIN_FILL * box;
        }

        /// The ortho that draws @p region, at @p scale, from rect-local SCALED
        /// px - the space every scaled quad is built in.
        inline glm::mat4 GetRegionProjection(const BufferRegion &region, float scale)
        {
            const glm::vec2 lo = region.origin * scale;
            const glm::vec2 hi = (region.origin + region.size) * scale;
            return glm::ortho(lo.x, hi.x, lo.y, hi.y, -1.0f, 1.0f);
        }

        /// The map from rect-local px onto @p region's uv, for a reader whose
        /// px are @p pxScale times full-res ones: the reduced scale for a pass
        /// drawn in scaled space, 1 for one on the caller's framebuffer.
        inline UVMap GetRegionUVMap(const BufferRegion &region, float pxScale)
        {
            return UVMap{glm::vec2(1.0f) / (region.size * pxScale), -region.origin / region.size};
        }

        /// The area @p a covers, full-res px^2: the box less the hole. Unclipped
        /// - the part off screen counts too. A hole of 0 on an axis subtracts
        /// nothing, so a box with no hole is the whole box.
        inline float GetAnnulusArea(const Annulus &a)
        {
            return 4.0f * (a.outer.x * a.outer.y - a.hole.x * a.hole.y);
        }

        /// Whether @p outer covers @p inner, each drawn as PushAnnulus draws
        /// it: a hole empty on either axis draws the whole box.
        inline bool AnnulusCovers(const Annulus &outer, const Annulus &inner)
        {
            const bool solid = outer.hole.x <= 0.0f || outer.hole.y <= 0.0f;
            const bool innerSolid = inner.hole.x <= 0.0f || inner.hole.y <= 0.0f;
            return glm::all(glm::lessThanEqual(inner.outer, outer.outer)) &&
                   (solid || (!innerSolid && glm::all(glm::greaterThanEqual(inner.hole, outer.hole))));
        }

        /// The packing (RingFieldLayout) for the ring @p ring centred at
        /// @p centerFull in a viewport of @p viewportWidth x @p viewportHeight.
        /// The hole is CONSERVATIVE - only pixels whose centre lies more than a
        /// pixel inside it - so every pixel the ring can draw falls in a strip.
        inline RingFieldLayout ComputeRingFieldLayout(const Annulus &ring, const glm::vec2 &centerFull,
                                                      int viewportWidth, int viewportHeight)
        {
            RingFieldLayout layout;
            // The box, in viewport px: every pixel whose centre the ring's outer
            // box can reach, with a pixel of slack each side, clipped to the
            // viewport - the ring is never rasterised past it.
            const glm::ivec2 lo = glm::max(glm::ivec2(ClampToIntRange(glm::floor(centerFull - ring.outer))) - 1, glm::ivec2(0));
            const glm::ivec2 hi =
                glm::min(glm::ivec2(ClampToIntRange(glm::ceil(centerFull + ring.outer))) + 1, glm::ivec2(viewportWidth, viewportHeight));
            layout.size = glm::max(hi - lo, glm::ivec2(0));
            layout.origin = glm::vec2(lo) - centerFull;

            // The hole, in box px: the pixels whose centre (lo + q + 0.5) lies
            // more than a pixel inside the ring's hole, which the ring therefore
            // never draws. With none, the bottom strip is the whole box.
            glm::ivec2 h0(0, layout.size.y);
            glm::ivec2 h1(0, layout.size.y);
            if (ring.hole.x > 1.0f && ring.hole.y > 1.0f)
            {
                const glm::ivec2 a =
                    glm::clamp(glm::ivec2(ClampToIntRange(glm::ceil(centerFull - ring.hole + 0.5f))) - lo, glm::ivec2(0), layout.size);
                const glm::ivec2 b =
                    glm::clamp(glm::ivec2(ClampToIntRange(glm::floor(centerFull + ring.hole - 1.5f))) + 1 - lo, glm::ivec2(0), layout.size);
                if (b.x > a.x && b.y > a.y)
                {
                    h0 = a;
                    h1 = b;
                }
            }
            layout.hole = glm::ivec4(h0, h1);

            // Bottom rows, then the top's, then the two side strips' - each as
            // many rows as it is wide, and as long as the hole is tall.
            const int bottom = h0.y;
            const int top = layout.size.y - h1.y;
            const int mid = h1.y - h0.y;
            const int left = (mid > 0) ? h0.x : 0;
            const int right = (mid > 0) ? layout.size.x - h1.x : 0;
            layout.rows = glm::ivec2(bottom + top, bottom + top + left);
            layout.atlas = glm::ivec2(std::max(layout.size.x, mid), bottom + top + left + right);
            return layout;
        }
    }
}

#endif // _NEON_GEOMETRY_H_
