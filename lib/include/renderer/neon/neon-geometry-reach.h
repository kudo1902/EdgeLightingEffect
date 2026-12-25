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
    }
}

#endif // _NEON_GEOMETRY_REACH_H_
