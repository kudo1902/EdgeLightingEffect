#ifndef _NEON_GEOMETRY_REACH_H_
#define _NEON_GEOMETRY_REACH_H_

// How far the neon's light reaches from its line, in full-res px: the
// filament's extent, the edge ring's half-width, the glow's reach and the
// glow quad's margin past it. The ring and the quad are sized from these, so
// each mirrors the shader term it bounds.

#include "renderer/neon/neon-geometry-base.h"

namespace EdgeLighting
{
    namespace NeonGeometry
    {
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
        /// sizes itself from the full-res one (@ref NeonInputs::SetupRingGeometry).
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
        /// footprint. The calibration is in docs/design/tuning-notes.md,
        /// "Edge ring width".
        ///
        /// Asked by @ref NeonInputs::SetupRingGeometry to build the ring (and,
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
        /// of @p scale: the margin @ref NeonInputs::SetupGeometry builds the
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
    }
}

#endif // _NEON_GEOMETRY_REACH_H_
