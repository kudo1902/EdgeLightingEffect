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
            // The table's axes are sample index and row, not pixels, so a host
            // scissor box means nothing here and would discard most of the bake;
            // nor is a table write a composite. PipelineState::Opaque has the
            // scissor and the blend off.
            state.Apply(PipelineState::Opaque());

            // Binds the atlas FBO ONCE for every rect's slice. No clear, ever: a
            // slice that draws covers all its texels, and one that does not keeps
            // its table.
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
            // The SAME count the gather is given: texel i here has to be sample i
            // there.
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
            // Not necessarily the window's framebuffer, and the gather that follows
            // has no bind of its own.
            RestoreTarget(ctx);
        }

        void RenderEmissionStage(NeonRectState &inst, const FrameContext &ctx)
        {
            // --- Pass 0: per-sample emission table ------------------------------
            // This rect alone; NeonRenderer runs one Begin and End round every
            // rect's slice.
            if (inst.WantsEmission())
            {
                BeginEmissionStage(*inst.mGL, inst.mPrograms, inst.mAtlas);
                DrawEmissionSlice(inst);
                EndEmissionStage(ctx, inst.mPrograms);
            }
        }

        bool AllocateEmissionAtlas(NeonDetail::EmissionAtlas &atlas)
        {
            // Allocated ONCE, in NeonRenderer::Initialize: the dimensions are
            // compile-time constants. Its format is settled here too, one tier for
            // every rect.
            size_t emissionTier = 0;
            return ResizeInBestFormat(atlas.buffer, EMISSION_FORMATS, std::size(EMISSION_FORMATS), emissionTier,
                                      NEON_MAX_LOOP_SAMPLES, EMISSION_ROWS_PER_RECT * MAX_NEON_RECTS, EMISSION_FILTER, 1,
                                      "emission", "Arc intensities and stacked segment boosts above 1.0 will clamp.");
        }
    }
}
