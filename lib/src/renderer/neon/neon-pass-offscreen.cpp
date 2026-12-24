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
        bool RenderGatherPass(NeonRectState &inst, const glm::mat4 &mvp, const glm::ivec2 &texels, float scale,
                              const InstanceConfig &config)
        {
            // A reduced-size target, so the host's scissor is in the wrong
            // coordinates here - see RenderShadePass.
            inst.mGL->Apply(PipelineState::Opaque());

            // Attachment 0 holds the hue and the arc coverage, attachment 1 the
            // segments' - only when there ARE segments, keyed on the count so an
            // animation that moves segments never reallocates.
            //
            // In the best format the driver gives (GATHER_FORMATS), resumed from
            // mGather.format: the buffer is released whenever the glow has nothing
            // to draw (OnConfigChanged), so its own attachment cannot record how
            // far down the list a driver forced it.
            const int attachments = inst.mCurrentConfig.neon.segmentBoosts.empty() ? 1 : 2;
            // Marked before the resize and the clear: either may replace the texels,
            // and a failed pass must not keep a stamp that names the old image.
            inst.mGather.produced.MarkDrawn();
            if (!ResizeInBestFormat(inst.mGather.buffer, GATHER_FORMATS, std::size(GATHER_FORMATS),
                inst.mGather.format, texels.x,
                                    texels.y, GL_LINEAR, attachments, "gather",
                                    "Below resolutionScale 1.0 the glow reads up to ~2/255 further from 1.0."))
            {
                return false;
            }
            inst.mGather.buffer.Bind();
            inst.mGather.buffer.ClearBuffer();

            // The SAME transform as pass 1 - its scaled space, its samples -
            // drawn onto a smaller buffer: the ortho maps the scaled viewport onto
            // whatever viewport is bound, so only the texel grid changes, and vPos
            // at a gather texel centre is the scaled rect-local position that
            // texel stands for.
            //
            // The shape uniforms only, not UploadNeonUniforms: everything else is
            // shading, which neon-gather.frag does not have: the gather's handles
            // (NeonUniforms::Gather) hold only what its source declares.
            inst.mPrograms.gather.Use();
            inst.mPrograms.gatherUniforms.mvp.Set(mvp);
            UploadGatherRect(inst.mRectBlocks.gather, scale, config);
            BindGatherInputs(inst, inst.mPrograms.gatherUniforms, config);
            inst.mGatherMesh.Draw();
            inst.mPrograms.gather.Unuse();
            return true;
        }

        bool RenderFieldPass(NeonRectState &inst, const glm::mat4 &mvp, const glm::ivec2 &texels, const UVMap &gatherUV,
                             float scale, float huePhase, const InstanceConfig &config)
        {
            // An offscreen target: the host's scissor is in the wrong coordinates
            // here - see RenderShadePass.
            inst.mGL->Apply(PipelineState::Opaque());

            // Half float: Fa, and Fs beside it with segments (GetFieldFormat). No
            // 8-bit fallback: Fa runs well past 1 and the tone map is steep near 0,
            // so 8 bits would move whole levels - a driver that cannot render to
            // half float shades directly instead. NEAREST: the composite reads one
            // texel per fragment, its own.
            const FieldFormat format = GetFieldFormat(inst.mCurrentConfig.neon.segmentBoosts);
            inst.mGlowField.produced.MarkDrawn(); // Before the resize and the clear; see RenderGatherPass.
            if (!inst.mGlowField.buffer.Resize(texels.x, texels.y, format.internalFormat, format.format, GL_HALF_FLOAT,
                                               GL_NEAREST))
            {
                LOG_E("%s: no half-float target for the hue-invariant field - the glow is shaded directly.",
                      inst.mLabel.c_str());
                return false;
            }
            // Cleared to 0: a texel the quad does not reach composites to nothing.
            // The bake culls nothing (V35) - pass 1c makes every cull, from pass
            // 1b's own vPos.
            inst.mGlowField.buffer.Bind();
            inst.mGlowField.buffer.ClearBuffer();

            // Every uniform pass 1b takes, from the same upload, so the bake shades
            // exactly what that pass would, with the hue at 1.
            inst.mPrograms.fieldBake.Use();
            UploadNeonUniforms(inst, inst.mPrograms.fieldBakeUniforms, inst.mRectBlocks.glow, mvp, scale,
                               huePhase, inst.mGlowLimits, true,
                               config);
            BindGatherBuffer(inst, inst.mPrograms.fieldBakeUniforms.gather, gatherUV);
            inst.mGlowMesh.Draw();
            inst.mPrograms.fieldBake.Unuse();
            return true;
        }

        bool RenderShadePass(NeonRectState &inst, const glm::mat4 &mvp, const ReducedLayout &layout,
                             const glm::ivec4 &window,
                             const UVMap &gatherUV, float huePhase, const InstanceConfig &config)
        {
            const float scale = GetClampedResolutionScale(config);

            // The reduced buffer is a reduced-size copy of the viewport, so a host
            // scissor box - in the CALLER's window coordinates - lands on the
            // wrong texels of it. The clear and the shading below would skip
            // everything outside the box, and pass 2b would then read the region
            // the box maps DOWN to, which is a different region again and one
            // nothing wrote this frame: last frame's pixels, blitted back under
            // the host's clip. Opaque has the scissor off; the blit and the ring
            // apply the host's clip themselves, in Render.
            inst.mGL->Apply(PipelineState::Opaque());
            if (inst.bypasses(NeonBypass::CLEAR))
            {
                inst.mScaled->ForgetContents();
            }
            if (!inst.mScaled->BeginWrite(*inst.mGL, layout.texels, window, layout.origin, layout.grid))
            {
                return false;
            }

            // Pass 1b's own program object - the ring's is the same source, but
            // draws the caller's framebuffer blended (see ensureGlowPrograms).
            // The blit applies the cut and the cutoffs to what this writes.
            inst.mPrograms.shade.Use();
            UploadNeonUniforms(inst, inst.mPrograms.shadeUniforms, inst.mRectBlocks.glow, mvp, scale, huePhase,
                               inst.mGlowLimits, true, config);
            // After BeginWrite, which decides the buffer's format: an 8-bit
            // fallback cannot hold linear light.
            inst.mPrograms.shadeUniforms.linearOut.Set(inst.mLinearWanted && inst.mScaled->HoldsSubLevels() ? 1 : 0);
            BindGatherBuffer(inst, inst.mPrograms.shadeUniforms.gather, gatherUV);

            // Tight glow quad - opaque's far region is covered by the fill pass,
            // so the shading never runs fullscreen.
            inst.mGlowMesh.Draw();
            inst.mPrograms.shade.Unuse();
            return true;
        }

        bool RenderFieldCompositePass(NeonRectState &inst, const glm::mat4 &mvp, const ReducedLayout &layout,
                                      const glm::ivec4 &window, const UVMap &gatherUV, float gain,
                                      float scale, const InstanceConfig &config)
        {
            // Pass 1b's target, set up as RenderShadePass sets it up - the host's
            // scissor lifted, the reduced buffer sized, bound and cleared - for
            // the same reasons, given there.
            inst.mGL->Apply(PipelineState::Opaque());
            if (inst.bypasses(NeonBypass::CLEAR))
            {
                inst.mScaled->ForgetContents();
            }
            if (!inst.mScaled->BeginWrite(*inst.mGL, layout.texels, window, layout.origin, layout.grid))
            {
                return false;
            }

            // The glow quad the shading draws, through its transform: the same
            // fragments, each reading its own field texel.
            inst.mPrograms.fieldComposite.Use();
            NeonUniforms::FieldComposite &composite = inst.mPrograms.fieldCompositeUniforms;
            composite.shape.mvp.Set(mvp);
            inst.mGlowField.buffer.BindTexture(6);
            composite.field.Set(6);
            composite.fieldOrigin.Set(inst.mGlowField.origin);
            composite.fieldGain.Set(gain);
            composite.fieldTexelScale.Set(inst.mGlowField.texelScale);
            composite.fieldSegments.Set(inst.mCurrentConfig.neon.segmentBoosts.empty() ? 0 : 1);
            composite.linearOut.Set(inst.mLinearWanted && inst.mScaled->HoldsSubLevels() ? 1 : 0);
            // Pass 1b's discards, which the composite repeats so the shared
            // buffer ends where pass 1b's does (I76) - the only ones, since the
            // bake makes none (V35).
            UploadShapeUniforms(composite.shape, mvp, scale, config);
            composite.resolutionScale.Set(scale);
            UploadEdgeMaskUniforms(composite.edge, scale, config);
            BindGatherBuffer(inst, composite.gather, gatherUV);
            inst.mGlowMesh.Draw();
            inst.mPrograms.fieldComposite.Unuse();
            return true;
        }

        bool RenderRingFieldPass(NeonRectState &inst, const UVMap &gatherUV, float huePhase,
                                 const InstanceConfig &config)
        {
            // An offscreen target: the host's scissor is in the wrong coordinates
            // here - see RenderShadePass.
            inst.mGL->Apply(PipelineState::Opaque());

            // Half float, one channel or two, NEAREST - as the shading's field,
            // for its reasons (RenderFieldPass).
            const RingFieldLayout &layout = inst.mRingField.layout;
            const FieldFormat format = GetFieldFormat(inst.mCurrentConfig.neon.segmentBoosts);
            inst.mRingField.produced.MarkDrawn(); // Before the resize and the clear; see RenderGatherPass.
            if (!inst.mRingField.buffer.Resize(layout.atlas.x, layout.atlas.y, format.internalFormat, format.format,
                                               GL_HALF_FLOAT, GL_NEAREST))
            {
                LOG_E("%s: no half-float target for the edge ring's field - the ring is shaded directly.",
                      inst.mLabel.c_str());
                return false;
            }
            // Cleared to 0 for the atlas texels no strip covers, which are never
            // read: the bake culls nothing (V35), so it writes every strip texel,
            // and pass 2r's masks make the ring's culls.
            inst.mRingField.buffer.Bind();
            inst.mRingField.buffer.ClearBuffer();

            // Every uniform the ring takes (RenderRingPass), so the bake shades
            // exactly what pass 2c would - with the hue at 1. Only the transform
            // changes per strip.
            inst.mPrograms.fieldBake.Use();
            UploadNeonUniforms(inst, inst.mPrograms.fieldBakeUniforms, inst.mRectBlocks.ring, glm::mat4(1.0f),
                               1.0f, huePhase,
                               inst.mRingLimits, false, config);
            BindGatherBuffer(inst, inst.mPrograms.fieldBakeUniforms.gather, gatherUV);

            // One draw per strip: the strip's atlas rows as the viewport, and a
            // projection taking its rect-local px onto them at one texel per px -
            // translated to the strip's corner and, for the two side strips,
            // transposed (x and y swapped), so each runs along the atlas.
            //
            // What is drawn is the whole BOX, a pixel past it each side, not the
            // ring: the viewport clips it to the strip, so every texel of every
            // strip is baked and no edge of the draw passes near a texel centre.
            // Drawing the ring's own mesh left the composite reading texels the
            // bake never wrote. A ring edge that snaps onto a pixel centre goes
            // to one side of it by the rasteriser's fill rule, and transposing a
            // strip turns a left edge into a bottom one, which that rule hands
            // the other way: the composite drew the pixel, the bake skipped its
            // texel, and the cleared 0 composited to nothing - a dark seam a pixel
            // wide between the ring and the blit, the height of a side strip, on
            // about 1% of configs on an AMD Radeon Pro 5300M (V24). The box costs
            // the layout's slack - one to two pixels each side of the band - on a
            // bake that runs only once a config settles; the frame that bakes
            // measured no slower.
            const glm::vec2 boxLo = layout.origin - glm::vec2(1.0f);
            const glm::vec2 boxHi = layout.origin + glm::vec2(layout.size) + glm::vec2(1.0f);
            // clang-format off
            const float boxVerts[] = {
                boxLo.x, boxHi.y,  boxLo.x, boxLo.y,  boxHi.x, boxLo.y,
                boxLo.x, boxHi.y,  boxHi.x, boxLo.y,  boxHi.x, boxHi.y,
            };
            // clang-format on
            inst.mRingField.box.Upload(boxVerts, sizeof(boxVerts) / sizeof(float));

            glm::mat4 transpose(0.0f);
            transpose[0][1] = 1.0f;
            transpose[1][0] = 1.0f;
            transpose[2][2] = 1.0f;
            transpose[3][3] = 1.0f;
            auto drawStrip = [&](int row, int width, int height, const glm::mat4 &toStrip)
            {
                if (width <= 0 || height <= 0)
                {
                    return;
                }
                glViewport(0, row, width, height);
                inst.mPrograms.fieldBakeUniforms.mvp.Set(
                    glm::ortho(0.0f, static_cast<float>(width), 0.0f, static_cast<float>(height), -1.0f, 1.0f) *
                    toStrip);
                inst.mRingField.box.Draw();
            };
            const glm::vec2 o = layout.origin;
            const glm::ivec4 hole = layout.hole;
            const int bottom = hole.y;
            const int top = layout.size.y - hole.w;
            const int mid = hole.w - hole.y;
            const int left = layout.rows.y - layout.rows.x;
            const int right = layout.atlas.y - layout.rows.y;
            const glm::vec2 sideCorner(o.x, o.y + static_cast<float>(hole.y));
            drawStrip(0, layout.size.x, bottom, glm::translate(glm::mat4(1.0f), glm::vec3(-o, 0.0f)));
            drawStrip(bottom, layout.size.x, top,
                      glm::translate(glm::mat4(1.0f), glm::vec3(-o.x, -(o.y + static_cast<float>(hole.w)), 0.0f)));
            drawStrip(layout.rows.x, mid, left,
                      transpose * glm::translate(glm::mat4(1.0f), glm::vec3(-sideCorner, 0.0f)));
            drawStrip(layout.rows.y, mid, right,
                      transpose * glm::translate(glm::mat4(1.0f),
                                                 glm::vec3(-(sideCorner.x + static_cast<float>(hole.z)), -sideCorner.y,
                                                           0.0f)));
            inst.mPrograms.fieldBake.Unuse();
            return true;
        }
    }
}
