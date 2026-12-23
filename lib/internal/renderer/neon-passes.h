#ifndef _EDGE_LIGHTING_NEON_PASSES_H_
#define _EDGE_LIGHTING_NEON_PASSES_H_

#include "renderer/base-renderer.h"
#include "renderer/neon-rect-state.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <vector>

namespace EdgeLighting
{
    /// The neon's GL passes and uniform uploads, over one rect's state
    /// (@ref NeonRectState) and the programs every rect shares. A pass applies
    /// its whole PipelineState and restores the target it retargets; what it
    /// reads of the rect is what the state holds.
    namespace NeonPasses
    {
        using NeonDetail::ShadeLimits;
        using NeonDetail::UVMap;

        // --- Uniform uploads and bindings the passes share ---

        /// The transform and the rect's shape - uMVP, uRectSize,
        /// uCornerRadius - for a program that has them as plain uniforms (the
        /// two field composites) at @p scale.
        /// @pre The program is in use.
        void UploadShapeUniforms(NeonUniforms::Shape &shape, const glm::mat4 &mvp, float scale, const InstanceConfig &config);

        /// Every SHADING uniform the neon programs read, through the handles @p u of
        /// one program, at @p scale, fading against @p limits.quadMargin and
        /// skipping corner arcs past @p limits.cornerSkip (px in the same space,
        /// both). One copy for every program built from neon.frag, so the
        /// variants cannot drift apart in what they are told. uGlowSide and
        /// uGlowSideSoftness go to the field bake too: their only readers are
        /// the cut after the bake's return and the culls the bake does not make
        /// (V35), so a compiler that removes dead code removes both, and the
        /// bake's handles for them are then null and ignore the write (I63,
        /// UploadEdgeMaskUniforms). Not for neon-gather.frag, which
        /// shades nothing - it takes @ref uploadShapeUniforms alone. The
        /// gather's own inputs - the sample block, the count and the emission
        /// table - are not here: only the gathering programs have them, and
        /// @ref bindGatherInputs binds them. @p blitOwnsCut is true for a pass
        /// the blit composites (pass 1b and its field bake), which leaves the
        /// one-sided cut and the cutoffs to it, false for the edge ring and its
        /// field bake, which apply both after the grade (uBlitOwnsCut).
        /// @pre @p shader is in use.
        ///
        /// The per-rect values go into @p rectBlock (the RectBlock, packed from
        /// the same @ref NeonShadeUniforms and bound at its binding point
        /// here, so each instance rebinds it before each pass); the pass-level
        /// ones (uMVP, uResolutionScale, uBlitOwnsCut) are plain uniforms.
        void UploadNeonUniforms(NeonRectState &inst, NeonUniforms::Shade &u, UniformBuffer &rectBlock, const glm::mat4 &mvp, float scale,
                                float huePhase, const ShadeLimits &limits, bool blitOwnsCut,
                                const InstanceConfig &config);

        /// The gather's block: the shape at @p scale and zeros for the rest of
        /// the rect, which neon-gather.frag never reads. Bound here.
        void UploadGatherRect(UniformBuffer &rectBlock, float scale, const InstanceConfig &config);

        /// Bind the gather loop's own inputs - the sample block, the count and
        /// the emission table - for @p shader, which is in use. Only the
        /// gather pass runs the loop, so only it has them: @c mLoopSamplesBlock
        /// at its binding, @c uNumSamples (clamped), and the emission atlas on
        /// texture unit 3 as @c uEmission, with @c uEmissionRow the rect's first row.
        void BindGatherInputs(NeonRectState &inst, NeonUniforms::Gather &u, const InstanceConfig &config);

        /// Bind @c mGather.buffer's attachments for @p shader (a neon.frag
        /// program, in use), with @p gatherUV, the map from the pass's vPos
        /// onto the buffer's uv: attachment 0 on texture unit 3 as
        /// @c uGather, attachment 1 - the segments' - on unit 4 as
        /// @c uGatherSeg. With no segments unit 4 gets attachment 0 again,
        /// never read but complete: Apple's driver warns about a sampler bound
        /// to texture 0 whether or not it is read.
        void BindGatherBuffer(NeonRectState &inst, NeonUniforms::GatherRead &u, const UVMap &gatherUV);

        /// Bind this rect's segment and arc blocks to their binding points.
        /// Binding points are context state shared by every rect, so each pass
        /// that shades from the blocks and runs in the caller-framebuffer
        /// phase - the edge ring - calls this itself: another rect's offscreen
        /// phase has rebound them since this rect's own.
        /// @ref packLightBlocks calls it too.
        void BindLightBlocks(NeonRectState &inst);
        /// The one-sided cut and the cutoffs, for @p mask at @p scale: what
        /// neon.frag and the ring field's composite (neon-ring-field.frag)
        /// apply after their tone map, and so the same numbers
        /// to both - the ring's composite has to multiply in exactly what the
        /// ring's own shading would. Pixel-valued, so multiplied by @p scale,
        /// as uploadShapeUniforms' are; a disabled cutoff at its sentinel.
        ///
        /// All six are set on every program that declares them. A compiler
        /// that drops dead code drops some from a program that reads none of
        /// them (Tizen's does: the field bake stops at the grade, ahead of the
        /// cut, and makes no cull, so it never reads uGlowSide or
        /// uGlowSideSoftness - I63; pass 1c's composite culls by side but never
        /// applies the cut's softness). Their handles resolve null there and
        /// the write is ignored, so no program is sent a uniform it lacks and
        /// nothing logs "uniform '...' not found" - what the CutReads switch
        /// used to guard by hand. Apple's GL keeps such a uniform.
        void UploadEdgeMaskUniforms(NeonUniforms::EdgeMask &mask, float scale, const InstanceConfig &config);
        // --- Pass 0: the emission table ---

        /// Stage 1, the emission table (P0), is a run of calls: the atlas
        /// bound as the target, and the emission program in use, ONCE
        /// (@ref BeginEmissionStage) - PipelineState::Opaque applied, no clear -
        /// then @ref DrawEmissionSlice on each rect that wants one, a viewport
        /// of its two rows and its uniforms and a draw, then
        /// @ref EndEmissionStage, which hands the target back from the
        /// context. One render pass for every rect's table.
        void BeginEmissionStage(GLState &state, NeonPrograms &programs, NeonDetail::EmissionAtlas &atlas);

        /// Draws this rect's two rows of the atlas. Between Begin and End.
        void DrawEmissionSlice(NeonRectState &inst);

        void EndEmissionStage(const FrameContext &ctx, NeonPrograms &programs);

        /// Stage 1 for this rect alone: Begin, the slice if wanted, End.
        void RenderEmissionStage(NeonRectState &inst, const FrameContext &ctx);

        /// Allocates the emission atlas @p atlas in the best format the driver
        /// gives (RGBA16F, then RGBA8), once, for every rect: the format list
        /// and the walk are this file's. Called by NeonRenderer::Initialize.
        /// @return false if no format allocates.
        bool AllocateEmissionAtlas(NeonDetail::EmissionAtlas &atlas);
        // --- Pass 0b: the glow coverage table ---

        /// Pass 0b: bake the glow coverage table into @c mGlowCover.buffer -
        /// for each piece of the emitter, the arcs' and the segments' coverage
        /// over that piece's own extent, weighted by the halo's and the bloom's
        /// kernel about a fragment's foot on it (neon-glow-cover.frag, V20 and
        /// V21 in docs/records/review-findings.md).
        /// Retargets the framebuffer and viewport, so it restores both before
        /// returning, and clears both of @c mGlowCover's dirty masks on the
        /// way out. Bakes only the pieces they name, by drawing its quad onto
        /// their rectangles of the table - all of it in one draw when all are
        /// dirty - and, for a piece only one light type dirtied, integrates
        /// that type alone and writes its channels under @c glColorMask,
        /// restoring the host's mask after.
        /// @pre Blending disabled, and the light blocks packed this frame.
        void RenderGlowCoverPass(NeonRectState &inst, const FrameContext &ctx, const InstanceConfig &config);
    } // namespace NeonPasses
}

#endif
