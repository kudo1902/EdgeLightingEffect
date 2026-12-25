#ifndef _NEON_GEOMETRY_H_
#define _NEON_GEOMETRY_H_

// The neon's pure CPU helpers. No GL call, so a CPU test can hold them. Three files:
// this one, the rules the others derive from, the light blocks and the per-frame
// predicates; neon-geometry-glow.h, how far the light reaches; and
// neon-geometry-regions.h, where the buffers sit and what the quads cover.

#include "renderer/neon/neon-rect-types.h"
#include "renderer/neon/neon-tuning.h"
#include "util/geometry-utils.h"
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace EdgeLighting
{
    namespace NeonGeometry
    {
        // --- Rules every helper shares -----------------------------------------
        // The rules every other NeonGeometry header derives from: where a cutoff's
        // fade starts and ends (the shaders' own rule, mirrored), the safety margins
        // on the bounds built from them, whether the opaque fill covers the viewport,
        // and the clamps on the resolution scale and the sample count that every pass
        // must read the same way. Also names NeonDetail's value types unqualified for
        // the rest of the family.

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

        // --- Light blocks ------------------------------------------------------
        // The CPU mirrors of the neon's std140 light blocks (SegmentBlock,
        // LoopSamplesBlock, ArcBlock) and the functions that pack them, the arcs'
        // abutment flags included. The layout must match the GLSL to the byte, which
        // the static_asserts below pin.

        /// CPU mirror of the std140 `SegmentBlock`.
        typedef struct SegmentBlockData
        {
            int32_t count;                          ///< uSegmentCount: how many entries the shaders read.
            float pad[3];                           ///< std140 padding of the int to 16 bytes.
            glm::vec4 segments[MAX_SEGMENT_BOOSTS]; ///< (position, 1 / sigma, boost, own stops) each.
        } SegmentBlockData;

        static_assert(sizeof(SegmentBlockData) == 16 + 16 * MAX_SEGMENT_BOOSTS,
                      "SegmentBlockData must match the shader's std140 layout");

        /// CPU mirror of the std140 `LoopSamplesBlock`, whose vec2 elements have a
        /// 16-byte stride: .xy holds the position.
        typedef struct LoopSamplesBlockData
        {
            glm::vec4 samples[NEON_MAX_LOOP_SAMPLES];
        } LoopSamplesBlockData;

        static_assert(sizeof(LoopSamplesBlockData) == 16 * NEON_MAX_LOOP_SAMPLES,
                      "LoopSamplesBlockData must match the shader's std140 layout");

        /// CPU mirror of the std140 `ArcBlock`.
        typedef struct ArcBlockData
        {
            int32_t count;            ///< uArcCount: how many entries the shaders read.
            float pad[3];             ///< std140 padding of the int to 16 bytes.
            glm::vec4 arcs[MAX_ARCS]; ///< (start, length, intensity, flags) each; see PackArcBlock.
        } ArcBlockData;

        static_assert(sizeof(ArcBlockData) == 16 + 16 * MAX_ARCS,
                      "ArcBlockData must match the shader's std140 layout");

        /// Packs @c uArcs[].w for arc @p i: bit 0 = it has its own colour stops; bits
        /// 1-8 how far another arc abuts its start and bits 9 and up its end, each
        /// quantised to 0..255 (255 = fully abutting).
        ///
        /// An endpoint's abutment slides its feather from inward (free) to outward
        /// (abutting) in the shaders' @c arcCoverContinuous, so arcs that tile the ring
        /// show no notch and a lone arc lights nothing past its own ends. It is 1 where
        /// another arc covers the perimeter just beside the endpoint and falls to 0
        /// over a feather's width of gap; a hard flip would make a growing arc's tip
        /// jump as it touches the next.
        ///
        /// Only the first @p count entries of @p arcs reach the shader, so only they
        /// abut. @p perimeter is the outline's length in px.
        inline float PackArcFlags(const std::vector<Arc> &arcs, int i, int count, float perimeter)
        {
            // Slack for float round trips, as a perimeter fraction.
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
                // The shader skips a dark arc, so it takes over no endpoint.
                if (o.length <= 0.0f || o.intensity <= 0.0f)
                {
                    continue;
                }
                // Where a.start falls within o, measured forward from o.start.
                float rTail = a.start - o.start;
                rTail -= std::floor(rTail);
                // Covered just before a.start: past o's start (two arcs may share a start) and
                // no further than its end.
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
                // Where a's end falls within o. Covered just after it when inside o but not on
                // o's own end.
                float rHead = end - o.start;
                rHead -= std::floor(rHead);
                // An end a float ulp short of o.start wraps to ~1: take it as ~0.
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

        /// The std140 SegmentBlock for @p segments: (position, invSigma, boost,
        /// hasStops) each. The upload and the coverage table's dirty pieces both use
        /// it, so they describe one block.
        inline SegmentBlockData PackSegmentBlock(const std::vector<SegmentBoost> &segments)
        {
            SegmentBlockData block = {};
            const int count = std::min(static_cast<int>(segments.size()), int(MAX_SEGMENT_BOOSTS));
            block.count = count;
            for (int i = 0; i < count; ++i)
            {
                const SegmentBoost &seg = segments[i];
                const float invSigma = 1.0f / std::max(seg.length * 0.5f, 1e-3f);
                // Set, the shader reads row i of the segment atlas; else the base gradient.
                const float hasStops = seg.colorStops.empty() ? 0.0f : 1.0f;
                block.segments[i] = glm::vec4(seg.position, invSigma, seg.boost, hasStops);
            }
            return block;
        }

        /// The std140 ArcBlock for @p arcs: (start, length, intensity,
        /// @ref PackArcFlags) each. Shared as PackSegmentBlock is.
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

        // --- Predicates --------------------------------------------------------
        // Per-frame decisions on a config: the drawn corner radius and perimeter,
        // whether the coverage table or the perimeter position is read at all, whether
        // the shading factors into a field, and the scale the gather runs at. Each
        // predicate is the ONE test both the CPU schedule and the shader's uniform
        // take, so the two cannot disagree.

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
    } // namespace NeonGeometry
} // namespace EdgeLighting

#endif // _NEON_GEOMETRY_H_
