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
            // The fragment shader shapes the coverage from an analytic rounded-box SDF
            // read off gl_FragCoord:
            //   ALL     -> everywhere (whole viewport opaque).
            //   BOTH    -> the whole band, inside cutoff to outside.
            //   INSIDE  -> only where d <= softEdge.
            //   OUTSIDE -> mirror of INSIDE.
            // A mode whose coverage is 1 everywhere takes the clear below instead.
            //
            // Full-res and unscaled, so the centre is derived here. Viewport y runs
            // down in Config and up in gl_FragCoord, hence the mirror.
            const float halfRectW = config.geometry.width * 0.5f;
            const float halfRectH = config.geometry.height * 0.5f;
            const glm::vec2 centerFull(config.geometry.position.x + halfRectW,
                                       static_cast<float>(viewportHeight) - config.geometry.position.y - halfRectH);

            // A fill whose coverage is 1 at every pixel is a flat overwrite: a
            // clear writes the same pixels with no fragments. The geometry build
            // asks the same @ref FillsWholeViewport, so such a mode has no
            // mFillMesh. Measured: docs/design/tuning-notes.md, "Neon geometry".
            if (FillsWholeViewport(config.neon))
            {
                // The whole state first: depth and stencil tests off, so the clear
                // clips as a draw would, and a full colour mask.
                ApplyCompositeState(inst);

                // A clear is bounded by the SCISSOR, not the viewport. Hence a
                // scissor of our own, the frame's rectangle of the target,
                // INTERSECTED with the host's clip (GLState::GetHostClipState),
                // never replacing it.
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

                // Takes the colour as an argument, so the clear colour state is
                // never touched. Alpha 1: the fill is opaque, whatever
                // uOpaqueColor.a says.
                const GLfloat fillRGBA[4] = {config.neon.opaqueColor.r,
                                             config.neon.opaqueColor.g,
                                             config.neon.opaqueColor.b, 1.0f};
                glClearBufferfv(GL_COLOR, 0, fillRGBA);

                // Back to the composite state for the passes that follow.
                inst.mGL->Apply(composite);
                return;
            }

            if (!inst.mPrograms.EnsureFillProgram())
            {
                return;
            }

            // Every fill that reaches the shader has a band mesh, in full-res
            // rect-local px.
            const glm::mat4 proj = glm::ortho(0.0f, static_cast<float>(viewportWidth),
                                              0.0f, static_cast<float>(viewportHeight), -1.0f, 1.0f);
            const glm::mat4 fillMvp = proj * glm::translate(glm::mat4(1.0f), glm::vec3(centerFull, 0.0f));
            inst.mPrograms.fill.Use();
            NeonUniforms::Fill &fill = inst.mPrograms.fillUniforms;
            fill.mvp.Set(fillMvp);
            fill.rectSize.Set(glm::vec2(config.geometry.width, config.geometry.height));
            fill.cornerRadius.Set(GeometryUtils::GetEffectiveCornerRadius(config.geometry));
            fill.rectCenter.Set(centerFull);
            fill.viewportOrigin.Set(glm::vec2(ctx.viewportOrigin));
            // The FILL's own cutoff pair, never the glow's, as SetupFillGeometry
            // reads it, so the ring bounds exactly what this shades. Softness goes
            // up as configured: black-rect.frag floors it.
            const Cutoff &fillIn = config.neon.opaqueInsideCutoff;
            const Cutoff &fillOut = config.neon.opaqueOutsideCutoff;
            fill.opaqueMode.Set(static_cast<int>(config.neon.opaqueMode));
            fill.insideCutoff.Set(GetCutoffSize(fillIn));
            fill.insideCutoffSoftness.Set(fillIn.softness);
            fill.outsideCutoff.Set(GetCutoffSize(fillOut));
            fill.outsideCutoffSoftness.Set(fillOut.softness);
            fill.opaqueColor.Set(config.neon.opaqueColor);
            inst.mFillMesh.Draw();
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
            // Composites over whatever is on the target already, and applies the
            // one-sided cut and the cutoffs. Those cannot be drawn into the reduced
            // buffer: the bilinear upsample would smear their edges across 1/scale
            // destination pixels. See neon-blit.frag.
            //
            // The area can be EMPTY: a one-sided glow, or a cutoff band no wider
            // than the ring, leaves nothing outside the ring lit. Not a failure to
            // fall back from: drawing anything here would draw over the ring.
            if (mesh.count == 0)
            {
                return;
            }
            inst.mPrograms.blit.Use();

            // FULL-RES geometry (mBlitMesh, SetupRingGeometry) under the full-res
            // transform Render built for this pass and the ring together.
            // uGlowSideSoftness goes up UNSCALED: this pass measures in destination
            // pixels. vPos is rect-local px, which @p scaledUV maps onto the
            // reduced buffer.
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
            // The values RenderShadePass gives neon.frag, without the scale. A
            // disabled side goes up as the sentinel.
            blit.edge.insideCutoff.Set(GetCutoffSize(config.neon.insideCutoff));
            blit.edge.insideCutoffSoftness.Set(config.neon.insideCutoff.softness);
            blit.edge.outsideCutoff.Set(GetCutoffSize(config.neon.outsideCutoff));
            blit.edge.outsideCutoffSoftness.Set(config.neon.outsideCutoff.softness);

            // Just bind it: the filter is set when the buffer is sized
            // (SharedBuffer::BeginWrite), and no reader may change it.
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

            // FULL resolution, through the very matrix the blit drew with (@p mvp),
            // so the ring lands exactly in the hole the blit leaves.

            // Every shading uniform at scale 1.0, with the cut and the cutoffs
            // applied in the shader (uBlitOwnsCut 0) and the ring's own margin. The
            // light blocks are bound again: binding points are shared by every
            // rect.
            BindLightBlocks(inst);
            inst.mPrograms.ring.Use();
            UploadNeonUniforms(inst, inst.mPrograms.ringUniforms, inst.mRectBlocks.ring, mvp, 1.0f, huePhase,
                               inst.mRingLimits, false, config);
            // Only this draw writes the caller's target through neon.frag, so the
            // origin is set here, not in the shared upload.
            inst.mPrograms.ringUniforms.viewportOrigin.Set(glm::vec2(viewportOrigin));
            inst.mPrograms.ringUniforms.linearOut.Set(0);

            // The gather pass 1 shaded from, here mapped from full-res px.
            BindGatherBuffer(inst, inst.mPrograms.ringUniforms.gather, gatherUV);

            inst.mRingMesh.Draw();
            inst.mPrograms.ring.Unuse();
        }

        void RenderRingFieldCompositePass(NeonRectState &inst, const glm::mat4 &mvp, const UVMap &gatherUV, float gain,
                                          const glm::ivec2 &viewportOrigin, const InstanceConfig &config)
        {
            // Through the blit's matrix, each fragment reading its own pixel's
            // texel of the packed field, then the cut and cutoffs multiplied in
            // after the tone map, as the ring's own shading does.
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
