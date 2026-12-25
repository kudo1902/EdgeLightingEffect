#ifndef _NEON_GEOMETRY_BOUNDS_H_
#define _NEON_GEOMETRY_BOUNDS_H_

// Closed-form bounds on the halo and bloom, for the two shortcuts that skip
// work where they add under half a level: the glow quad's interior hole
// (GetGlowInnerReach) and the corner-arc skip (GetCornerSkip). CPU mirrors of
// neon.frag's halo / bloom terms: change those and these must follow
// (docs/design/glow-inner-reach.md; `neon-scale-check mirrors` is the gate).

#include "renderer/neon/neon-geometry-reach.h"

namespace EdgeLighting
{
    namespace NeonGeometry
    {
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
        /// the second term being segmentGlow at those two maxima. Takes the arcs as
        /// the shader is handed them (the first MAX_ARCS) and the segments likewise
        /// (the first MAX_SEGMENT_BOOSTS). A dark arc or a negative boost can only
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
        /// Every point of an arc's development lies at least length(w) - r from the
        /// fragment, so @ref GetCornerArcBound bounds what the arc adds there. This
        /// is the smallest such distance at which that bound is under a QUARTER of
        /// @ref GetGlowInvisibleLevel "GetGlowInvisibleLevel": a fragment can be
        /// that far from all four arcs at once, and four skipped arcs together then
        /// add less than half an 8-bit level. The tone map is concave, so light
        /// that small moves no pixel by more than the rounding of the one it lands
        /// on - wherever it lands, over however much other light.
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
    }
}

#endif // _NEON_GEOMETRY_BOUNDS_H_
