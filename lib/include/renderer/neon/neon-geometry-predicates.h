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
        /// the inputs PackLightBlockData packs - the segments and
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
    }
}

#endif // _NEON_GEOMETRY_PREDICATES_H_
