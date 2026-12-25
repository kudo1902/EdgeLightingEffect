#ifndef _NEON_GEOMETRY_PREDICATES_H_
#define _NEON_GEOMETRY_PREDICATES_H_

// Per-frame decisions on a config: the drawn corner radius and perimeter,
// whether the coverage table or the perimeter position is read at all, whether
// the shading factors into a field, and the scale the gather runs at. Each
// predicate is the ONE test both the CPU schedule and the shader's uniform
// take, so the two cannot disagree.

#include "renderer/neon/neon-geometry-base.h"
#include <glm/gtc/constants.hpp>

namespace EdgeLighting
{
    namespace NeonGeometry
    {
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

        /// Whether no neon.frag program reads the glow coverage table this frame: one
        /// arc over the whole ring and no segments, where every piece's coverage is the
        /// gathered one. The bake is then skipped too.
        ///
        /// The only test of it: the shader takes it as uUniformCover, so the skipped
        /// bake and the skipped reads cannot disagree. Its threshold sits a hair above
        /// arcCoverContinuous's full-ring 1 - 1e-6, so a length between the two takes
        /// the exact path.
        inline bool IsGlowCoverUnread(const std::vector<SegmentBoost> &segments, const InstanceConfig &config)
        {
            return segments.empty() && config.neon.arcs.size() == 1 &&
                   config.neon.arcs[0].length >= 1.0f - 5e-7f;
        }

        /// Whether no neon.frag program reads the fragment's perimeter position
        /// (uPerimeterUnread): no segments, every lit arc over the whole ring and
        /// without stops, and a gradient ring opaque at every texel as uploaded
        /// (@p ringOpaque). The shader then skips the filament's walk over the
        /// outline's pieces and the alpha read, within 1 level (`neon-scale-check
        /// mirrors`, `NeonBypass::PERIMETER_UNREAD`).
        ///
        /// Must stay at least as strict as every reader of the position in the shader:
        /// it tests the arcs the block packs and skips dark ones as the shader does.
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
        /// col * Fa + segColHue * Fs with only the two gathered hues moving with time,
        /// which both fields rest on. Not under a rotating hue over a ring that is not
        /// opaque as uploaded (@p ringOpaque): time then moves an alpha the shader
        /// reads pointwise.
        inline bool IsShadingFactorable(const InstanceConfig &config, bool ringOpaque)
        {
            const bool rotating = config.neon.hueRotationRate != 0.0f;
            return config.neon.enable && (!rotating || ringOpaque);
        }

        /// Whether the glow's field (pass 1f) and its composite (pass 1c) serve this
        /// config: @ref IsShadingFactorable, and a frame left to save. Pass 1b is
        /// skipped already when nothing moved, so those are the frames of a rotating
        /// hue and (@p intensityMoving) of an intensity animation. The cut and the
        /// cutoffs are no bar: the blit applies them.
        inline bool IsFieldEligible(const InstanceConfig &config, bool ringOpaque, bool intensityMoving)
        {
            return IsShadingFactorable(config, ringOpaque) &&
                   (config.neon.hueRotationRate != 0.0f || intensityMoving);
        }

        /// Whether the edge ring's field (pass 1r) and composite (pass 2r) serve this
        /// config. No motion is needed: the ring is shaded on every frame. Its cut and
        /// cutoffs come after its tone map, so the composite applies them itself.
        inline bool IsRingFieldEligible(const InstanceConfig &config, bool ringOpaque)
        {
            return IsShadingFactorable(config, ringOpaque);
        }

        /// The scale the gather runs at: as coarse as its own smoothness allows, never
        /// finer than @p scale or GATHER_MAX_SCALE.
        ///
        /// Its outputs are Lorentzian-weighted means over the perimeter whose kernel is
        /// nowhere narrower than kc = perimeter * COLOR_BLEND_PERIM_FRAC, so
        /// GATHER_TEXELS_PER_KERNEL texels per kc carry them through a bilinear read.
        /// The loop, most of the neon's cost, then runs on that coarse grid. Floored at
        /// GATHER_MIN_SCALE for very large rects.
        inline float GetGatherScale(const InstanceConfig &config, float scale)
        {
            const float kc = std::max(GetPerimeter(config) * static_cast<float>(COLOR_BLEND_PERIM_FRAC),
                                      static_cast<float>(EMISSION_MIN_WIDTH));
            const float floorScale = std::min(static_cast<float>(GATHER_MIN_SCALE), scale);
            const float ceilScale = std::min(static_cast<float>(GATHER_MAX_SCALE), scale);
            return std::clamp(static_cast<float>(GATHER_TEXELS_PER_KERNEL) / kc, floorScale, ceilScale);
        }
    }
}

#endif // _NEON_GEOMETRY_PREDICATES_H_
