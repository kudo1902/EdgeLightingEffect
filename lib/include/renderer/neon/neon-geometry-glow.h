#ifndef _NEON_GEOMETRY_GLOW_H_
#define _NEON_GEOMETRY_GLOW_H_

// How far the neon's light reaches, and the bounds that let a pass skip where it
// adds nothing. CPU mirrors of the shading: change a halo, bloom or filament term
// there and this file has to follow.

#include "renderer/neon/neon-geometry.h"

namespace EdgeLighting
{
    namespace NeonGeometry
    {
        // --- Reach -------------------------------------------------------------
        // How far the neon's light reaches from its line, in full-res px: the
        // filament's extent, the edge ring's half-width, the glow's reach and the
        // glow quad's margin past it. The ring and the quad are sized from these, so
        // each mirrors the shader term it bounds.

        /// The filament's half-width @c sigma and the distance @c reach where it is
        /// gone, in the px space of @p scale, as neon.frag computes them there.
        typedef struct FilamentExtent
        {
            float sigma; ///< Half-brightness radius, floored as neon.frag floors it.
            float reach; ///< sigma times the falloff's reach in sigmas.
        } FilamentExtent;

        /// @ref FilamentExtent for @p config at @p scale. Mirrors neon.frag's sigma and
        /// reachSigmas term for term: change one and change both.
        inline FilamentExtent GetFilamentExtent(const InstanceConfig &config, float scale)
        {
            // The reach in sigmas follows from the falloff exponent (reachSigmas).
            const float filN = 2.0f * std::max(config.neon.filamentFalloff, 1e-3f);
            // Capped as the shader caps it; see FILAMENT_EXP_MAX.
            const float filExp = std::min(1.0f / filN, float(FILAMENT_EXP_MAX));
            const float filSigmas = std::clamp(
                std::pow(std::log2(float(FILAMENT_GAIN) / float(FILAMENT_CUTOFF)), filExp),
                float(FILAMENT_REACH_MIN_SIGMAS), float(FILAMENT_REACH_MAX_SIGMAS));
            // The sampling floor, in buffer px and applied after the scale, since it is a
            // property of the buffer: the profile must still be at
            // FILAMENT_NYQUIST_MIN_SHARE of its peak FILAMENT_NYQUIST_SAMPLE_PX out,
            // solved for sigma. None at scale 1.0, where the blit copies 1:1.
            const float filamentNyquist =
                (scale < 1.0f) ? (static_cast<float>(FILAMENT_NYQUIST_SAMPLE_PX) /
                                  std::pow(std::log2(1.0f / static_cast<float>(FILAMENT_NYQUIST_MIN_SHARE)),
                                           filExp))
                               : 0.0f;
            // The 1e-3 floor is the shader's too: below scale 0.002 minHalf falls under
            // it.
            const float halfWidth = config.neon.lineWidth * 0.5f * scale;
            const float minHalf = static_cast<float>(FILAMENT_MIN_HALF_WIDTH) * scale;
            const float filamentSigma = std::max(std::max(halfWidth, std::max(minHalf, 1e-3f)), filamentNyquist);
            return {filamentSigma, filamentSigma * filSigmas};
        }

        /// The edge ring's half-width R, in full-res px, for a glow shaded at
        /// @p scale: how far either side of the rect edge the ring re-shades at full
        /// resolution. It covers the filament's reach at both resolutions - at a
        /// reduced scale pass 1 draws a thin line wider than it is - plus the reduced
        /// buffer's bilinear footprint, RING_GUARD_TEXELS. Uncapped, so a soft filament
        /// makes it wide. Calibration: docs/design/tuning-notes.md, "Edge ring width".
        inline float GetRingWidth(const InstanceConfig &config, float scale)
        {
            const float fullReach = GetFilamentExtent(config, 1.0f).reach;
            const float reducedReach = GetFilamentExtent(config, scale).reach / scale; // buffer px -> full-res
            return std::max(fullReach, reducedReach) + static_cast<float>(RING_GUARD_TEXELS) / scale;
        }

        /// The glow's reach in the px space of @p scale: neon.frag's `reach`, where it
        /// places its pedestals. Past it the filament and every straight's bloom are
        /// exactly 0; the halo and the corner arcs' bloom are not quite
        /// (@ref GetGlowInnerReach).
        inline float GetGlowReach(const InstanceConfig &config, float scale)
        {
            const float glowReach = config.neon.glowRadius * scale * float(GLOW_REACH_RADIUS_FACTOR) *
                                    (1.0f + config.neon.bloomStrength * config.neon.intensity);
            return std::max(glowReach, GetFilamentExtent(config, scale).reach);
        }

        /// How far past the rect edge the glow quad reaches, in the px space of
        /// @p scale: what @ref NeonInputs::SetupGeometry builds the quad with and
        /// neon.frag takes as uQuadMargin. @p blitOwnsCut adds the blit's guard band
        /// (pass 1b); without it, at scale 1.0, it is the margin the edge ring fades
        /// against.
        ///
        /// @ref GetGlowReach, a function of the glow alone and never of the rect's
        /// size, capped by the outside cutoff. neon.frag reproduces the reach to place
        /// its bloom pedestal, which is what hides the truncation: keep the two in
        /// step.
        inline float GetGlowMargin(const InstanceConfig &config, float scale, bool blitOwnsCut)
        {
            float margin = GetGlowReach(config, scale);

            // With an outside cutoff the shader draws nothing past the end of its fade.
            // Built in full-res px and scaled once, so the 1 px safety is a full-res one
            // at every scale.
            //
            // Not under GlowSide::INSIDE, where neon.frag ignores this cutoff: a cap from
            // a mask it does not apply could eat the one-sided cut's guard band
            // (BLIT_SIDE_GUARD_PX).
            if (config.neon.outsideCutoff.enable && config.neon.glowSide != GlowSide::INSIDE)
            {
                // The fade's end, plus pass 1b's guard band, plus 1 px. The +1 keeps
                // neon.frag's cutEdge strictly inside uQuadMargin, or the quad's own fade
                // starts inside the band.
                const float cutoffCap =
                    (GetCutoffEnd(config.neon.outsideCutoff, CUTOFF_FLOOR_PX) + GetCutoffGuardPx(scale, blitOwnsCut) +
                     1.0f) *
                    scale;
                margin = std::min(margin, cutoffCap);
            }
            return margin;
        }

        // --- Bounds ------------------------------------------------------------
        // Closed-form bounds on the halo and bloom, for the two shortcuts that skip
        // work where they add under half a level: the glow quad's interior hole
        // (GetGlowInnerReach) and the corner-arc skip (GetCornerSkip). CPU mirrors of
        // neon.frag's halo / bloom terms: change those and these must follow
        // (docs/design/glow-inner-reach.md; `neon-scale-check mirrors` is the gate).

        /// An upper bound, per colour channel, on what neon.frag multiplies its summed
        /// halo and bloom by. Both hues are at most 1 in every channel, an arc's
        /// coverage at most the brightest arc's intensity A and a segment's at most the
        /// summed boosts S, so it is at most
        ///
        ///     intensity * A + S * max(A, min(S, 1))
        ///
        /// the second term being segmentGlow at those maxima. Takes the lights the
        /// shader is handed: the first MAX_ARCS and MAX_SEGMENT_BOOSTS.
        inline float GetGlowEmissionBound(const InstanceConfig &config, const std::vector<SegmentBoost> &segments)
        {
            float arcPeak = 0.0f;
            const size_t arcCount = std::min(config.neon.arcs.size(), static_cast<size_t>(MAX_ARCS));
            for (size_t i = 0; i < arcCount; ++i)
            {
                arcPeak = std::max(arcPeak, config.neon.arcs[i].intensity);
            }
            float boostSum = 0.0f;
            // Capped as PackSegmentBlock caps it.
            const size_t segmentCount = std::min(segments.size(), static_cast<size_t>(MAX_SEGMENT_BOOSTS));
            for (size_t i = 0; i < segmentCount; ++i)
            {
                boostSum += std::max(segments[i].boost, 0.0f);
            }
            return std::max(config.neon.intensity, 0.0f) * arcPeak +
                   boostSum * std::max(arcPeak, std::min(boostSum, 1.0f));
        }

        /// The linear value under which neon.frag's grade writes less than half an
        /// 8-bit level, colour and alpha alike: the inverse of
        /// `(x / (x + TONE_MAP_SHOULDER))^GAMMA_EXPONENT` at 0.5 / 255.
        inline float GetGlowInvisibleLevel()
        {
            const float q = std::pow(0.5f / 255.0f, 1.0f / static_cast<float>(GAMMA_EXPONENT));
            return static_cast<float>(TONE_MAP_SHOULDER) * q / (1.0f - q);
        }

        /// What the bounds on neon.frag's halo and bloom need, in full-res px, at the
        /// `reach` the pass at @p scale computes. The one mirror of those terms for
        /// @ref GetGlowInnerReach and @ref GetCornerSkip.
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

        /// @ref GlowBoundTerms for @p config at @p scale and the brightest @p emission
        /// it can carry (@ref GetGlowEmissionBound). Mirrors the shader term for term:
        /// change a halo or bloom term there and this follows, or the bounds built on
        /// it clip a tail.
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

        /// An upper bound on the light one corner arc adds, pre tone map, at a fragment
        /// at least @p dist from every point of its development. The arc is weighted
        /// r / lam over a span lam * HALF_PI (arcTangentSegment), so lam cancels: its
        /// halo is at most pi r kh^2 / (2 c^3) and its bloom pi r bw / (2 c^2), c
        /// measured from @p dist, the bloom less the shared pedestal. 0 at r = 0.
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

        /// The crossing of a bound that falls with distance, to 0.25 px and on the
        /// dark side: @p isDark is false at @p lo and true at the returned value.
        /// Past about 4.2e6 px two neighbouring floats are further apart than that,
        /// so it also ends when no float is left between the two.
        template <typename IsDark>
        inline float BisectFallingBound(float lo, float hi, const IsDark &isDark)
        {
            while (hi - lo > 0.25f)
            {
                const float mid = 0.5f * (lo + hi);
                if (mid <= lo || mid >= hi)
                {
                    break;
                }
                (isDark(mid) ? hi : lo) = mid;
            }
            return hi;
        }

        /// How deep inside the rect edge, in full-res px, the glow can still write a
        /// non-zero pixel, for an emission of at most @p emission
        /// (@ref GetGlowEmissionBound): where the glow quad's interior hole is cut.
        /// CUTOFF_DISABLED_SIZE when that is the middle.
        ///
        /// Not simply `reach`: past it the filament and the straights' bloom are exact
        /// zeros, but the halo, which has no pedestal, and the corner arcs' bloom,
        /// whose shared pedestal is short on the concave side, are not. So the hole is
        /// cut at the smallest depth D at or past `reach` where an upper bound on both
        /// falls under @ref GetGlowInvisibleLevel, which changes no pixel:
        ///
        ///   - each straight is no brighter than its whole line, 2 kh^2 / (a^2 + kh^2),
        ///     and two facing ones sum highest with one at D and the other at the
        ///     width (height) less D;
        ///   - each corner arc is at most @ref GetCornerArcBound at D.
        ///
        /// One full-res solve serves every scale; @p scale only places `reach`. The
        /// derivation and measurements are in docs/design/glow-inner-reach.md.
        inline float GetGlowInnerReach(const InstanceConfig &config, float scale, float emission)
        {
            const GlowBoundTerms terms = GetGlowBoundTerms(config, scale, emission);
            const float reach = terms.reach; // neon.frag's `reach`, full-res px
            const float width = config.geometry.width;
            const float height = config.geometry.height;
            const float halfMin = std::min(width, height) * 0.5f;
            // No interior past the reach; the far lines below assume one.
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

            // Monotone over [reach, halfMin] (the far lines rise more slowly than the near
            // ones fall), so a bisection finds the crossing.
            const float level = GetGlowInvisibleLevel();
            if (bound(reach) <= level)
            {
                return reach;
            }
            if (bound(halfMin) > level)
            {
                return CUTOFF_DISABLED_SIZE;
            }
            return BisectFallingBound(reach, halfMin, [&](float depth) { return bound(depth) <= level; });
        }

        /// How far outside a corner arc's circle, in the px space of @p scale,
        /// neon.frag may skip that arc (uCornerSkip) for an emission of at most
        /// @p emission: the smallest distance at which @ref GetCornerArcBound is under
        /// a quarter of @ref GetGlowInvisibleLevel "GetGlowInvisibleLevel", so four
        /// skipped arcs together stay under half an 8-bit level. The tone map is
        /// concave, so that holds whatever light they are added to.
        inline float GetCornerSkip(const InstanceConfig &config, float scale, float emission)
        {
            const GlowBoundTerms terms = GetGlowBoundTerms(config, scale, emission);
            const float budget = 0.25f * GetGlowInvisibleLevel();
            // The bound falls monotonically: a doubling search brackets the crossing, then
            // a bisection. A zero bound skips from the arc itself.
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
            return scale * BisectFallingBound(lo, hi, [&](float distance)
                                              { return GetCornerArcBound(terms, distance) <= budget; });
        }
    } // namespace NeonGeometry
} // namespace EdgeLighting

#endif // _NEON_GEOMETRY_GLOW_H_
