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

        /// Slack, in full-res px, on the bounds @ref NeonInputs::SetupGeometry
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
        /// as FILL_EDGE_SAFETY does in @ref NeonInputs::SetupFillGeometry.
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
        /// 1 at every fragment. @ref NeonInputs::SetupFillGeometry independently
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

        /// Smallest resolution scale the passes will honour. Not a taste
        /// judgement about how blurry is too blurry - it keeps the scaled
        /// buffer at least a pixel in each axis and keeps the shader's
        /// `constant * uResolutionScale` conversions away from zero, where the
        /// feather and gate divisions would blow up.
        inline constexpr float MIN_RESOLUTION_SCALE = 1.0e-3f;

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
    }
}

#endif // _NEON_GEOMETRY_BASE_H_
