#ifndef _EDGE_LIGHTING_NEON_PASSES_H_
#define _EDGE_LIGHTING_NEON_PASSES_H_

#include "renderer/base-renderer.h"
#include "renderer/neon/neon-rect-state.h"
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
        using NeonDetail::Mesh;
        using NeonDetail::ReducedLayout;
        using NeonDetail::ShadeLimits;
        using NeonDetail::UVMap;

        // --- The passes, in the order a frame runs them -----------------------
        // The order is the frame's (docs/pages/neon-shader-outputs.html), and each
        // neon-pass-*.cpp defines its functions in this header's order. The
        // data dependency is the real contract: pass 0 bakes the
        // table the gather reads, pass 1a's gather buffer is what pass 1b and
        // pass 2c shade from, pass 2a's fill must land before pass 2b
        // composites the glow over it. 2b and 2c cover disjoint areas, so
        // their order between themselves is free. Every offscreen pass (0, 0b,
        // 1a, 1b, and the fields' bakes) runs first, then everything on the
        // caller's framebuffer, so that target is drawn in one unbroken run.

        // STATE OWNERSHIP. Every pass applies the WHOLE PipelineState it draws
        // under through the frame's GLState (offscreen passes Opaque; the
        // composites ApplyCompositeState), so no pass depends on an earlier
        // one's leftover state and nothing here reads the host's.
        // A pass owns its shader, and a pass that RETARGETS the framebuffer
        // restores it (an excursion, unlike a mode). Preconditions each pass
        // relies on are stated in its @pre below.
        //
        // The passes take the pieces of the frame transform they actually use.
        // @ref NeonInstance::PrepareOffscreen derives them once, in SCALED space, so the gather quad
        // and the sample positions agree; the opaque fill is the exception and
        // takes the viewport height, since it always draws at full resolution
        // on the caller's framebuffer.

        // --- Uniform uploads and bindings the passes share ---

        /// The transform and the rect's shape - uMVP, uRectSize,
        /// uCornerRadius - for a program that has them as plain uniforms (the
        /// two field composites) at @p scale.
        /// @pre The program is in use.
        void UploadShapeUniforms(NeonUniforms::Shape &shape, const glm::mat4 &mvp, float scale,
                                 const InstanceConfig &config);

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
        /// shades nothing - it takes @ref UploadShapeUniforms alone. The
        /// gather's own inputs - the sample block, the count and the emission
        /// table - are not here: only the gathering programs have them, and
        /// @ref BindGatherInputs binds them. @p blitOwnsCut is true for a pass
        /// the blit composites (pass 1b and its field bake), which leaves the
        /// one-sided cut and the cutoffs to it, false for the edge ring and its
        /// field bake, which apply both after the grade (uBlitOwnsCut).
        /// @pre @p shader is in use.
        ///
        /// The per-rect values go into @p rectBlock (the RectBlock, packed from
        /// the same @ref NeonShadeUniforms and bound at its binding point
        /// here, so each instance rebinds it before each pass); the pass-level
        /// ones (uMVP, uResolutionScale, uBlitOwnsCut) are plain uniforms.
        void UploadNeonUniforms(NeonRectState &inst, NeonUniforms::Shade &u, UniformBuffer &rectBlock,
                                const glm::mat4 &mvp, float scale,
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
        /// @ref NeonInputs::PackLightBlocks calls it too.
        void BindLightBlocks(NeonRectState &inst);
        /// The one-sided cut and the cutoffs, for @p mask at @p scale: what
        /// neon.frag and the ring field's composite (neon-ring-field.frag)
        /// apply after their tone map, and so the same numbers
        /// to both - the ring's composite has to multiply in exactly what the
        /// ring's own shading would. Pixel-valued, so multiplied by @p scale,
        /// as UploadShapeUniforms' are; a disabled cutoff at its sentinel.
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
        ///
        /// Pass 0 is this draw: it bakes the fragment-invariant
        /// half of the gather into this rect's rows of the atlas, at the clamped
        /// sample count so texel i here is sample i in the gather - see
        /// docs/design/emission-prepass.md. It records what it baked
        /// (@c mEmission.cache) on the way out, so @ref isEmissionTableStale
        /// reads a snapshot written by the only thing that ever writes the
        /// slice.
        void DrawEmissionSlice(NeonRectState &inst);

        void EndEmissionStage(const FrameContext &ctx, NeonPrograms &programs);

        /// Stage 1 for this rect alone: Begin, the slice if wanted, End.
        void RenderEmissionStage(NeonRectState &inst, const FrameContext &ctx);

        /// Allocates the emission atlas @p atlas in the best format the driver
        /// gives (RGBA16F, then RGBA8), once, for every rect: the format list
        /// and the walk are neon-formats.h's. Called by NeonRenderer::Initialize.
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

        // --- Passes 1a, 1f, 1b, 1c and 1r: the offscreen draws ---

        /// Pass 1a: the gather, into @c mGather.buffer (@p texels, at
        /// GetGatherScale), over @c mGatherMesh, drawn through @p mvp - the
        /// gather region's projection from pass 1's scaled rect-local space.
        /// Takes no time:
        /// the loop reads time only through the emission table. Leaves the
        /// buffer bound; @ref RenderOffscreen restores the target.
        /// @pre Blending disabled - the buffer is data.
        /// @return false if the buffer could not be allocated, in which case
        ///         every later glow pass must be skipped.
        bool RenderGatherPass(NeonRectState &inst, const glm::mat4 &mvp, const glm::ivec2 &texels, float scale,
                              const InstanceConfig &config);

        // P1f and P1c - the shading, factored into a hue-invariant field.
        // On a config whose colour-stop alpha cannot move with time, pass 1b's
        // output is tonemap(col * Fa + segColHue * Fs), with only the gathered
        // hues changing from frame to frame (neon-field.frag; Fs is 0 without
        // segments, and a second channel with them - D3) - the
        // blit applies the cut and the cutoffs after it. So the shading splits
        // in two: 1f bakes Fa once the config has held for a frame, offscreen,
        // after the gather; 1c composites it with the gathered hue in pass 1b's
        // place, into the reduced buffer, under a rotating hue (1.1-2.0x on
        // those frames on an AMD Radeon Pro 5300M, I50) and an intensity
        // animation (I56).

        /// Pass 1f: bake the field into @c mGlowField.buffer, @p texels, drawn
        /// through @p mvp - the projection of the field's region at @p scale, a
        /// window of the reduced buffer's grid, which pass 1c reads it over -
        /// reading the gather through
        /// @p gatherUV, as pass 1b reads it. R16F, Fa alone - RG16F, Fa and Fs,
        /// with segments (GetFieldFormat). Leaves the buffer bound;
        /// @ref RenderOffscreen restores the target.
        /// @pre Blending disabled; pass 1a has run or its buffer is current.
        /// @return false if the buffer could not be allocated - the field is
        ///         then never used.
        bool RenderFieldPass(NeonRectState &inst, const glm::mat4 &mvp, const glm::ivec2 &texels,
                             const UVMap &gatherUV, float scale,
                             float huePhase, const InstanceConfig &config);

        /// Pass 1b: the neon on the tight glow quad, shaded from the gather
        /// pass's result, so it must run after it - into @c mScaled,
        /// laid out as @p layout and drawn through @p mvp (the GRID's
        /// projection), the quad landing in @p window, in grid texels (see
        /// SharedBuffer::BeginWrite), with
        /// @c mPrograms.shade, reading @c mGather.buffer through @p gatherUV. Clears that
        /// buffer and leaves it bound; @ref RenderOffscreen restores the target
        /// before phase 2.
        /// @pre Blending DISABLED: the buffer was just cleared and the quad
        ///      covers each texel once, so over would only have added zero, for
        ///      a destination read per texel.
        /// @return false if the reduced target could not be allocated, in
        ///         which case nothing was drawn and passes 2b and 2c must be
        ///         skipped too - they would otherwise composite a stale or
        ///         undefined buffer.
        bool RenderShadePass(NeonRectState &inst, const glm::mat4 &mvp, const ReducedLayout &layout,
                             const glm::ivec4 &window,
                             const UVMap &gatherUV, float huePhase, const InstanceConfig &config);

        /// Pass 1c: in pass 1b's place, the glow quad drawn with
        /// neon-field.frag - the field times the gathered hue, tone-mapped -
        /// into pass 1b's target, @c mScaled as @p layout, sized, bound
        /// and cleared here. The same arguments as @ref RenderShadePass; the
        /// field is multiplied by @p gain
        /// (@c LazyBake::Decision::gain).
        /// @pre Blending disabled.
        /// @return false if the reduced buffer could not be allocated.
        bool RenderFieldCompositePass(NeonRectState &inst, const glm::mat4 &mvp, const ReducedLayout &layout,
                                      const glm::ivec4 &window,
                                      const UVMap &gatherUV, float gain, float scale, const InstanceConfig &config);

        // P1r and P2r - the edge ring, factored into a field of its own.
        // The ring is re-shaded on EVERY frame, still frames included: it
        // draws onto the caller's framebuffer, so there is nothing to reuse.
        // Its output is mask * tonemap(col * Fa + segColHue * Fs) - the mask being the one-sided cut and the
        // cutoffs, which the ring applies after its tone map at full
        // resolution, and a function of the pixel's position alone - so it
        // splits like pass 1b's: pass 1r bakes Fa over the ring alone, at full
        // resolution and packed into its four strips (@ref RingFieldLayout),
        // once the config has held for a frame; pass 2r composites it with the
        // gathered hue in pass 2c's place, and multiplies the mask back in.
        // 1.4-1.9x on still frames and 1.2-1.6x on hue frames on an AMD Radeon
        // Pro 5300M, within 1/255 (I52); the mask since I53.

        /// Pass 1r: bake the ring's field into @c mRingField.buffer, laid out
        /// as @c mRingField.layout - the ring's shading uploaded exactly as
        /// @ref RenderRingPass uploads it, with the hue at 1, drawn once per
        /// strip through that strip's atlas rows as the viewport and a
        /// projection onto them (transposed for the two side strips) - the
        /// box quad @c mRingField.box, not the ring, so every texel of every
        /// strip is baked. Reads
        /// the gather through the full-res map @p gatherUV. Leaves the buffer
        /// bound; @ref RenderOffscreen restores the target.
        /// @pre Blending disabled; pass 1a has run or its buffer is current.
        /// @return false if the buffer could not be allocated.
        bool RenderRingFieldPass(NeonRectState &inst, const UVMap &gatherUV, float huePhase,
                                 const InstanceConfig &config);

        // --- Passes 2a, 2b, 2c and 2r: onto the caller's framebuffer ---

        /// Pass 2a: opaque-mode background fill (its band ring, or a clear), at
        /// FULL resolution on the caller's framebuffer regardless of the
        /// resolution scale - it is a flat shape from an analytic SDF, so
        /// scaling it would only cost it its clean edges. The fragment shader
        /// reads @c gl_FragCoord, so the shape is still derived in window
        /// space - the transform only places the bounding geometry, and the
        /// viewport is what both are expressed in. Caller guards on
        /// @c opaqueMode != NONE.
        ///
        /// Draws @c mFillMesh (the band ring from
        /// @ref NeonInputs::SetupFillGeometry) for every mode whose coverage is
        /// shaped.
        /// A fill that covers every pixel at coverage 1 runs no shader: it is
        /// a scissored @c glClear, bounded by the intersection of the viewport
        /// with the host's own clip (from the state cache). The composite state
        /// has depth and stencil off, so the clear and the quad clip alike.
        void RenderFillPass(NeonRectState &inst, const FrameContext &ctx, const InstanceConfig &config);

        /// Applies the state every composite onto the caller's framebuffer
        /// draws under: PipelineState::PremultipliedOver, confined to the
        /// host's clip (GLState::OnCaller).
        void ApplyCompositeState(NeonRectState &inst);

        /// Pass 2b: bilinear composite of the reduced buffer onto the caller's
        /// framebuffer, AND the one-sided glow cut and the inside/outside
        /// cutoffs, at full resolution, for what pass 1b drew (the ring applies
        /// its own). Covers what can still be lit outside
        /// the edge ring (@c mBlitMesh), which pass 2c draws - and
        /// draws nothing when that is empty.
        ///
        /// The cut lives here rather than in the gather because the gather's
        /// output is upsampled: an edge drawn at resolutionScale is smeared
        /// 1/scale destination pixels each way, across the line as well as
        /// along the lit side. Draws through @p mvp, the full-res transform
        /// @ref Render builds once for this pass and pass 2c together - the
        /// partition depends on both using one matrix, and reads the reduced
        /// buffer through @p scaledUV. @p centerFull is the rect centre in
        /// gl_FragCoord's y-up space, mirrored as @ref RenderFillPass mirrors it.
        /// @pre Premultiplied-over blending, and the caller's framebuffer and
        ///      full-resolution viewport are restored.
        void RenderBlitPass(NeonRectState &inst, const glm::mat4 &mvp, const glm::vec2 &centerFull,
                            const UVMap &scaledUV,
                            const glm::ivec2 &viewportOrigin, const InstanceConfig &config,
                            const SharedBuffer &source, Mesh &mesh);

        /// Pass 2c: the edge ring. Re-shades the ring at FULL resolution with
        /// @c mPrograms.ring, which takes the gather's result from
        /// @c mGather.buffer instead of running the gather - so the filament,
        /// the cut and the cutoffs near the line come out at full resolution,
        /// while the expensive loop ran once, coarsely. Reads it through
        /// @p gatherUV, the gather region's map from full-res rect-local px.
        /// Draws @c mRingMesh, which
        /// shares its edges with what pass 2b drew, through the same @p mvp.
        /// @pre Premultiplied-over blending; the caller's framebuffer and
        ///      full-resolution viewport are restored; pass 1 succeeded.
        void RenderRingPass(NeonRectState &inst, const glm::mat4 &mvp, const UVMap &gatherUV, float huePhase,
                            const glm::ivec2 &viewportOrigin,
                            const InstanceConfig &config);

        /// Pass 2r: in pass 2c's place, @c mRingMesh drawn through
        /// @p mvp - the matrix the blit drew with, so the partition holds -
        /// with the ring field's composite: the field times @p gain times the
        /// gathered hue, tone-mapped, times the one-sided cut and the cutoffs,
        /// which it takes from @p config as the ring's own shading does.
        /// @pre Premultiplied-over blending; the caller's framebuffer and
        ///      full-resolution viewport are restored.
        void RenderRingFieldCompositePass(NeonRectState &inst, const glm::mat4 &mvp, const UVMap &gatherUV, float gain,
                                          const glm::ivec2 &viewportOrigin, const InstanceConfig &config);

        // --- The summed frame (several rects) ---

        /// This rect as the batched composites read it, from what the
        /// offscreen phase left.
        void FillBatchRect(const NeonRectState &inst, NeonBatchRect &out);

        /// Pass 2a alone: this rect's opaque fill, if it has one.
        void RenderFill(NeonRectState &inst, const FrameContext &ctx);

        /// Pass 2c of a summed frame: this rect's ring, shading its own light
        /// at full resolution and adding the others' windows (bound, with the
        /// BatchBlock, by the caller). @p self is its index in that block.
        void RenderBatchRing(NeonRectState &inst, const FrameContext &ctx, int self);

        /// Draw this rect's crossing tiles (@p block, at index @p self) into
        /// the bound atlas: its ring's light, linear and unmasked, from the
        /// ring field when the ring is drawn from it this frame and shaded
        /// otherwise. Needs what RenderBatchRing needs but the windows.
        bool RenderBatchTiles(NeonRectState &inst, const NeonBatchBlockData &block, int self);

        /// Whether @p atlas still holds exactly what @ref RenderBatchTiles
        /// would draw for this rect now, so that it need not run.
        /// @pre the rect has tiles in @p block, and @p atlas is allocated.
        bool AreBatchTilesCurrent(NeonRectState &inst, const NeonBatchBlockData &block, int self,
                                  const Framebuffer &atlas);

        /// Record that @ref RenderBatchTiles drew them.
        void CommitBatchTiles(NeonRectState &inst, const NeonBatchBlockData &block, int self, const Framebuffer &atlas);

        /// The summed frame's blit where this rect alone, or no mask, is at
        /// play: its ordinary blit of @p sum, the shared buffer, over
        /// @p vertices (effect-frame px, a NeonBatchCells::Plan list).
        void RenderBatchPlain(NeonRectState &inst, const FrameContext &ctx, const std::vector<float> &vertices,
                              const SharedBuffer &sum);

        /// The rest of that blit: neon-batch-blit.frag over @p vertices, the
        /// windows and the BatchBlock bound by the caller. One rect draws
        /// them for all.
        void RenderBatchMixed(NeonRectState &inst, const FrameContext &ctx, const std::vector<float> &vertices);

        /// Effect-frame triangles into @p mesh as rect-local ones; false when
        /// there is nothing to draw.
        bool UploadFrameVertices(NeonRectState &inst, Mesh &mesh, const glm::ivec2 &viewport,
                                 const std::vector<float> &vertices);

        // --- The offscreen phase's stages (C2a) ---

        // THE OFFSCREEN PHASE AS STAGES (C2a)
        // @ref NeonInstance::RenderOffscreen is these in order for ONE rect. A layer of
        // several rects (NeonRenderer) calls each stage on every rect before
        // the next, so a pass kind's draws sit together instead of each rect
        // running all its passes in turn. Every decision, key and pass is
        // the rect's own and unchanged; passes of different rects are
        // independent, so the frame is byte-identical. Binding points and
        // texture units are global to the context and another rect's stage ran
        // in between, so each stage rebinds what its draws read. A stage
        // after a stage that decided nothing to draw does nothing.

        /// Stage 2: the glow coverage table (P0b, P0s, P0f), if stale.
        void RenderCoverStage(NeonRectState &inst, const FrameContext &ctx);

        /// Stage 3: the gather (P1a), if stale.
        void RenderGatherStage(NeonRectState &inst, const FrameContext &ctx);

        /// Stage 4: the reduced buffer (P1b), or the field's bake and
        /// composite (P1f, P1c), if stale.
        void RenderShadeStage(NeonRectState &inst, const FrameContext &ctx);

        /// Stage 5: the edge ring's field bake (P1r), then the target back
        /// from @p ctx, the skip records and the shared buffer's readiness,
        /// and what @ref Render needs in @c mFrame.
        void FinishOffscreen(NeonRectState &inst, const FrameContext &ctx);
    } // namespace NeonPasses
}

#endif
