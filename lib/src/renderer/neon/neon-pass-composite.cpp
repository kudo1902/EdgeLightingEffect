#include "renderer/neon/neon-passes.h"
#include "renderer/neon/neon-batch-cells.h"
#include "renderer/neon/neon-formats.h"
#include "renderer/neon/neon-rect-block.h"
#include "renderer/neon/neon-tuning.h"
#include "renderer/neon/mesh-upload.h"
#include "renderer/neon/neon-geometry.h"
#include "renderer/neon/neon-glow-cover-layout.h"
#include "util/geometry-utils.h"
#include "gl/gl-utils.h"
#include "util/log-util.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>

namespace EdgeLighting
{
    namespace
    {
        using namespace NeonGeometry;
        using namespace NeonDetail;
    }

    namespace NeonPasses
    {
        void RenderFillPass(NeonRectState &inst, const FrameContext &ctx, const InstanceConfig &config)
        {
            const int viewportWidth = ctx.viewportSize.x;
            const int viewportHeight = ctx.viewportSize.y;
            // The fragment shader shapes the black coverage from an analytic
            // rounded-box SDF read off gl_FragCoord (highp - exact on Mali/Tizen):
            //   ALL     -> black everywhere (whole viewport opaque).
            //   BOTH    -> black across the whole band, inside cutoff to outside.
            //   INSIDE  -> black only where d <= softEdge (off-side stays clear).
            //   OUTSIDE -> mirror of INSIDE.
            //
            // The two of those whose coverage is 1 everywhere take the clear below
            // instead of the shader (@ref FillsWholeViewport).
            //
            // Full-res and unscaled, unlike every offscreen pass: this one draws
            // the caller's framebuffer, and its edge antialiases analytically. So
            // the centre is derived here, not taken from a scaled transform.
            // Viewport y runs down in Config and up in gl_FragCoord, hence the
            // mirror about the viewport height.
            const float halfRectW = config.geometry.width * 0.5f;
            const float halfRectH = config.geometry.height * 0.5f;
            const glm::vec2 centerFull(config.geometry.position.x + halfRectW,
                                       static_cast<float>(viewportHeight) - config.geometry.position.y - halfRectH);

            // A fill whose coverage is 1 at every pixel is a flat overwrite: a
            // clear writes the same pixels with no fragments. The test is
            // @ref FillsWholeViewport, not `mode == ALL`, since BOTH with its
            // cutoffs off, their default, is the same fill. The geometry build
            // asks the same function, so such a mode has no mFillMesh. Measured:
            // docs/design/tuning-notes.md, "Neon geometry".
            if (FillsWholeViewport(config.neon))
            {
                // The whole state first: depth and stencil tests off, so the clear
                // clips as a draw would, and a full colour mask.
                ApplyCompositeState(inst);

                // glClear is bounded by the SCISSOR, not the viewport, so a
                // framebuffer larger than the viewport would be wiped outside it.
                // Hence a scissor of our own - the frame's rectangle of the
                // target (ctx.viewportOrigin, ctx.viewportSize), so a host drawing
                // the effect into a sub-rectangle never has the rest erased -
                // INTERSECTED with the host's own clip (GLState::GetHostClipState),
                // never replacing it: the quad this replaced was clipped by it.
                GLint clearX = ctx.viewportOrigin.x;
                GLint clearY = ctx.viewportOrigin.y;
                GLint clearW = ctx.viewportSize.x;
                GLint clearH = ctx.viewportSize.y;
                const PipelineState &hostClip = inst.mGL->GetHostClipState();
                if (hostClip.scissorEnable != 0)
                {
                    const GLint maxX = std::min(clearX + clearW, hostClip.scissorX + hostClip.scissorWidth);
                    const GLint maxY = std::min(clearY + clearH, hostClip.scissorY + hostClip.scissorHeight);
                    clearX = std::max(clearX, hostClip.scissorX);
                    clearY = std::max(clearY, hostClip.scissorY);
                    clearW = std::max(maxX - clearX, 0);
                    clearH = std::max(maxY - clearY, 0);
                }
                // The host has clipped this pass away entirely.
                if (clearW <= 0 || clearH <= 0)
                {
                    return;
                }

                const PipelineState composite = inst.mGL->OnCaller(PipelineState::PremultipliedOver());
                inst.mGL->Apply(composite.WithScissor(clearX, clearY, clearW, clearH));

                // glClearBufferfv takes the colour as an argument, so the clear
                // colour state is never touched. Same clipping as glClear: scissor
                // and colour mask apply. Alpha 1, matching the coverage the shader
                // path writes - the fill is opaque, whatever uOpaqueColor.a says
                // (see the note on the colour uniform in black-rect.frag).
                const GLfloat fillRGBA[4] = {config.neon.opaqueColor.r,
                                             config.neon.opaqueColor.g,
                                             config.neon.opaqueColor.b, 1.0f};
                glClearBufferfv(GL_COLOR, 0, fillRGBA);

                // Back to the composite state for the passes that follow.
                inst.mGL->Apply(composite);
                return;
            }

            const bool ring = (inst.mFillMesh.count > 0);
            glm::mat4 fillMvp(1.0f);
            if (ring)
            {
                const glm::mat4 proj = glm::ortho(0.0f, static_cast<float>(viewportWidth),
                                                  0.0f, static_cast<float>(viewportHeight), -1.0f, 1.0f);
                fillMvp = proj * glm::translate(glm::mat4(1.0f), glm::vec3(centerFull, 0.0f));
            }

            if (!inst.mPrograms.EnsureFillProgram())
            {
                return;
            }
            inst.mPrograms.fill.Use();
            NeonUniforms::Fill &fill = inst.mPrograms.fillUniforms;
            fill.mvp.Set(fillMvp);
            fill.rectSize.Set(glm::vec2(config.geometry.width, config.geometry.height));
            fill.cornerRadius.Set(GeometryUtils::GetEffectiveCornerRadius(config.geometry));
            fill.rectCenter.Set(centerFull);
            fill.viewportOrigin.Set(glm::vec2(ctx.viewportOrigin));
            // The FILL's own cutoff pair, never the glow's - see
            // NeonRectConfig::opaqueInsideCutoff. Same size, sentinel and softness as
            // SetupFillGeometry reads, so the ring bounds exactly what this
            // shades. Softness goes up as configured, exactly as neon.frag's does:
            // black-rect.frag treats a negative one as 0 when placing the fade and
            // floors its width at `aa`, so a CPU-side clamp would add nothing.
            const Cutoff &fillIn = config.neon.opaqueInsideCutoff;
            const Cutoff &fillOut = config.neon.opaqueOutsideCutoff;
            fill.opaqueMode.Set(static_cast<int>(config.neon.opaqueMode));
            fill.insideCutoff.Set(GetCutoffSize(fillIn));
            fill.insideCutoffSoftness.Set(fillIn.softness);
            fill.outsideCutoff.Set(GetCutoffSize(fillOut));
            fill.outsideCutoffSoftness.Set(fillOut.softness);
            fill.opaqueColor.Set(config.neon.opaqueColor);
            if (ring)
            {
                inst.mFillMesh.Draw();
            }
            else
            {
                inst.mPrograms.fullscreenVertexArray.DrawArrays(GL_TRIANGLES, 6);
            }
            inst.mPrograms.fill.Unuse();
        }

        void ApplyCompositeState(NeonRectState &inst)
        {
            inst.mGL->Apply(inst.mGL->OnCaller(PipelineState::PremultipliedOver()));
        }

        void RenderBlitPass(NeonRectState &inst, const glm::mat4 &mvp, const glm::vec2 &centerFull,
                            const UVMap &scaledUV,
                            const glm::ivec2 &viewportOrigin, const InstanceConfig &config,
                            const SharedBuffer &source, Mesh &mesh)
        {
            // Bilinear upscaling of premultiplied alpha is fringe-free; the blit
            // shader composites over whatever is on the target already (the black
            // fill if opaque, the original background otherwise).
            //
            // It also applies the one-sided cut and the inside/outside cutoffs,
            // which is why it takes a config at all. Neither can be made in the
            // gather: that runs at resolutionScale and the bilinear upsample smears
            // any edge it draws across 1/scale destination pixels in both
            // directions, which put glow on the dark side of the line and softened
            // every cutoff by a buffer texel. This pass is full-res, so both land
            // where the edge ring puts them. See neon-blit.frag.
            // The area this pass covers can be EMPTY - a one-sided glow, or a
            // cutoff band no wider than the ring, leaves nothing outside the ring
            // that can be lit (SetupRingGeometry). That is not a failure to fall
            // back from: drawing anything here would draw over the ring.
            if (mesh.count == 0)
            {
                return;
            }
            inst.mPrograms.blit.Use();

            // FULL-RES geometry, under the full-res transform Render built for
            // this pass and the ring together - not Render's scaled one; the same
            // y mirror as @ref RenderFillPass, the other always-full-res pass.
            // uGlowSideSoftness goes up UNSCALED for the same reason: this pass
            // measures in destination pixels, the gather measures in buffer ones.
            //
            // The area this pass covers is everything outside the edge ring that
            // can still be lit (SetupRingGeometry) - mBlitMesh, in full-res
            // rect-local px. vPos is then rect-local px rather than NDC, and maps
            // onto the reduced buffer through @p scaledUV - the map of its region,
            // the whole viewport (GetViewportRegion), which RenderOffscreen derives
            // and leaves in mFrame.
            // The ring finds its gather texels the same way.
            NeonUniforms::Blit &blit = inst.mPrograms.blitUniforms;
            blit.mvp.Set(mvp);
            blit.uvScale.Set(scaledUV.scale);
            blit.uvOffset.Set(scaledUV.offset);
            blit.rectSize.Set(glm::vec2(config.geometry.width, config.geometry.height));
            blit.cornerRadius.Set(GeometryUtils::GetEffectiveCornerRadius(config.geometry));
            blit.rectCenter.Set(centerFull);
            blit.viewportOrigin.Set(glm::vec2(viewportOrigin)); // dither and the cut read the window position
            blit.edge.glowSide.Set(static_cast<int>(config.neon.glowSide));
            blit.edge.glowSideSoftness.Set(config.neon.glowSideSoftness);
            // The four values RenderShadePass gives neon.frag, without the scale. A
            // disabled side goes up as the sentinel, and the shader works out for
            // itself which side glowSide subsumes, exactly as neon.frag does.
            blit.edge.insideCutoff.Set(GetCutoffSize(config.neon.insideCutoff));
            blit.edge.insideCutoffSoftness.Set(config.neon.insideCutoff.softness);
            blit.edge.outsideCutoff.Set(GetCutoffSize(config.neon.outsideCutoff));
            blit.edge.outsideCutoffSoftness.Set(config.neon.outsideCutoff.softness);

            // Just bind it. The filter is requested when pass 1b or 1c sizes the
            // buffer (SharedBuffer::BeginWrite), so this pass sets no texture
            // parameters at all - nor may any other reader of the shared buffer.
            source.BindTexture(0);
            blit.source.Set(0);

            mesh.Draw();
            inst.mPrograms.blit.Unuse();
        }

        void RenderRingPass(NeonRectState &inst, const glm::mat4 &mvp, const UVMap &gatherUV, float huePhase,
                            const glm::ivec2 &viewportOrigin, const InstanceConfig &config)
        {
            if (inst.mRingMesh.count == 0)
            {
                return;
            }

            // FULL resolution, on the caller's framebuffer, through the very
            // matrix the blit drew with (@p mvp, built once in Render), so the
            // ring lands exactly in the hole the blit area leaves.

            // Every shading uniform at scale 1.0, as if the whole glow were drawn at
            // full resolution - so the Nyquist floor is off and the cut and the
            // cutoffs are applied in the shader (uBlitOwnsCut 0) - fading against
            // the ring's own margin rather than pass 1b's. The segment and arc
            // blocks are bound again here: binding points are shared by every rect,
            // and another rect's offscreen phase has rebound them since this
            // rect's PackLightBlocks. The LUTs are bound by the upload.
            BindLightBlocks(inst);
            inst.mPrograms.ring.Use();
            UploadNeonUniforms(inst, inst.mPrograms.ringUniforms, inst.mRectBlocks.ring, mvp, 1.0f, huePhase,
                               inst.mRingLimits, false, config);
            // Only this draw writes the caller's target through neon.frag (pass 1b
            // is undithered, so it never reads the origin): set here, not in the
            // shared upload.
            inst.mPrograms.ringUniforms.viewportOrigin.Set(glm::vec2(viewportOrigin));
            inst.mPrograms.ringUniforms.linearOut.Set(0);

            // What the gather pass produced, in place of running the loop here -
            // the same buffer pass 1 shaded from, through the same region, here
            // mapped from full-res px.
            BindGatherBuffer(inst, inst.mPrograms.ringUniforms.gather, gatherUV);

            inst.mRingMesh.Draw();
            inst.mPrograms.ring.Unuse();
        }

        void RenderRingFieldCompositePass(NeonRectState &inst, const glm::mat4 &mvp, const UVMap &gatherUV, float gain,
                                          const glm::ivec2 &viewportOrigin, const InstanceConfig &config)
        {
            // The ring the blit left its hole for, through the blit's matrix, each
            // fragment reading its own pixel's texel of the packed field - and,
            // like the ring's own shading at scale 1.0, the rect's shape and the
            // cut and cutoffs it multiplies in after the tone map.
            const RingFieldLayout &layout = inst.mRingField.layout;
            inst.mPrograms.ringFieldComposite.Use();
            NeonUniforms::RingFieldComposite &composite = inst.mPrograms.ringFieldCompositeUniforms;
            UploadShapeUniforms(composite.shape, mvp, 1.0f, config);
            UploadEdgeMaskUniforms(composite.edge, 1.0f, config);
            composite.viewportOrigin.Set(glm::vec2(viewportOrigin));
            inst.mRingField.buffer.BindTexture(7);
            composite.field.Set(7);
            composite.ringLo.Set(layout.origin);
            composite.ringHole.Set(glm::vec4(layout.hole));
            composite.ringRows.Set(glm::vec2(layout.rows));
            composite.fieldGain.Set(gain);
            composite.fieldSegments.Set(inst.mCurrentConfig.neon.segmentBoosts.empty() ? 0 : 1);
            BindGatherBuffer(inst, composite.gather, gatherUV);
            inst.mRingMesh.Draw();
            inst.mPrograms.ringFieldComposite.Unuse();
        }
    }
}
