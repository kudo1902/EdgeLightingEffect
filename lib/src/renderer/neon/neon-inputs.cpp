#include "renderer/neon/neon-inputs.h"
#include "renderer/neon/neon-passes.h"
#include "renderer/neon/neon-tuning.h"
#include "renderer/neon/neon-geometry.h"
#include "util/geometry-utils.h"
#include "renderer/neon/neon-geometry-glow.h"
#include "renderer/neon/neon-geometry-regions.h"
#include <glm/glm.hpp>
#include <algorithm>

namespace EdgeLighting
{
    namespace
    {
        using namespace NeonGeometry;
        using namespace NeonDetail;

        /// Width of each segment's row in the segment gradient atlas. A segment's
        /// visible span is short and does not wrap, so half the base LUT is enough.
        constexpr int SEGMENT_LUT_WIDTH = 128;

        /// Width of each arc's row in the arc gradient atlas, as SEGMENT_LUT_WIDTH.
        constexpr int ARC_LUT_WIDTH = 128;
    }

    namespace NeonInputs
    {
        void RebuildLoopSamples(NeonRectState &inst, const InstanceConfig &config)
        {
            // Evenly spaced points (by arc length) round the rounded-rect
            // perimeter, for the gather: std140 vec4[N], .xy the position in SCALED
            // px, .zw 0.
            //
            // Only the first `n` entries are written; the shader's loop bound is
            // the same `n`. The spacing is 1/n of the perimeter, so a lower count
            // spreads the samples rather than truncating the walk.
            const float scale = GetClampedResolutionScale(config);
            const int n = GetClampedNumSamples(config);

            LoopSamplesBlockData block = {};
            for (int i = 0; i < n; ++i)
            {
                float t = static_cast<float>(i) / static_cast<float>(n);
                glm::vec2 p = GeometryUtils::GetPointOnRectangle(t, config.geometry) * scale;
                block.samples[i] = glm::vec4(p, 0.0f, 0.0f);
            }
            inst.mLoopSamplesBlock.SetData(&block, sizeof(block));
        }

        void BakeLUTs(NeonRectState &inst, const InstanceConfig &config)
        {
            // All three LUT wrappers re-bake only when the inputs they read have
            // moved, so no dirty flag lives here. The fields an animation rewrites
            // every frame ride the UBOs and never dirty a LUT.
            //
            // A change to the ring's width makes GradientRingLUT SNAP rather than
            // fade: two rings of different length cannot be blended.
            ShowGradientRing(inst, config);
            inst.mSegmentLUT.Bake(config.neon.segmentBoosts, SEGMENT_LUT_WIDTH, MAX_SEGMENT_BOOSTS);
            inst.mArcLUT.Bake(config.neon.arcs, ARC_LUT_WIDTH, MAX_ARCS);
        }

        void ShowGradientRing(NeonRectState &inst, const InstanceConfig &config)
        {
            inst.mGradientLUT.Show(config.neon.colorStops, config.neon.blendSpace, config.neon.gradientLutSize,
                                   config.neon.colorTransition, inst.mClockTime);
        }

        void PackLightBlocks(NeonRectState &inst, const InstanceConfig &config)
        {
            // Packed on EVERY frame, ungated: UniformBuffer::SetData skips an
            // upload whose bytes did not change, where a gate on a list of inputs
            // can miss one. The binding is unconditional too: it is global context
            // state a host can repoint between frames.
            PackLightBlockData(inst, config);
            NeonPasses::BindLightBlocks(inst);
        }

        void PackLightBlockData(NeonRectState &inst, const InstanceConfig &config)
        {
            // The segments as vec4(position, invSigma, boost, hasStops) into the
            // std140 SegmentBlock. An empty vector gives uSegmentCount 0, and both
            // shaders skip the feature.
            const SegmentBlockData segBlock = PackSegmentBlock(config.neon.segmentBoosts);
            inst.mLightBlocks.segment.SetData(&segBlock, sizeof(segBlock));

            // The arcs, with .w the PackArcFlags bitmask: it picks between the
            // winner arc's own atlas row and the base gradient in the shader's
            // winner-take-all branch, and carries the abut bits.
            const ArcBlockData arcBlock = PackArcBlock(config.neon.arcs, GetPerimeter(config));
            inst.mLightBlocks.arc.SetData(&arcBlock, sizeof(arcBlock));
        }

        void SetupGeometry(NeonRectState &inst, const InstanceConfig &config)
        {
            // Size the quad to the lit region, rect plus the glow's margin (
            // @ref GetGlowMargin), so geometry bounds it rather than a discard per
            // fragment. Built in SCALED space, matching the transform and the
            // uniforms.
            const float scale = GetClampedResolutionScale(config);
            const float margin = GetGlowMargin(config, scale, true);

            // Pass 1b's cutoff guard band, in FULL-RES px - see GetCutoffGuardPx.
            // The inner hole below carries it like the outer cap.
            const float cutGuardPx = GetCutoffGuardPx(scale, true);

            // How far past the rect edge the one-sided cut still draws on the side
            // it culls, in FULL-RES px. Mirrors neon.frag's `sideCull` for pass 1b:
            // the guard band the blit reconstructs the cut from, stated in BUFFER
            // px.
            const float sideCullPx = static_cast<float>(BLIT_SIDE_GUARD_PX) / scale;

            // uQuadMargin KEEPS THE UNCAPPED VALUE: it is the distance the shader
            // fades its emission out over, not the rectangle being drawn. A capped
            // margin would put that fade on the lit interior. The rasteriser's own
            // margin (geomMargin below) may be smaller where a cull discards the
            // difference.
            //
            // Notes: docs/design/source-notes.md, "Two margins: the shader's and
            // the rasteriser's".
            inst.mGlowLimits.quadMargin = margin;

            // The edge ring shades at FULL resolution and applies its own masks, so
            // it fades against the margin at scale 1.0, with no guard band. See
            // RenderRingPass.
            inst.mRingLimits.quadMargin = GetGlowMargin(config, 1.0f, false);

            float halfW = config.geometry.width * 0.5f * scale;
            float halfH = config.geometry.height * 0.5f * scale;

            // GlowSide::INSIDE discards every fragment past the rect edge, so cap
            // the geometry there. OUTSIDE's lit region is an annulus, which the
            // hole below handles.
            float geomMargin = margin;
            if (config.neon.glowSide == GlowSide::INSIDE)
            {
                geomMargin = std::min(geomMargin, (sideCullPx + GLOW_EDGE_SAFETY) * scale);
            }
            // No extension for the edge ring: the gather it reads has a pass and a
            // quad of its own (SetupRingGeometry).

            // How far INWARD the glow still reaches, in full-res px. Three bounds,
            // and a fragment has to survive all of them, so the NEAREST wins. A
            // disabled one leaves the sentinel, which collapses the hole below.
            //
            // - GlowSide::OUTSIDE's cut. The shader then ignores the inside cutoff, so
            //   the two are MUTUALLY EXCLUSIVE here too: a min() with the cutoff would
            //   clip the guard band the blit reconstructs the cut from.
            // - The inside cutoff.
            // - The glow's own reach: deeper than GetGlowInnerReach it writes 0. No
            //   guard band on that one, since the texels in the hole are 0 in truth.
            inst.mGlowEmission = GetGlowEmissionBound(config, config.neon.segmentBoosts);
            // NeonBypass::GLOW_HOLE: the sentinel GetGlowInnerReach itself returns
            // when the glow never falls under the level - no hole, the plain quad.
            inst.mGlowInnerReach =
                inst.bypasses(NeonBypass::GLOW_HOLE) ? CUTOFF_DISABLED_SIZE : GetGlowInnerReach(config, scale, inst.mGlowEmission);
            // Where neon.frag may skip a corner arc outright, for pass 1 and for
            // the edge ring. NeonBypass::CORNER_SKIP passes the sentinel
            // GetCornerSkip returns when no distance qualifies, so nothing is
            // skipped.
            const bool skipCorners = !inst.bypasses(NeonBypass::CORNER_SKIP);
            inst.mGlowLimits.cornerSkip =
                skipCorners ? GetCornerSkip(config, scale, inst.mGlowEmission) : CUTOFF_DISABLED_SIZE * scale;
            inst.mRingLimits.cornerSkip =
                skipCorners ? GetCornerSkip(config, 1.0f, inst.mGlowEmission) : CUTOFF_DISABLED_SIZE;
            float innerReach = CUTOFF_DISABLED_SIZE;
            if (config.neon.glowSide == GlowSide::OUTSIDE)
            {
                innerReach = sideCullPx;
            }
            else
            {
                if (config.neon.insideCutoff.enable)
                {
                    // neon.frag discards past the end of the inside fade
                    // (GetCutoffEnd) plus the scaled path's guard band.
                    innerReach = GetCutoffEnd(config.neon.insideCutoff, CUTOFF_FLOOR_PX) + cutGuardPx;
                }
                innerReach = std::min(innerReach, inst.mGlowInnerReach);
            }
            const float innerMargin = (innerReach + GLOW_EDGE_SAFETY) * scale;

            const float ow = halfW + geomMargin;
            const float oh = halfH + geomMargin;

            // The HOLE. What the glow cannot reach is the INWARD parallel curve, a
            // rounded box shrunk by innerMargin with its radius shrunk to match,
            // and the largest axis-aligned rectangle inside that has to clear its
            // corner arcs. Clamped at zero, which absorbs the sentinel and a bound
            // deeper than the rect.
            const float radius = GeometryUtils::GetEffectiveCornerRadius(config.geometry) * scale;
            const float holeRadius = std::max(radius - innerMargin, 0.0f);
            const float cornerInset = holeRadius * CORNER_INSET_FACTOR;
            const float iw = std::max(halfW - innerMargin - cornerInset, 0.0f);
            const float ih = std::max(halfH - innerMargin - cornerInset, 0.0f);

            // The quad in FULL-RES px, for the gather pass's quad to cover - see
            // SetupRingGeometry. A hole exists only when both extents are positive.
            inst.mGlowBounds.outer = glm::vec2(ow, oh) / scale;
            inst.mGlowBounds.hole = (iw > 0.0f && ih > 0.0f) ? glm::vec2(iw, ih) / scale : glm::vec2(0.0f);

            // No hole to cut: the plain quad. EITHER extent at 0, not both: the
            // glow's own reach routinely lands between the two half-extents (as it
            // does at the defaults), and strips with no hole between them save no
            // fill.
            if (iw <= 0.0f || ih <= 0.0f)
            {
                float l = -ow;
                float r = ow;
                float b = -oh;
                float t = oh;

                // clang-format off
                float quad[] = {
                    l, t, l, b, r, b,
                    l, t, r, b, r, t,
                };
                // clang-format on
                inst.mGlowMesh.Upload(quad, sizeof(quad) / sizeof(float));
                return;
            }

            // Four strips that TILE the ring without overlapping: top and bottom
            // full width, left and right only across the hole's height. The pass
            // composites premultiplied-over, so a fragment covered twice would
            // blend twice.
            // clang-format off
            float verts[] = {
                // top band: y in [ih, oh]
                -ow, oh,  -ow, ih,   ow, ih,
                -ow, oh,   ow, ih,   ow, oh,
                // bottom band: y in [-oh, -ih]
                -ow, -ih,  -ow, -oh,   ow, -oh,
                -ow, -ih,   ow, -oh,   ow, -ih,
                // left band: x in [-ow, -iw], across the hole only
                -ow, ih,  -ow, -ih,  -iw, -ih,
                -ow, ih,  -iw, -ih,  -iw,  ih,
                // right band: x in [iw, ow], across the hole only
                 iw, ih,   iw, -ih,   ow, -ih,
                 iw, ih,   ow, -ih,   ow,  ih,
            };
            // clang-format on

            // GL_DYNAMIC_DRAW: an animation of the intensity or the glow rebuilds
            // this quad EVERY FRAME. Still glBufferData and not glBufferSubData, so
            // the driver can orphan the old store instead of syncing on it.
            inst.mGlowMesh.Upload(verts, sizeof(verts) / sizeof(float));
        }

        void SetupFillGeometry(NeonRectState &inst, const InstanceConfig &config)
        {
            // Bound the opaque fill with geometry, as @ref SetupGeometry bounds the
            // glow: black-rect.frag discards everything outside the band, but a
            // discarded fragment costs nearly what a kept one does. FULL-RES and
            // unscaled, since the fill draws on the caller's framebuffer.
            //
            // A fill that covers the viewport needs no geometry: RenderFillPass
            // clears instead, and asks the same @ref FillsWholeViewport. NONE never
            // reaches the pass.
            const OpaqueMode mode = config.neon.opaqueMode;
            if (mode == OpaqueMode::NONE || FillsWholeViewport(config.neon))
            {
                inst.mFillMesh.count = 0;
                return;
            }

            // How far the fill's coverage can run past each side of the rect edge:
            // to the END of that side's feather (GetCutoffEnd), whose floor is
            // black-rect.frag's `aa`, a nominal ONE pixel. SAFETY covers what the
            // CPU cannot see of `aa` (~1.4 px on a diagonal) plus rounding.
            // Covering a few px too many is free; too few would clip the feather.
            constexpr float FILL_EDGE_SAFETY = 3.0f;
            constexpr float FILL_SOFT_FLOOR_PX = 1.0f;
            const Cutoff &fillIn = config.neon.opaqueInsideCutoff;
            const Cutoff &fillOut = config.neon.opaqueOutsideCutoff;

            // Per mode, how far the band extends either side of the rect edge. A
            // side the mode does not fill still gets FILL_EDGE_SAFETY, because the
            // edge's own AA ramp straddles it. A DISABLED cutoff arrives as the
            // huge CUTOFF_DISABLED_SIZE sentinel: outward the cap below bounds it,
            // inward it collapses the hole.
            float outerMargin = FILL_EDGE_SAFETY;
            float innerMargin = FILL_EDGE_SAFETY;
            if (mode == OpaqueMode::OUTSIDE || mode == OpaqueMode::BOTH)
            {
                outerMargin = GetCutoffEnd(fillOut, FILL_SOFT_FLOOR_PX) + FILL_EDGE_SAFETY;
            }
            if (mode == OpaqueMode::INSIDE || mode == OpaqueMode::BOTH)
            {
                innerMargin = GetCutoffEnd(fillIn, FILL_SOFT_FLOOR_PX) + FILL_EDGE_SAFETY;
            }

            // Cap on how far OUTWARD the ring may run, in full-res px, so a
            // disabled outside cutoff does not ship vertices at ~1e6 px, outside
            // any guard band. Safe because this geometry is only a conservative
            // bound: the shader still gets the true sentinel, and 65536 px clears
            // any legal viewport (GL_MAX_VIEWPORT_DIMS is at most 32768) from any
            // rect inside it, with no viewport to consult here. Inward the sentinel
            // never reaches a vertex.
            constexpr float FILL_MAX_OUTER_MARGIN = 65536.0f;
            outerMargin = std::min(outerMargin, FILL_MAX_OUTER_MARGIN);

            const float halfW = config.geometry.width * 0.5f;
            const float halfH = config.geometry.height * 0.5f;
            const float radius = GeometryUtils::GetEffectiveCornerRadius(config.geometry);

            // OUTER edge: the outward parallel curve of a rounded box at distance m
            // is a rounded box grown by m on each half-extent, so this bound is
            // exact.
            const float ow = halfW + outerMargin;
            const float oh = halfH + outerMargin;

            // HOLE: the largest axis-aligned rectangle inside the INWARD parallel
            // curve. It has to clear the corner arc, which pulls each half-extent
            // in by r - r/sqrt(2); cut square, it takes a wedge out of each corner
            // of the band.
            const float holeRadius = std::max(radius - innerMargin, 0.0f);
            const float cornerInset = holeRadius * CORNER_INSET_FACTOR;
            // Clamped at zero: an inside cutoff deeper than the rect, or a disabled
            // one, collapses the hole and the ring becomes a filled quad.
            const float iw = std::max(halfW - innerMargin - cornerInset, 0.0f);
            const float ih = std::max(halfH - innerMargin - cornerInset, 0.0f);

            // Four quads that TILE the ring without overlapping, as in
            // SetupGeometry. With the hole collapsed, top and bottom meet at y = 0
            // and the side quads are degenerate: the filled quad.
            // clang-format off
            const float verts[] = {
                // top band: y in [ih, oh]
                -ow, oh,  -ow, ih,   ow, ih,
                -ow, oh,   ow, ih,   ow, oh,
                // bottom band: y in [-oh, -ih]
                -ow, -ih,  -ow, -oh,   ow, -oh,
                -ow, -ih,   ow, -oh,   ow, -ih,
                // left band: x in [-ow, -iw], across the hole only
                -ow, ih,  -ow, -ih,  -iw, -ih,
                -ow, ih,  -iw, -ih,  -iw,  ih,
                // right band: x in [iw, ow], across the hole only
                 iw, ih,   iw, -ih,   ow, -ih,
                 iw, ih,   ow, -ih,   ow,  ih,
            };
            // clang-format on

            // GL_DYNAMIC_DRAW and no SetAttribPointer, as in @ref SetupGeometry.
            inst.mFillMesh.Upload(verts, sizeof(verts) / sizeof(float));
        }

        void SetupRingGeometry(NeonRectState &inst, const InstanceConfig &config)
        {
            const float scale = GetClampedResolutionScale(config);
            const float halfW = config.geometry.width * 0.5f;
            const float halfH = config.geometry.height * 0.5f;
            const float radius = GeometryUtils::GetEffectiveCornerRadius(config.geometry);

            // The RING: GetRingWidth either side of the edge, clipped to the lit
            // band (see GetRingExtent). OUTER box and HOLE as in SetupFillGeometry.
            // It over-covers its band near the corners, and those pixels are shaded
            // at full resolution, which is exact.
            const EdgeExtent ring = GetRingExtent(config, scale);
            const glm::vec2 ringOuter = GetCircumscribedBox(halfW, halfH, ring.out);
            const glm::vec2 ringHole = GetInscribedBox(halfW, halfH, radius, -ring.in);
            inst.mRingBounds = Annulus{ringOuter, ringHole};

            // The BLIT: everything outside the ring that can still be non-zero. Two
            // bounds, each exact:
            //
            //   - The lit band (@ref GetLitExtent): past it the blit's own cut and
            //     cutoff masks are exactly 0.
            //   - The glow's fade: past quadMargin, and inward past mGlowInnerReach,
            //     every texel is 0, so a pixel whose bilinear footprint
            //     (FOOTPRINT_TEXELS, plus a pixel) lies out there composites 0.
            //
            // Never inside the ring's own boxes, so the two arrays still tile.
            const EdgeExtent lit = GetLitExtent(config);
            const float glowBound = (inst.mGlowLimits.quadMargin + FOOTPRINT_TEXELS) / scale + 1.0f;
            const float glowInnerBound = inst.mGlowInnerReach + FOOTPRINT_TEXELS / scale + 1.0f;
            const float blitOut = std::max(ring.out, std::min(glowBound, lit.out + LIT_EDGE_SAFETY));
            const float blitIn = std::max(ring.in, std::min(glowInnerBound, lit.in + LIT_EDGE_SAFETY));
            const glm::vec2 blitOuter = GetCircumscribedBox(halfW, halfH, blitOut);
            const glm::vec2 blitHole = GetInscribedBox(halfW, halfH, radius, -blitIn);

            // THE PARTITION. Both arrays are emitted from the SAME floats: the
            // ring's outer box is the blit's outer band's inner edge, and the
            // ring's hole is the blit's inner band's outer edge. Identical edges
            // rasterise identically, and the fill rule gives a pixel centred on one
            // to one side only, so every pixel is drawn by exactly one of the two.
            // Both composite premultiplied-over, so built from separately computed
            // values they would blend some pixels twice.
            std::vector<float> ringVerts;
            ringVerts.reserve(48);
            PushAnnulus(ringVerts, ringOuter, ringHole);

            std::vector<float> blitVerts;
            blitVerts.reserve(96);
            PushAnnulus(blitVerts, blitOuter, ringOuter); // outside the ring
            PushAnnulus(blitVerts, ringHole, blitHole);   // inside it
            inst.mBlitBounds = Annulus{blitOuter, blitHole};

            // A summed frame's ring: a pixel wider each way, the predicate in the
            // shader deciding which pixels are its own.
            std::vector<float> batchRingVerts;
            batchRingVerts.reserve(48);
            if (ringOuter.x > 0.0f && ringOuter.y > 0.0f)
            {
                PushAnnulus(batchRingVerts, ringOuter + glm::vec2(1.0f),
                            glm::max(ringHole - glm::vec2(1.0f), glm::vec2(0.0f)));
            }
            inst.mBatchRingMesh.Upload(batchRingVerts.data(), batchRingVerts.size());

            // The GATHER pass's area, in pass 1's SCALED space: the union of pass
            // 1's quad and the ring's annulus, grown at both edges by the gather's
            // bilinear footprint. Drawn with no culls, so every texel either can
            // touch holds a real gather.
            const float gatherPad = FOOTPRINT_TEXELS / GetGatherScale(config, scale) + 1.0f;
            const glm::vec2 gatherOuter = glm::max(inst.mGlowBounds.outer, ringOuter) + glm::vec2(gatherPad);
            const glm::vec2 holeBoth = glm::min(inst.mGlowBounds.hole, ringHole);
            const glm::vec2 gatherHole = (holeBoth.x > 0.0f && holeBoth.y > 0.0f)
                                             ? glm::max(holeBoth - glm::vec2(gatherPad), glm::vec2(0.0f))
                                             : glm::vec2(0.0f);
            std::vector<float> gatherVerts;
            gatherVerts.reserve(48);
            PushAnnulus(gatherVerts, gatherOuter * scale, gatherHole * scale);
            inst.mGatherBounds = Annulus{gatherOuter, gatherHole};

            // GL_DYNAMIC_DRAW and no SetAttribPointer, as in SetupGeometry.
            inst.mGatherMesh.Upload(gatherVerts.data(), gatherVerts.size());
            inst.mRingMesh.Upload(ringVerts.data(), ringVerts.size());
            inst.mBlitMesh.Upload(blitVerts.data(), blitVerts.size());
        }
    } // namespace NeonInputs
}
