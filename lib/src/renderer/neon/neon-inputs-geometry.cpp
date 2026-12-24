#include "renderer/neon/neon-inputs.h"
#include "renderer/neon/neon-batch-cells.h"
#include "renderer/neon/neon-formats.h"
#include "renderer/neon/neon-passes.h"
#include "renderer/neon/neon-rect-block.h"
#include "renderer/neon/neon-tuning.h"
#include "renderer/neon/mesh-upload.h"
#include "renderer/neon/neon-geometry.h"
#include "renderer/neon/neon-glow-cover-layout.h"
#include "animation/clock.h"
#include "buffer/format-tier-walk.h"
#include "util/geometry-utils.h"
#include "shaders.h"
#include "util/log-util.h"
#include "gl/gl-utils.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <cstdint>

namespace EdgeLighting
{
    namespace
    {
        using namespace NeonGeometry;
        using namespace NeonDetail;
    }

    namespace NeonInputs
    {
        void SetupGeometry(NeonRectState &inst, const InstanceConfig &config)
        {
            // Size the quad to cover the lit region: rect + the glow's margin, so
            // geometry bounds the far region instead of a per-fragment discard
            // (tiler-friendly). The margin - glow reach, the filament floor under
            // it and the outside-cutoff cap over it - is @ref GetGlowMargin, which
            // the edge ring also asks for at scale 1.0. See there for each term.
            //
            // The whole quad is built in SCALED space, matching the transform and
            // the uniforms Render uploads. At resolutionScale 1.0 the factor is
            // identity and every expression below is its full-res form.
            const float scale = GetClampedResolutionScale(config);
            const float margin = GetGlowMargin(config, scale, true);

            // Pass 1b's cutoff guard band, in FULL-RES px - see GetCutoffGuardPx.
            // The inner hole below carries it like the outer cap.
            const float cutGuardPx = GetCutoffGuardPx(scale, true);

            // How far past the rect edge the one-sided cut still draws, on the side
            // it culls, in FULL-RES px. Mirrors neon.frag's `sideCull` for pass 1b,
            // whose cut the blit applies: the guard band the blit reconstructs the
            // cut from, which is stated in BUFFER px and so divides back out.
            const float sideCullPx = static_cast<float>(BLIT_SIDE_GUARD_PX) / scale;

            // uQuadMargin KEEPS THE UNCAPPED VALUE. It is not a description of the
            // rectangle being drawn; it is the distance the shader fades its
            // emission out over, and neon.frag's quad-edge fade is written against
            // the margin the GLOW needs, not the one the rasteriser gets. Feeding
            // it a capped margin puts the fade's ramp a few px from the rect edge,
            // where it lands on the lit interior and erases it - measured on a
            // 300x200 rect at glowRadius 40, glowSide INSIDE: the glow survived to
            // 11 px inside the edge and was flat black from 13 px in, 48131 pixels
            // of interior gone. GetGlowMargin's outside-cutoff cap has the same shape and
            // is safe only where the cutoff's own mask HAS taken that region to
            // zero - which is why it is now skipped on the side glowSide culls,
            // where the shader neutralises that mask and nothing takes it to zero.
            //
            // So the two margins are separated: the shader is told what the glow
            // does, the rasteriser is told what to cover. They agree except where a
            // cull makes the second one smaller, and where they disagree the
            // fragments that go missing are ones the shader discards anyway.
            inst.mGlowLimits.quadMargin = margin;

            // The edge ring shades at FULL resolution and applies its own masks,
            // so it fades against the margin at scale 1.0 with no guard band,
            // rather than this one - which carries the Nyquist-widened filament
            // and the guard. See RenderRingPass.
            inst.mRingLimits.quadMargin = GetGlowMargin(config, 1.0f, false);

            float halfW = config.geometry.width * 0.5f * scale;
            float halfH = config.geometry.height * 0.5f * scale;

            // GlowSide::INSIDE discards every fragment past the rect edge, so the
            // entire exterior margin is rasterised and thrown away - at glowRadius
            // 20 on a 900x600 rect that is 1248 px of quad per side, shaded and
            // discarded, for a lit region that stops at the edge.
            //
            // This is the same move @ref SetupGeometry already makes for an outside
            // cutoff, one step further: that one caps the margin the shader sees
            // too, this one caps only the geometry. The comment at the discards in
            // neon.frag used to say the one-sided cuts "cull a useful half-band the
            // quad can't express" - true of OUTSIDE, whose lit region is an
            // annulus, and false of INSIDE, whose lit region is exactly a quad.
            // OUTSIDE is handled by the hole below instead.
            float geomMargin = margin;
            if (config.neon.glowSide == GlowSide::INSIDE)
            {
                geomMargin = std::min(geomMargin, (sideCullPx + GLOW_EDGE_SAFETY) * scale);
            }
            // No extension for the edge ring. Pass 1 used to write the gather the
            // ring reads, so its quad had to reach the ring's outer edge; the
            // gather now has a pass of its own whose quad covers both
            // (SetupRingGeometry), and pass 1 writes colour only, which nothing
            // reads past uQuadMargin. So the quad is sized by the glow alone.

            // How far INWARD the glow still reaches, in full-res px. The quad has
            // no hole, so until now nothing that bounds the emission from the
            // inside bought any fill rate at all - the interior was rasterised in
            // full and discarded a fragment at a time. Two settings do bound it,
            // they are independent discards in the shader, and a fragment has to
            // survive both, so the reach is the NEARER of the two.
            //
            // A disabled bound contributes nothing and leaves the sentinel, which
            // collapses the hole below and gives back the plain quad - so every
            // config that lights its own interior is untouched.
            // MUTUALLY EXCLUSIVE, mirroring the cutoff neutralisation in neon.frag:
            // under GlowSide::OUTSIDE the inside cutoff is subsumed by the cut and
            // the shader ignores it, so taking a min() with it here would be worse
            // than pointless. It would shrink the hole to the cutoff's reach while
            // the shader still lights out to the guard band, and the quad would
            // clip what the blit reconstructs the cut from - the same dark seam by
            // a second route. With insideCutoff size 0 at scale 0.25 that put the
            // hole at 1.25 buffer px against a 2.0 px guard.
            //
            // A THIRD bound, which needs no setting at all: the glow's own reach.
            // Deeper than GetGlowInnerReach the glow writes 0 whatever the
            // cutoffs say, so a rect larger than twice that has an interior the
            // quad never needed - on a screen-sized rect, most of the frame. It
            // ANDs with the inside cutoff like the two discards do, so it is a
            // min() with it; under OUTSIDE the cut is nearer than either. No
            // guard band on this one, unlike the cutoff's: the blit only needs
            // lit texels past a boundary it applies a mask at, and the texels in
            // this hole are 0 in truth as well as in the cleared buffer. The
            // default 800 x 600 rect, and the demo's half-viewport one, are
            // smaller than twice it at the default glow, so both still draw the
            // plain quad.
            inst.mGlowEmission = GetGlowEmissionBound(config, config.neon.segmentBoosts);
            // NeonBypass::GLOW_HOLE: the sentinel GetGlowInnerReach itself returns
            // when the glow never falls under the level - no hole, the plain quad.
            inst.mGlowInnerReach =
                inst.bypasses(NeonBypass::GLOW_HOLE) ? CUTOFF_DISABLED_SIZE : GetGlowInnerReach(config, scale, inst.mGlowEmission);
            // Where neon.frag may skip a corner arc outright, for pass 1 and for
            // the edge ring - from the same emission bound, so under the same gate.
            // NeonBypass::CORNER_SKIP: the sentinel GetCornerSkip returns when no
            // distance qualifies, so addCornerPiece never returns early.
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
                    // neon.frag discards at dIn < -(inHalf + cutGuard), i.e. past the
                    // end of the inside fade - the point GetCutoffEnd computes - plus
                    // the scaled path's guard band.
                    innerReach = GetCutoffEnd(config.neon.insideCutoff, CUTOFF_FLOOR_PX) + cutGuardPx;
                }
                innerReach = std::min(innerReach, inst.mGlowInnerReach);
            }
            const float innerMargin = (innerReach + GLOW_EDGE_SAFETY) * scale;

            const float ow = halfW + geomMargin;
            const float oh = halfH + geomMargin;

            // HOLE, by the same construction @ref SetupFillGeometry uses and for
            // the same reason: the region the glow cannot reach is the INWARD
            // parallel curve, a rounded box shrunk by innerMargin with its radius
            // shrunk to match, and the largest axis-aligned rectangle inside a
            // rounded box is not the box's own half-extents - its corners have to
            // clear the corner arc. Cutting it square would carve a wedge out of
            // each corner of the glow.
            //
            // Clamped at zero throughout, which is what absorbs the sentinel: an
            // inner bound deeper than the rect (or a disabled one) drives both
            // half-extents to 0. One past only the SHORTER half-extent drives that
            // one alone to 0, which is a hole of no area just the same - see the
            // test below.
            const float radius = GeometryUtils::GetEffectiveCornerRadius(config.geometry) * scale;
            const float holeRadius = std::max(radius - innerMargin, 0.0f);
            const float cornerInset = holeRadius * CORNER_INSET_FACTOR;
            const float iw = std::max(halfW - innerMargin - cornerInset, 0.0f);
            const float ih = std::max(halfH - innerMargin - cornerInset, 0.0f);

            // The quad in FULL-RES px, for the gather pass's quad to cover - see
            // SetupRingGeometry. A hole exists only when both extents are positive.
            inst.mGlowBounds.outer = glm::vec2(ow, oh) / scale;
            inst.mGlowBounds.hole = (iw > 0.0f && ih > 0.0f) ? glm::vec2(iw, ih) / scale : glm::vec2(0.0f);

            // No hole to cut: emit the plain quad, byte for byte the geometry this
            // method has always produced. Kept as its own arm rather than letting
            // the ring degenerate into it so that every config without an inner
            // bound - which includes the default - is provably unchanged by this,
            // rather than relying on the rasteriser's fill rule to make eight
            // triangles land exactly where two did.
            //
            // EITHER extent at 0, not both: a hole with no height is no hole, and
            // the glow's own reach routinely lands between the two half-extents -
            // at the defaults it is 312 px, past the default rect's 300 px
            // half-height and short of its 400 px half-width. Tested with `&&`, that
            // sent the default config through the eight-triangle ring - two strips
            // meeting at y = 0 - for no fill saved, and moved the pixels the
            // interpolation across the new diagonals rounds differently.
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

            // Four strips that TILE the ring without overlapping - top and bottom
            // full width, left and right only across the hole's height. Overlap
            // would matter here exactly as it does for the fill: this pass
            // composites premultiplied-over, so a fragment covered twice blends
            // twice and reads denser than the shader's own coverage.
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

            // GL_DYNAMIC_DRAW, and no SetAttribPointer - the format was declared
            // once in Initialize.
            //
            // The hint is the part that matters. This quad is rebuilt from
            // geometryDirty, whose inputs include intensity, lineWidth, glowRadius,
            // bloomStrength and filamentFalloff - and every one of those is a
            // float field an animation can bind. So an intensity pulse, the most ordinary animation
            // this library offers, respecifies this buffer EVERY FRAME. Telling
            // the driver GL_STATIC_DRAW ("specify once, use many") about a buffer
            // rewritten 60 times a second is the wrong hint, and invites exactly
            // the placement that makes a per-frame rewrite expensive.
            //
            // Still glBufferData and not glBufferSubData, deliberately. A whole
            // respecification lets the driver orphan the old store and hand back
            // fresh memory, which is the standard way to rewrite a buffer the GPU
            // may still be reading; a SubData into that same store is what risks
            // an implicit sync. Same reasoning in @ref SetupFillGeometry.
            inst.mGlowMesh.Upload(verts, sizeof(verts) / sizeof(float));
        }

        void SetupFillGeometry(NeonRectState &inst, const InstanceConfig &config)
        {
            // Bound the opaque fill with geometry, exactly as @ref SetupGeometry
            // bounds the glow. black-rect.frag shapes the band from an analytic
            // SDF and discards everything outside it, so a fullscreen quad drew
            // the right picture - but it SHADED every pixel in the viewport to do
            // it, and a discarded fragment costs very nearly what a kept one does.
            // Measured on a 3840x2160 target, that was a fixed ~1.4 ms per frame
            // whether the band was 20 px wide or the whole screen.
            //
            // Everything here is FULL-RES and unscaled, matching the pass: the
            // fill always draws on the caller's framebuffer at its own resolution,
            // whatever NeonConfig::resolutionScale is doing to the glow.
            //
            // A fill that covers the viewport at coverage 1 needs no geometry at
            // all - @ref RenderFillPass clears instead. That is ALL by
            // definition and BOTH with both cutoffs disabled by arithmetic; see
            // @ref FillsWholeViewport, which is the ONE place the two passes agree
            // on the question. NONE never reaches the pass at all.
            const OpaqueMode mode = config.neon.opaqueMode;
            if (mode == OpaqueMode::NONE || FillsWholeViewport(config.neon))
            {
                inst.mFillMesh.count = 0;
                return;
            }

            // How far the fill's coverage can run past each rect edge side: out
            // to the END of that side's feather (GetCutoffEnd) - solid up to
            // size, gone by size + softness at or above the floor. The floor is
            // black-rect.frag's `aa`, fwidth(d): a nominal ONE pixel is passed,
            // as SetupGeometry does for the edge ring, so a near-zero
            // softness is bounded at size + 0.5 rather than at size. SAFETY is on
            // top of that, for the part of `aa` the CPU cannot see (up to ~1.4 px
            // on a diagonal, so ~0.2 px more reach) plus rounding.
            // Over-covering by a couple of pixels is free - those fragments come
            // out at coverage 0, which this pass's premultiplied blend leaves the
            // destination untouched by - while under-covering would clip the
            // feather, so this rounds outward on purpose.
            constexpr float FILL_EDGE_SAFETY = 3.0f;
            constexpr float FILL_SOFT_FLOOR_PX = 1.0f;
            const Cutoff &fillIn = config.neon.opaqueInsideCutoff;
            const Cutoff &fillOut = config.neon.opaqueOutsideCutoff;

            // Per mode, how far the band extends either side of the rect edge.
            // A side the mode does not fill still gets FILL_EDGE_SAFETY, because
            // the d == 0 edge itself carries a one-pixel AA ramp that straddles it.
            //
            // A DISABLED cutoff arrives as the huge CUTOFF_DISABLED_SIZE sentinel
            // and is handled by the arithmetic rather than by a branch: outward it
            // pushes the ring off-viewport, where the rasteriser clips it (the
            // fill genuinely does reach the screen edge there, and the cap below
            // keeps "off-viewport" from meaning "1e6 px off-viewport"), and inward
            // it drives the hole's half-extent to zero below, collapsing the ring
            // into a solid quad (the fill genuinely does cover the interior).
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

            // Cap on how far OUTWARD the ring is allowed to run, in full-res px.
            //
            // Only the outward direction needs one. Inward, the sentinel is
            // absorbed before it can reach a vertex - it drives holeRadius and
            // both hole half-extents through a max(..., 0) below, so innerMargin
            // never appears in the buffer. Outward it lands in `ow` / `oh`
            // directly, which meant a disabled outside cutoff shipped vertices at
            // ~1e6 px: about 555 in NDC on a 3600-wide viewport, far outside any
            // guard band, so the driver has to genuinely clip rather than trivially
            // accept. Eight triangles make that cheap, and nothing observably wrong
            // has been seen from it here - this is insurance for the Mali / Tizen
            // side, not a fix for a reproduced defect.
            //
            // What makes the clamp SAFE is that this geometry is a conservative
            // bound and nothing else: the silhouette comes from the SDF reading
            // gl_FragCoord, and the shader still receives the true sentinel through
            // uOutsideCutoff. Replacing one conservative bound with a tighter one
            // changes which fragments are rasterised, never what they shade to -
            // so long as the tighter one still covers every pixel the shader would
            // give non-zero coverage.
            //
            // It does. A disabled outside cutoff means "fill everything outside the
            // rect", which is bounded in practice by the viewport, and a viewport
            // cannot exceed GL_MAX_VIEWPORT_DIMS - 16384 or 32768 on the hardware
            // this targets. 65536 clears the larger of those by 2x while staying an
            // exactly-representable float with room to spare (integers are exact to
            // 2^24), so a rect placed anywhere inside any legal viewport is still
            // covered to its far corner. Viewport-independence is preserved, which
            // matters: the ring is built from OnConfigChanged, which has no
            // viewport to consult, and a resize must keep not rebuilding it.
            constexpr float FILL_MAX_OUTER_MARGIN = 65536.0f;
            outerMargin = std::min(outerMargin, FILL_MAX_OUTER_MARGIN);

            const float halfW = config.geometry.width * 0.5f;
            const float halfH = config.geometry.height * 0.5f;
            const float radius = GeometryUtils::GetEffectiveCornerRadius(config.geometry);

            // OUTER edge. The outward parallel curve of a rounded box at distance m
            // is a rounded box grown by m on each half-extent, so its axis-aligned
            // bound is exactly this - no corner correction needed. Same at
            // cornerRadius 0, where black-rect.frag's bandOuterDistance offsets the
            // box per-axis and reaches halfSize + cut on the nose.
            const float ow = halfW + outerMargin;
            const float oh = halfH + outerMargin;

            // HOLE. This one DOES need the corner correction, and getting it wrong
            // is visible: the region the fill cannot reach is the INWARD parallel
            // curve, a rounded box shrunk by innerMargin with its radius shrunk to
            // match - and the largest axis-aligned rectangle inside a rounded box
            // is not the box's own half-extents. Its corners have to clear the
            // corner arc, which pulls each half-extent in by r - r/sqrt(2).
            //
            // Cutting the hole square instead left a triangular wedge at each
            // corner outside the ring but inside the fill's real footprint, and the
            // fill lost it: at the default cornerRadius of 40 that is a ~12 px bite
            // out of all four corners of the band.
            const float holeRadius = std::max(radius - innerMargin, 0.0f);
            const float cornerInset = holeRadius * CORNER_INSET_FACTOR;
            // Clamped at zero so an inside cutoff deeper than the rect - or a
            // disabled one, arriving as the sentinel - collapses the hole and
            // degenerates the ring into a filled quad instead of inverting it.
            const float iw = std::max(halfW - innerMargin - cornerInset, 0.0f);
            const float ih = std::max(halfH - innerMargin - cornerInset, 0.0f);

            // Four quads that TILE the ring without overlapping - top and bottom
            // full width, left and right only across the hole's height. Overlap
            // would matter: the pass composites premultiplied-over, so a fragment
            // covered twice would blend twice and read denser than the shader's
            // own coverage. When the hole has collapsed (iw == ih == 0) top and
            // bottom already meet at y = 0 and the side quads come out degenerate,
            // which is the filled-quad case falling out for free.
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

            // GL_DYNAMIC_DRAW and no SetAttribPointer, for the reasons spelled out
            // at the end of @ref SetupGeometry. Latent here rather than live: the
            // ring's dirty set (geometry, opaqueMode, the fill's two cutoffs)
            // contains no animatable field today, so this fires on host
            // edits and not per frame. It is hinted correctly anyway, because the
            // day a cutoff or the geometry becomes animatable is not the day
            // anyone will think to come back and look at a usage flag.
            inst.mFillMesh.Upload(verts, sizeof(verts) / sizeof(float));
        }

        void SetupRingGeometry(NeonRectState &inst, const InstanceConfig &config)
        {
            const float scale = GetClampedResolutionScale(config);
            const float halfW = config.geometry.width * 0.5f;
            const float halfH = config.geometry.height * 0.5f;
            const float radius = GeometryUtils::GetEffectiveCornerRadius(config.geometry);

            // The RING: GetRingWidth either side of the edge, clipped to the lit
            // band - see GetRingExtent for why the clip changes no pixel.
            //
            // OUTER box: the outward parallel curve of a rounded box is a rounded
            // box grown by the same distance, so its circumscribed box bounds it
            // exactly - the same argument as SetupFillGeometry's outer edge. HOLE:
            // the largest axis-aligned rectangle inside the INWARD parallel curve.
            // The ring over-covers its band near the corners, and those few pixels
            // are shaded at full resolution, which is exact.
            const EdgeExtent ring = GetRingExtent(config, scale);
            const glm::vec2 ringOuter = GetCircumscribedBox(halfW, halfH, ring.out);
            const glm::vec2 ringHole = GetInscribedBox(halfW, halfH, radius, -ring.in);
            inst.mRingBounds = Annulus{ringOuter, ringHole};

            // The BLIT: everything outside the ring that can still be non-zero,
            // and nothing else. It used to be the whole viewport minus the ring -
            // about 870k fragments at 1280 x 720 whatever the glow did - and two
            // bounds make most of that free to skip, each exact:
            //
            //   - The lit band (@ref GetLitExtent). Past it the blit's own cut and
            //     cutoff masks are exactly 0, so a one-sided glow loses the whole
            //     dark side and a cutoff band everything past its cutoffs.
            //   - The glow's fade. Pass 1's quad-edge fade takes every texel past
            //     mGlowLimits.quadMargin to exactly 0 (and texels past the quad are the clear
            //     colour), so a destination pixel whose bilinear footprint lies
            //     entirely out there composites 0. FOOTPRINT_TEXELS buffer texels
            //     plus a pixel past the margin is that footprint. The same holds
            //     INWARD past mGlowInnerReach, where every texel is under half a
            //     level - stored as 0 - drawn by pass 1 or not.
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
            // ring's hole is the blit's inner band's outer edge. Axis-aligned edges
            // at identical coordinates rasterise identically, and the fill rule
            // hands a pixel centred exactly on one to one side only - so every
            // pixel the two cover is drawn by exactly one of them, with no
            // per-pixel test and no float compared across programs. Both composite
            // premultiplied-over, so a pixel drawn twice would composite twice;
            // build these two anywhere but here, from separately computed values,
            // and that guarantee goes.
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

            // The GATHER pass's area, in pass 1's SCALED space: everything pass 1
            // or the ring will read the gather at, plus the gather's own bilinear
            // footprint. Pass 1 reads it at every texel of its quad and the ring at
            // every pixel of its annulus, so this is the union of the two, grown
            // by FOOTPRINT_TEXELS gather texels plus a pixel at both edges - the
            // inner one included, since the passes that shade can reach into a
            // hole by that footprint too. Drawn with no culls (see neon.frag), so
            // every texel either of them can touch holds a real gather.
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

            // GL_DYNAMIC_DRAW and no SetAttribPointer, as in SetupGeometry - and
            // for its reason too: this runs under geometryDirty, which an
            // intensity animation sets every frame.
            inst.mGatherMesh.Upload(gatherVerts.data(), gatherVerts.size());
            inst.mRingMesh.Upload(ringVerts.data(), ringVerts.size());
            inst.mBlitMesh.Upload(blitVerts.data(), blitVerts.size());
        }
    } // namespace NeonInputs
}
