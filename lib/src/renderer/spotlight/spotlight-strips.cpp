#include "renderer/spotlight/spotlight-strips.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace EdgeLighting
{
    namespace
    {
        using namespace SpotlightStrips;

        constexpr float DEG_TO_RAD = 3.14159265358979323846f / 180.0f;

        /// Sub-samples per half-interval when widening a strip sample to the
        /// support's maximum over the span its chords cover. Most of BuildStrips'
        /// arithmetic: the first thing to lower if the solve shows up in a profile.
        constexpr int WIDEN_SUBSAMPLES = 8;

        /// Blackbody colour anchors, linearly interpolated between. Free to change:
        /// the strip solve reads the brightest channel of whatever colour comes out
        /// (@c LampSolve::solveIntensity).
        typedef struct KelvinAnchor
        {
            float k, r, g, b;
        } KelvinAnchor;

        constexpr KelvinAnchor KELVIN_TABLE[] = {
            {1800.0f, 1.00f, 0.55f, 0.22f},
            {2400.0f, 1.00f, 0.65f, 0.34f},
            {2700.0f, 1.00f, 0.71f, 0.43f},
            {3200.0f, 1.00f, 0.79f, 0.58f},
            {4000.0f, 1.00f, 0.87f, 0.75f},
            {5000.0f, 1.00f, 0.94f, 0.90f},
            {6500.0f, 1.00f, 1.00f, 1.00f},
            {8000.0f, 0.91f, 0.95f, 1.00f},
        };

        constexpr int KELVIN_COUNT = static_cast<int>(sizeof(KELVIN_TABLE) / sizeof(KELVIN_TABLE[0]));

        glm::vec3 KelvinToRgb(float kelvin)
        {
            if (kelvin <= KELVIN_TABLE[0].k)
            {
                return glm::vec3(KELVIN_TABLE[0].r, KELVIN_TABLE[0].g, KELVIN_TABLE[0].b);
            }

            for (int i = 1; i < KELVIN_COUNT; i++)
            {
                if (kelvin > KELVIN_TABLE[i].k)
                {
                    continue;
                }

                const KelvinAnchor &a = KELVIN_TABLE[i - 1];
                const KelvinAnchor &b = KELVIN_TABLE[i];
                const float t = (kelvin - a.k) / (b.k - a.k);
                return glm::vec3(a.r + (b.r - a.r) * t,
                                 a.g + (b.g - a.g) * t,
                                 a.b + (b.b - a.b) * t);
            }

            const KelvinAnchor &last = KELVIN_TABLE[KELVIN_COUNT - 1];
            return glm::vec3(last.r, last.g, last.b);
        }

        /// Everything the solve and the upload need, derived once per lamp.
        typedef struct LampSolve
        {
            float tanHalf;       ///< tan(beamAngle / 2)
            float throwLength;   ///< SpotLight::throwLength, floored
            float spreadFalloff; ///< SpotLight::spreadFalloff, clamped to [0, 2]
            float softK;         ///< gaussian exponent across the beam
            float apertureWidth; ///< SpotLight::apertureWidth, floored
            float intensity;
            float bloom;
            float bloomRadius;
            float bloomWindow;     ///< Where spotlight.frag's window closes.
            float bloomReach;      ///< Where the bloom actually stops mattering:
                                   ///< min(@ref bloomWindow, the inverse-square
                                   ///< core's own visibility limit).
            float visibilityFloor; ///< This lamp's share of the half-step budget.
            /// @c intensity scaled by the BRIGHTEST channel of @c color: what the
            /// geometry bounds read, while only the shader reads @c intensity. See
            /// the note in @ref DeriveLamp.
            float solveIntensity;
            glm::vec3 color;
        } LampSolve;

        /// Half-width of the CONE's support at @p a, in the lamp's frame, or 0
        /// where the cone cannot reach the visibility floor.
        ///
        /// Inverts spotlight.frag's falloff: solves
        ///
        ///   solveIntensity * exp(-a / throwLength)
        ///       * (apertureWidth / halfW)^spreadFalloff
        ///       * exp(-lat^2 * softK)
        ///       >= SPOT_VISIBILITY_FLOOR
        ///
        /// for lat, by taking logs. The shader's near-end `smoothstep` is not
        /// inverted: it only ever REDUCES the term.
        float SolveConeAcross(const LampSolve &s, float a)
        {
            const float alongPos = std::max(a, 0.0f);
            const float halfW = s.apertureWidth + alongPos * s.tanHalf;
            const float headroom = std::log(s.solveIntensity) - std::log(s.visibilityFloor) -
                                   alongPos / s.throwLength -
                                   s.spreadFalloff * std::log(halfW / s.apertureWidth);
            if (headroom <= 0.0f)
            {
                return 0.0f;
            }

            return std::sqrt(headroom / s.softK) * halfW;
        }

        /// Where @ref SolveConeReach stops looking, px: past any viewport, and far under
        /// 2^24, where adjacent floats are more than its 1 px tolerance apart.
        constexpr float CONE_REACH_CAP = 1.0e5f;

        /// Furthest the cone reaches along its axis.
        ///
        /// @ref SolveConeAcross's headroom strictly decreases with @c a for a >= 0
        /// (given spreadFalloff >= 0, clamped in @ref DeriveLamp), so the crossing
        /// is a bisection, bracketed by doubling from the throw length. The hard
        /// cap is the backstop for a low exponent at a long throw, whose reach can
        /// be tens of thousands of px, and for an animated throw of any size.
        float SolveConeReach(const LampSolve &s)
        {
            if (SolveConeAcross(s, 0.0f) <= 0.0f)
            {
                return 0.0f;
            }

            float hi = std::min(s.throwLength, CONE_REACH_CAP);
            while (hi < CONE_REACH_CAP && SolveConeAcross(s, hi) > 0.0f)
            {
                hi *= 2.0f;
            }

            float lo = 0.0f;
            while (hi - lo > 1.0f)
            {
                const float mid = (lo + hi) * 0.5f;
                if (SolveConeAcross(s, mid) > 0.0f)
                {
                    lo = mid;
                }
                else
                {
                    hi = mid;
                }
            }

            return hi;
        }

        /// Half-width of the WHOLE support at @p a: the cone, UNIONED with the
        /// aperture bloom's disc, plus a 1 px rasterisation margin.
        ///
        /// A union, although spotlight.frag ADDS the two terms: where the cone's
        /// edge crosses the bloom's disc, two terms just under the floor can add to
        /// just above it. The margin and the bloom's window reaching exactly zero
        /// cover that, so the tighter floor/2 bound is not worth its geometry.
        ///
        /// Notes: docs/design/source-notes.md, "The strip bound: a union, not a
        /// sum".
        float SupportAt(const LampSolve &s, float a)
        {
            float c = SolveConeAcross(s, a);
            if (s.bloomReach > 0.0f && std::fabs(a) < s.bloomReach)
            {
                c = std::max(c, std::sqrt(s.bloomReach * s.bloomReach - a * a));
            }
            return c + 1.0f;
        }

        /// Build the per-lamp derived values, or report the lamp draws nothing.
        ///
        /// @p visibilityFloor is this lamp's share of the half-8-bit-step budget
        /// (SPOT_VISIBILITY_FLOOR), so the whole rig's clipped remainder stays
        /// under one half step.
        bool DeriveLamp(const SpotLight &lamp, float visibilityFloor, LampSolve &out)
        {
            if (!lamp.enable || lamp.intensity <= 0.0f)
            {
                return false;
            }

            // Clamped to 170 so the half-angle stays at or under 85, where tan is
            // still a useful number: a "cone" at 180 degrees is a half-plane.
            const float beam = std::min(std::max(lamp.beamAngle, 0.0f), 170.0f);
            out.tanHalf = std::max(std::tan(beam * 0.5f * DEG_TO_RAD), 0.0f);
            out.throwLength = std::max(lamp.throwLength, static_cast<float>(SPOT_MIN_THROW));
            // [0, 2]. The LOWER bound is the load-bearing one: a negative exponent
            // makes the cone brighten along its own axis, and SolveConeReach would
            // find no crossing to stop the strip at.
            out.spreadFalloff = std::min(std::max(lamp.spreadFalloff, 0.0f), 2.0f);
            out.apertureWidth = std::max(lamp.apertureWidth, static_cast<float>(SPOT_MIN_APERTURE));
            out.intensity = lamp.intensity;
            out.bloom = std::max(lamp.bloom, 0.0f);
            out.bloomRadius = std::max(lamp.bloomRadius, 1.0f);
            out.color = KelvinToRgb(lamp.colorTemp) * lamp.tint;
            out.visibilityFloor = visibilityFloor;

            // The shader writes `color * intensity * (cone + bloom)` and the solve
            // bounds a scalar, so the scalar carries the brightest channel: exact
            // for the channel that reaches furthest, conservative for the others,
            // whatever the colour. Without it a tint above 1 would CLIP that
            // channel at the strip's edge.
            const float maxChannel = std::max(std::max(out.color.r, out.color.g), out.color.b);
            out.solveIntensity = out.intensity * maxChannel;

            // A black tint is as much an off switch as intensity 0, and has to be
            // caught before the solve takes its log.
            if (out.solveIntensity <= 0.0f)
            {
                return false;
            }

            const float softness = std::min(std::max(lamp.softness, 0.0f), 1.0f);
            out.softK = static_cast<float>(SPOT_SOFT_MIN) +
                        (1.0f - softness) *
                            static_cast<float>(SPOT_SOFT_MAX - SPOT_SOFT_MIN);

            out.bloomWindow = out.bloomRadius * static_cast<float>(SPOT_BLOOM_WINDOW_OUTER);

            // The TIGHTER of two bounds: where spotlight.frag's window closes, and
            // where the inverse-square core drops under the visibility floor,
            //   intensity * bloom * r^2 / (d^2 + r^2) = floor
            // solved for d. For this term only; SupportAt has the note on where it
            // meets the cone's.
            out.bloomReach = 0.0f;
            const float peak = out.solveIntensity * out.bloom;
            if (peak > out.visibilityFloor)
            {
                const float ratio = peak / out.visibilityFloor - 1.0f;
                const float visible = out.bloomRadius * std::sqrt(std::max(ratio, 0.0f));
                out.bloomReach = std::min(out.bloomWindow, visible);
            }

            return true;
        }

        /// A lamp's position and axis in app space: (ca, sa) is the unit vector it
        /// points along.
        typedef struct LampFrame
        {
            float ox, oy;
            float ca, sa;
        } LampFrame;

        /// The stretch of the axis a strip spans, and the cap on its half-width.
        typedef struct StripSpan
        {
            float a0, a1;    ///< Along the axis, px; nothing to draw when a1 <= a0.
            float acrossCap; ///< Half-width cap from the clip, 0 for none.
        } StripSpan;

        /// The support sampled along the axis, SPOT_STRIP_SEGMENTS + 1 stations.
        typedef struct StripSamples
        {
            float a[SPOT_STRIP_SEGMENTS + 1]; ///< Along the axis, px.
            float c[SPOT_STRIP_SEGMENTS + 1]; ///< Half-width there, px.
        } StripSamples;

        /// How many of the first @p lampCount lamps draw. Each strip is solved
        /// against its share of the half-step budget, so the rig's total clipped
        /// remainder stays under one half step however the lamps overlap.
        ///
        /// A lamp a KEEP_INSIDE area cuts to nothing still counts, so moving the
        /// clip cannot change how the UNCLIPPED lamps are bounded.
        int CountDrawnLamps(const SpotlightConfig &spotlight, int lampCount)
        {
            int drawnLamps = 0;
            for (int i = 0; i < lampCount; i++)
            {
                const SpotLight &lamp = spotlight.lamps[static_cast<size_t>(i)];
                if (lamp.enable && lamp.intensity > 0.0f)
                {
                    drawnLamps++;
                }
            }
            return drawnLamps;
        }

        /// NARROW TO THE CLIP, for KEEP_INSIDE only (what KEEP_OUTSIDE keeps is
        /// unbounded). The bound is the area's axis-aligned box IN THIS LAMP'S
        /// FRAME, from its four SHARP corners, which contain the rounded ones.
        ///
        /// Across the beam it stays SYMMETRIC, as the strip is: max(|acrossMin|,
        /// |acrossMax|) is always conservative, and exact when the area
        /// straddles the beam's axis.
        void NarrowToClip(const LampFrame &frame, const ClipSolve &clipSolve, StripSpan &span)
        {
            if (clipSolve.half.x <= 0.0f || clipSolve.half.y <= 0.0f)
            {
                // A KEEP_INSIDE area with no area keeps no light - see DeriveClip.
                span.a1 = span.a0;
                return;
            }

            // Half a feather is how far past the sharp boundary the mask is
            // non-zero; the +1 is SupportAt's rasterisation margin.
            const float margin = clipSolve.softness * 0.5f + 1.0f;

            float alongMin = 0.0f;
            float alongMax = 0.0f;
            float acrossMin = 0.0f;
            float acrossMax = 0.0f;
            for (int c = 0; c < 4; c++)
            {
                const float cx = clipSolve.center.x + ((c & 1) ? clipSolve.half.x : -clipSolve.half.x);
                const float cy = clipSolve.center.y + ((c & 2) ? clipSolve.half.y : -clipSolve.half.y);
                const float dx = cx - frame.ox;
                const float dy = cy - frame.oy;
                // The inverse of EmitStrip's corner transform - a rotation, so
                // its transpose.
                const float alongC = dx * frame.ca + dy * frame.sa;
                const float acrossC = -dx * frame.sa + dy * frame.ca;
                if (c == 0)
                {
                    alongMin = alongMax = alongC;
                    acrossMin = acrossMax = acrossC;
                    continue;
                }
                alongMin = std::min(alongMin, alongC);
                alongMax = std::max(alongMax, alongC);
                acrossMin = std::min(acrossMin, acrossC);
                acrossMax = std::max(acrossMax, acrossC);
            }

            span.a0 = std::max(span.a0, alongMin - margin);
            span.a1 = std::min(span.a1, alongMax + margin);
            span.acrossCap = std::max(std::fabs(acrossMin), std::fabs(acrossMax)) + margin;
        }

        /// Sample the support, then widen every sample to the MAXIMUM of the
        /// support across the half-intervals it shares with its neighbours, so a
        /// straight chord bulges OUTSIDE the true support. Sub-sampled, because
        /// c(a) falls to zero at the far end with a near-vertical tangent, which
        /// two midpoints do not bound.
        ///
        /// This is not the whole argument. At a = 0 the support has a corner
        /// (SolveConeAcross reads max(a, 0)) that a long first segment cuts
        /// inside. No fragment is lost there only because spotlight.frag's
        /// near-end fade, which the solve does not invert, is still closing over
        /// that span: SPOT_NEAR_FADE is load bearing here.
        /// tests/spotlight-strips-test.cpp holds the result to the falloff.
        ///
        /// Notes: docs/design/source-notes.md, "Why no strip clips a lit
        /// fragment".
        StripSamples SampleSupport(const LampSolve &s, const StripSpan &span)
        {
            StripSamples samples;
            for (int k = 0; k <= SPOT_STRIP_SEGMENTS; k++)
            {
                const float t = static_cast<float>(k) / static_cast<float>(SPOT_STRIP_SEGMENTS);
                samples.a[k] = span.a0 + (span.a1 - span.a0) * t;
                samples.c[k] = SupportAt(s, samples.a[k]);
            }
            for (int k = 0; k <= SPOT_STRIP_SEGMENTS; k++)
            {
                const float prev = samples.a[std::max(k - 1, 0)];
                const float next = samples.a[std::min(k + 1, SPOT_STRIP_SEGMENTS)];
                for (int t = 1; t <= WIDEN_SUBSAMPLES; t++)
                {
                    const float f = static_cast<float>(t) / static_cast<float>(WIDEN_SUBSAMPLES);
                    samples.c[k] = std::max(samples.c[k],
                                            std::max(SupportAt(s, samples.a[k] + (prev - samples.a[k]) * f * 0.5f),
                                                     SupportAt(s, samples.a[k] + (next - samples.a[k]) * f * 0.5f)));
                }
                // AFTER the widening, not before it: the widening takes a
                // maximum, so a cap applied first would just be undone.
                if (span.acrossCap > 0.0f)
                {
                    samples.c[k] = std::min(samples.c[k], span.acrossCap);
                }
            }
            return samples;
        }

        // Append the strip's quads to out.
        void EmitStrip(const LampSolve &s, const LampFrame &frame, const StripSamples &samples, float clipWeight,
                       std::vector<StripVertex> &out)
        {
            for (int seg = 0; seg < SPOT_STRIP_SEGMENTS; seg++)
            {
                const float aA = samples.a[seg];
                const float cA = samples.c[seg];
                const float aB = samples.a[seg + 1];
                const float cB = samples.c[seg + 1];

                const float corner[4][2] = {
                    {aA, -cA}, {aB, -cB}, {aB, cB}, {aA, cA}};
                // COUNTER-CLOCKWISE once SpotlightRenderer's y-flipped ortho has
                // been applied, which is why the indices run backwards round the
                // quad: the corners above are listed for APP space (+y down), and
                // the flip reverses winding. Every other layer comes out CCW too,
                // so a host that culls back faces does not lose this one.
                const int idx[6] = {0, 2, 1, 0, 3, 2};

                for (int k = 0; k < 6; k++)
                {
                    const float along = corner[idx[k]][0];
                    const float across = corner[idx[k]][1];

                    StripVertex v{};
                    v.pos[0] = frame.ox + along * frame.ca - across * frame.sa;
                    v.pos[1] = frame.oy + along * frame.sa + across * frame.ca;
                    v.local[0] = along;
                    v.local[1] = across;
                    v.p0[0] = s.tanHalf;
                    v.p0[1] = s.throwLength;
                    v.p0[2] = s.softK;
                    v.p0[3] = s.intensity;
                    v.p1[0] = s.apertureWidth;
                    v.p1[1] = s.bloom;
                    v.p1[2] = s.bloomRadius;
                    v.p1[3] = s.bloomWindow;
                    v.color[0] = s.color.r;
                    v.color[1] = s.color.g;
                    v.color[2] = s.color.b;
                    v.clipWeight = clipWeight;
                    v.spreadFalloff = s.spreadFalloff;
                    out.push_back(v);
                }
            }
        }
    } // namespace

    namespace SpotlightStrips
    {
        ClipSolve DeriveClip(const ClipArea &area)
        {
            ClipSolve out{};
            out.keepInside = (area.mode == ClipMode::KEEP_INSIDE);
            out.half = glm::vec2(std::max(area.width, 0.0f) * 0.5f,
                                 std::max(area.height, 0.0f) * 0.5f);
            out.center = area.position + out.half;
            // Clamped here so sdRoundBox can take the radius on trust: past the
            // shorter half extent `abs(p) - b + r` turns inside out.
            out.radius = std::min(std::max(area.cornerRadius, 0.0f),
                                  std::min(out.half.x, out.half.y));
            out.softness = std::max(area.edgeSoftness, 0.0f);
            return out;
        }

        void BuildStrips(const SpotlightConfig &spotlight, std::vector<StripVertex> &out)
        {
            out.clear();
            out.reserve(static_cast<size_t>(MAX_VERTS));

            const int lampCount = std::min(static_cast<int>(spotlight.lamps.size()),
                                           static_cast<int>(SPOT_MAX_LAMPS));
            const int drawnLamps = CountDrawnLamps(spotlight, lampCount);
            if (drawnLamps == 0)
            {
                return;
            }
            const float sharedFloor = static_cast<float>(SPOT_VISIBILITY_FLOOR) /
                                      static_cast<float>(drawnLamps);
            const ClipSolve clipSolve = DeriveClip(spotlight.clipArea);

            for (int i = 0; i < lampCount; i++)
            {
                const SpotLight &lamp = spotlight.lamps[static_cast<size_t>(i)];

                LampSolve s{};
                if (!DeriveLamp(lamp, sharedFloor, s))
                {
                    continue;
                }

                // App space is +y down, so a clockwise-increasing angle is just the
                // usual (cos, sin).
                const float rad = lamp.angle * DEG_TO_RAD;
                const LampFrame frame{lamp.position.x, lamp.position.y, std::cos(rad), std::sin(rad)};

                // a0 covers spotlight.frag's near-end fade (at most 2 aperture
                // widths for SPOT_NEAR_FADE <= 2) and the bloom disc behind the
                // lamp, whichever is further.
                StripSpan span{-std::max(2.0f * s.apertureWidth, s.bloomReach),
                               std::max(SolveConeReach(s), s.bloomReach), 0.0f};
                if (lamp.clipped && clipSolve.keepInside)
                {
                    NarrowToClip(frame, clipSolve, span);
                }
                if (span.a1 <= span.a0)
                {
                    continue;
                }

                EmitStrip(s, frame, SampleSupport(s, span), lamp.clipped ? 1.0f : 0.0f, out);
            }
        }
    } // namespace SpotlightStrips
} // namespace EdgeLighting
