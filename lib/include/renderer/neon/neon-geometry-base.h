#ifndef _NEON_GEOMETRY_BASE_H_
#define _NEON_GEOMETRY_BASE_H_

// The rules every other NeonGeometry header derives from: where a cutoff's
// fade starts and ends (the shaders' own rule, mirrored), the safety margins
// on the bounds built from them, whether the opaque fill covers the viewport,
// and the clamps on the resolution scale and the sample count that every pass
// must read the same way. Also names NeonDetail's value types unqualified for
// the rest of the family.

#include "renderer/neon/neon-instance.h"
#include "renderer/neon/neon-tuning.h"
#include "util/geometry-utils.h"
#include <glm/glm.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace EdgeLighting
{
    namespace NeonGeometry
    {
        // The value types neon-rect-types.h declares, unqualified for the family.
        using NeonDetail::Annulus;
        using NeonDetail::BufferRegion;
        using NeonDetail::RingFieldLayout;
        using NeonDetail::ReducedLayout;
        using NeonDetail::GlowCoverLayout;
        using NeonDetail::UVMap;

        /// The size a disabled cutoff is handed to the shaders as, px: so large that
        /// their masks do nothing on any real geometry.
        inline constexpr float CUTOFF_DISABLED_SIZE = 1.0e6f;

        /// The distance the shaders take as uInsideCutoff / uOutsideCutoff, for the
        /// glow and the fill alike: @c Cutoff::size, where the fade starts (solid up to
        /// @c size, gone by @c size + @c softness).
        /// @return @c c.size, or @ref CUTOFF_DISABLED_SIZE when @p c is disabled.
        inline float GetCutoffSize(const Cutoff &c)
        {
            return c.enable ? c.size : CUTOFF_DISABLED_SIZE;
        }

        /// The distance where a cutoff's fade ends and the layer is gone, for a shader
        /// that floors the fade's width at @p floorPx. Every CPU bound derived from a
        /// cutoff asks this, so the geometry follows the shaders' own rule: the fade's
        /// midpoint is @c size + softness/2, and the floored width is laid
        /// symmetrically about it.
        ///
        /// @p floorPx is nominal: where the shader floors at fwidth(d) it is 1 px on a
        /// straight edge and up to 1.41 on a diagonal, so callers add slack.
        inline float GetCutoffEnd(const Cutoff &c, float floorPx)
        {
            const float softness = std::max(c.softness, 0.0f);
            return c.enable ? c.size + 0.5f * softness + 0.5f * std::max(softness, floorPx)
                            : CUTOFF_DISABLED_SIZE;
        }

        /// Slack, in full-res px, on the bounds @ref NeonInputs::SetupGeometry derives
        /// for the glow quad's inner hole and for its outer edge under
        /// GlowSide::INSIDE. They assume a one-pixel fwidth where the shader's is up to
        /// 1.41. Err outward: extra fragments shade to 0, too few clip the glow.
        ///
        /// Not applied to the outside-cutoff cap, which has its own +1 px: that value
        /// also feeds the shader's fadeStart floor through uQuadMargin.
        inline constexpr float GLOW_EDGE_SAFETY = 3.0f;

        /// Whether this config's opaque fill covers every pixel at coverage 1, so that
        /// a clear can stand in for the shaded draw: ALL, and also BOTH with neither of
        /// the fill's own cutoffs enabled, which is the state a host reaches by just
        /// selecting BOTH. The glow's cutoffs play no part.
        ///
        /// Not normalised into the stored config: a host that sets BOTH reads BOTH
        /// back. The geometry build and the draw both ask this, so they agree.
        inline bool FillsWholeViewport(const NeonRectConfig &neon)
        {
            return neon.opaqueMode == OpaqueMode::ALL ||
                   (neon.opaqueMode == OpaqueMode::BOTH &&
                    !neon.opaqueInsideCutoff.enable && !neon.opaqueOutsideCutoff.enable);
        }

        /// Smallest resolution scale the passes honour: keeps the shader's
        /// `constant * uResolutionScale` conversions away from zero, where its feather
        /// and gate divisions would blow up.
        inline constexpr float MIN_RESOLUTION_SCALE = 1.0e-3f;

        /// @c NeonConfig::resolutionScale clamped to what the passes honour. Read the
        /// scale through this, never off the config. Above 1.0 is refused, not
        /// supersampled.
        inline float GetClampedResolutionScale(const InstanceConfig &config)
        {
            return std::clamp(config.neon.resolutionScale, MIN_RESOLUTION_SCALE, 1.0f);
        }

        /// @c NeonRectConfig::numSamples clamped to [1, NEON_MAX_LOOP_SAMPLES]. The
        /// emission pre-pass and the gather must be handed the same value: texel i of
        /// the table is sample i of the loop.
        inline int GetClampedNumSamples(const InstanceConfig &config)
        {
            return std::clamp(config.neon.numSamples, 1, int(NEON_MAX_LOOP_SAMPLES));
        }

        /// Floor, in full-res px, under every glow cutoff ramp's width: neon.frag's
        /// softFloor, one destination pixel at every scale, since the blit draws the
        /// masks at full resolution. Without it the quad's edge lands inside the
        /// feather and shows as a rectangular seam.
        ///
        /// Nominal: the shader's is fwidth(d), up to 1.41 on a diagonal. The safety
        /// margins of the outer cap and the inner hole absorb the difference.
        inline constexpr float CUTOFF_FLOOR_PX = 1.0f;

        /// How far past the end of a cutoff's ramp neon.frag still draws, in full-res
        /// px: its `cutGuard`. For pass 1b, whose masks the blit applies
        /// (@p blitOwnsCut), the guard band the blit rebuilds the boundary from, stated
        /// in buffer px; 0 for the edge ring. The outer cap and the inner hole both
        /// need it, or the quad clips texels the blit reads.
        inline float GetCutoffGuardPx(float scale, bool blitOwnsCut)
        {
            return blitOwnsCut ? (static_cast<float>(BLIT_CUTOFF_GUARD_PX) / scale) : 0.0f;
        }
    }
}

#endif // _NEON_GEOMETRY_BASE_H_
