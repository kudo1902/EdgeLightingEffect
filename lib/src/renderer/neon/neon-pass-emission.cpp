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
        void BeginEmissionStage(GLState &state, NeonPrograms &programs, NeonDetail::EmissionAtlas &atlas)
        {
            // The emission table's axes are sample index and row, not pixels, so a
            // host scissor box - which is in the CALLER's window coordinates -
            // means nothing here and would discard most of the bake. The table is
            // two texels tall, so any box with a y origin above 1 discards ALL of
            // it and the gather reads whatever the buffer held last frame.
            // PipelineState::Opaque has the scissor off; the host's clip still
            // applies to the draws on the caller's framebuffer, which is where it
            // belongs. A table write is not a composite either: blending would mix
            // this frame's emission into last frame's.
            state.Apply(PipelineState::Opaque());

            // Binds the atlas FBO ONCE for every rect's slice (the viewport is the
            // whole atlas until a slice narrows it). No clear, ever: the NDC quad
            // covers every texel of a slice it draws, and a slice it does not draw
            // keeps the table its rect baked.
            atlas.buffer.Bind();

            programs.emission.Use();
            programs.emissionUniforms.mvp.Set(glm::mat4(1.0f));
        }

        void DrawEmissionSlice(NeonRectState &inst)
        {
            const InstanceConfig &config = inst.mCurrentConfig;
            // Marked before the draw, not after: the texels may change from here on,
            // and a failure partway must not leave the old stamp on new texels.
            inst.mEmission.produced.MarkDrawn();

            // This rect's two rows: the viewport clips the quad to them, so the
            // fragments' gl_FragCoord.y runs from the slice's first row (uSliceRow
            // subtracts it) and no other rect's texels are touched.
            const int firstRow = EMISSION_ROWS_PER_RECT * inst.mIndex;
            glViewport(0, firstRow, NEON_MAX_LOOP_SAMPLES, EMISSION_ROWS_PER_RECT);
            // The light blocks' binding points are the context's, and another
            // rect's draw (or its PrepareOffscreen) may have repointed them.
            BindLightBlocks(inst);

            inst.mPrograms.emissionUniforms.huePhase.Set(inst.mPlan.huePhase);
            // The SAME count the gather is given - texel i here has to be
            // sample i there, or every fragment reads emission belonging to a
            // different perimeter position. Both go through GetClampedNumSamples
            // for exactly that reason.
            inst.mPrograms.emissionUniforms.numSamples.Set(GetClampedNumSamples(config));
            inst.mPrograms.emissionUniforms.sliceRow.Set(firstRow);
            inst.mGradientLUT.Bind(0);
            inst.mPrograms.emissionUniforms.gradientLUT.Set(0);
            inst.mSegmentLUT.Bind(1);
            inst.mPrograms.emissionUniforms.segmentLUT.Set(1);
            inst.mArcLUT.Bind(2);
            inst.mPrograms.emissionUniforms.arcLUT.Set(2);
            inst.mPrograms.fullscreenVertexArray.DrawArrays(GL_TRIANGLES, 6);

            // What the slice now holds. Recorded by the only writer of it, so the
            // staleness test upstream can never describe a bake that did not run.
            inst.mEmission.cache.Commit(inst.makeEmissionKey(inst.mPlan.huePhase, config), true);
        }

        void EndEmissionStage(const FrameContext &ctx, NeonPrograms &programs)
        {
            programs.emission.Unuse();
            // Hand the framebuffer and viewport back from the context: NOT
            // necessarily the window's framebuffer (an offscreen frame capture or
            // a host's own target is a real FBO), and the gather that follows
            // has no bind of its own.
            RestoreTarget(ctx);
        }

        void RenderEmissionStage(NeonRectState &inst, const FrameContext &ctx)
        {
            // --- Pass 0: per-sample emission table ------------------------------
            // This rect alone; NeonRenderer runs one Begin and End around every
            // rect's DrawEmissionSlice instead.
            if (inst.WantsEmission())
            {
                BeginEmissionStage(*inst.mGL, inst.mPrograms, inst.mAtlas);
                DrawEmissionSlice(inst);
                EndEmissionStage(ctx, inst.mPrograms);
            }
        }

        bool AllocateEmissionAtlas(NeonDetail::EmissionAtlas &atlas)
        {
            // Allocated ONCE, in NeonRenderer::Initialize, and never touched
            // again: the table's dimensions are compile-time constants, so unlike
            // every other buffer in the renderer it has no reason to be revisited
            // per frame. Its format is settled here too, one tier for every rect.
            // The walk starts at the top: this is the only allocation the buffer
            // ever gets, so there is no refused format to resume past and nothing
            // to keep the tier for.
            size_t emissionTier = 0;
            return ResizeInBestFormat(atlas.buffer, EMISSION_FORMATS, std::size(EMISSION_FORMATS), emissionTier,
                                      NEON_MAX_LOOP_SAMPLES, EMISSION_ROWS_PER_RECT * MAX_NEON_RECTS, EMISSION_FILTER, 1,
                                      "emission", "Arc intensities and stacked segment boosts above 1.0 will clamp.");
        }
    }
}
