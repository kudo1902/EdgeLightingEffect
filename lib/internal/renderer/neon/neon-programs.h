#ifndef _EDGE_LIGHTING_NEON_PROGRAMS_H_
#define _EDGE_LIGHTING_NEON_PROGRAMS_H_

#include "gl/shader-program.h"
#include "gl/vertex-array.h"
#include "renderer/neon/neon-uniforms.h"
#include <functional>

namespace EdgeLighting
{
    namespace NeonDetail
    {
        /// The uniform-block binding points, one per block and the same in
        /// every program that declares it: @ref NeonPrograms binds each
        /// program's blocks to these by name, and the passes bind the buffers
        /// to them (UniformBuffer::BindBase) before they draw. "The bakes"
        /// below are the emission table's and the glow coverage table's;
        /// "neon.frag" is every program built from it.
        constexpr GLuint SEGMENT_BLOCK_BINDING = 0;      ///< SegmentBlock: the gather, neon.frag and both bakes.
        constexpr GLuint LOOP_SAMPLES_BLOCK_BINDING = 1; ///< LoopSamplesBlock: the gather only.
        constexpr GLuint ARC_BLOCK_BINDING = 2;          ///< ArcBlock: neon.frag and both bakes.
        constexpr GLuint RECT_BLOCK_BINDING = 4;         ///< RectBlock: the gather, neon.frag and the field bake (3 is the flare's ghosts).
        constexpr GLuint BATCH_BLOCK_BINDING = 5;        ///< BatchBlock: the batched blit and rings.
        /// The first of the texture units the rects' linear windows are bound
        /// to (uWindow0..3), above every unit a ring's own shading uses.
        constexpr int BATCH_WINDOW_UNIT = 8;
        /// The crossing atlas, after the four windows.
        constexpr int BATCH_TILE_UNIT = 12;
    }

    /// The GL objects every neon rect draws with, which depend on no rect:
    /// the twelve programs, the record of which of them failed to build, and
    /// the NDC quad two of the passes draw. Owned by @ref NeonRenderer and
    /// handed by reference to each @ref NeonInstance, so several rects share
    /// one set of programs - each program is a 70-125 ms first-draw stall on
    /// the drivers measured, and it is built once, not once per rect.
    ///
    /// @par Built on first use
    /// Only the emission pre-pass's program is built at
    /// @ref NeonRenderer::Initialize; every other is built by the first frame
    /// that needs it, through the @c Ensure* method that names it, exactly as
    /// before the split. A program that fails to compile is logged once,
    /// recorded here and never retried: a broken driver costs one compile and
    /// one log line, not one per frame. The methods return false in that case
    /// and the caller degrades (the glow is skipped, the frame draws the fill
    /// alone). What a failure means for a rect's own state - a field that is
    /// never used, segments baked straight into the coverage table - is the
    /// rect's to record: see the wrappers in @ref NeonInstance.
    ///
    /// @par One object per target
    /// The shading is compiled twice from one source (@c shade for pass 1b and
    /// @c ring for the edge ring) and the ring field's composite is its own
    /// object, so each program draws ONE render target in one blend state per
    /// frame (docs/design/neon-resolution-scale-plan.md section 7, build AB:
    /// measured 93-624x slower on the AMD macOS driver otherwise). N rects
    /// drawing one program into N targets in the same state is the case the
    /// multi-rect plan expects to be fine and times first.
    class NeonPrograms
    {
    public:
        /// neon-combine.frag's uniforms.
        typedef struct CombineUniforms
        {
            Uniform<glm::mat4> mvp;
            Uniform<int> source;
            Uniform<glm::vec2> sourceOrigin; ///< Whole texels; a vec2 in the shader.
        } CombineUniforms;

        /// Build the emission pre-pass's program, the one every frame uses.
        /// Called from @ref NeonRenderer::Initialize, whose failure it fails.
        bool EnsureEmissionProgram();

        /// Make sure every program the glow draws with is built, building any
        /// that are not: neon-gather.frag, neon.frag twice (pass 1b and the
        /// ring - one program object per target) and the blit. Lazy rather
        /// than at Initialize, so a host that never enables the glow never
        /// compiles them. False if any of them failed, in which case the
        /// glow is skipped and the frame degrades to the fill.
        bool EnsureGlowPrograms();

        /// Make sure the glow coverage bake (neon-glow-cover.frag) is built,
        /// building it if not. Called only on a frame that will bake the
        /// table, so a host whose ring is lit uniformly never compiles it. A
        /// failed build is recorded and never retried, and the frame draws
        /// the fill alone, as for a path program.
        bool EnsureGlowCoverProgram();

        /// The segment table's fill program (neon-glow-cover-fill.frag, pass
        /// 0f), built on the first frame whose segments get a table of their
        /// own. False on a failure, which the rect answers by baking its
        /// segments into the main table for good
        /// (@c NeonDetail::GlowCoverTable::fillUnavailable).
        bool EnsureGlowCoverFillProgram();

        /// Make sure the field's two programs - neon-field-bake.frag and
        /// neon-field.frag - are built, building them if not. Called on
        /// every frame whose config the field can serve, so they are built on
        /// the first such frame - which shades directly, and is compiling its
        /// path's programs too - rather than stalling the bake frame after it.
        /// False on a failure; the rect then never uses its field and the
        /// shading draws as before.
        bool EnsureFieldPrograms();

        /// Make sure the ring field's composite (neon-ring-field.frag) is
        /// built. The bake it reads is @ref EnsureFieldPrograms's.
        bool EnsureRingFieldCompositeProgram();

        /// Make sure the shared buffer's combine program (neon-combine.frag) is
        /// built. Called only on a frame that combines two or more rects'
        /// buffers, so a host with one rect never compiles it. False on a
        /// failure, which the layer answers by leaving the combined buffer
        /// not ready (a reader then sees no neon image) - the rects' own
        /// frames are unaffected.
        bool EnsureCombineProgram();

        /// Make sure the opaque fill (black-rect.frag) is built, building it if
        /// not. Called only when a fill draws through the shader, so a host
        /// with no fill, or one a clear stands in for, never compiles it.
        bool EnsureFillProgram();
        /// The programs the summed-glow frame draws with: the resolve, the
        /// batched blit and the two batched rings. Built on the first frame
        /// with two or more rects drawing.
        bool EnsureBatchPrograms();

        /// Upload the static NDC quad the fullscreen passes draw. Called once from
        /// @ref NeonRenderer::Initialize "NeonRenderer::Initialize": the quad is in
        /// clip space, so it is independent of every rect's geometry, the viewport
        /// and the resolution scale, and never needs rebuilding.
        void SetupFullscreenQuad();

        /// The context was lost: every program is stale (the wrappers forgot
        /// them) and none of them failed - a failure recorded against the old
        /// context says nothing about the new one - so every build is retried.
        void OnContextLost() { mFailedPrograms = 0; }

        // --- Programs: every one built through ensureProgram -----------------
        ShaderProgram emission;           ///< P0, neon-emission.frag. Built in Initialize.
        ShaderProgram glowCover;          ///< P0b and P0s, neon-glow-cover.frag. Built on the first frame that bakes the table.
        ShaderProgram glowCoverFill;      ///< P0f, neon-glow-cover-fill.frag. Built on the first frame with a segment table.
        ShaderProgram gather;             ///< P1a, neon-gather.frag. Built on the first frame.
        ShaderProgram shade;              ///< P1b, neon.frag, into the reduced buffer. Built on the first frame.
        ShaderProgram fieldBake;          ///< P1f and P1r, neon-field-bake.frag. Built on the first field-eligible frame.
        ShaderProgram fieldComposite;     ///< P1c, neon-field.frag. Built with it.
        ShaderProgram combine;            ///< neon-combine.frag, into the combined shared buffer. Built on the first frame with two or more rects drawing.
        ShaderProgram fill;               ///< P2a, black-rect.frag. Built the first time a fill draws through it.
        ShaderProgram blit;               ///< P2b, neon-blit.frag. Built on the first frame.
        ShaderProgram ring;               ///< P2c, neon.frag again, its own object - see EnsureGlowPrograms. Built on the first frame.
        ShaderProgram ringFieldComposite; ///< P2r, neon-ring-field.frag. Its own object - it draws the caller's framebuffer, blended, in the frame pass 1c draws the reduced buffer unblended. Built on the first ring-field-eligible frame.

        // --- Uniform handles, one struct per program, resolved by the
        //     Ensure* call that builds the program (ensureProgram's @c link).
        ShaderProgram resolve;            ///< neon-resolve.frag, the linear sum into the shared buffer.
        ShaderProgram batchBlit;          ///< neon-batch-blit.frag.
        ShaderProgram batchRing;          ///< neon-batch-ring.frag.
        ShaderProgram batchRingField;     ///< neon-batch-ring-field.frag.
        ShaderProgram batchTile;          ///< neon-batch-tile.frag.
        ShaderProgram batchTileField;     ///< neon-batch-tile-field.frag.
        CombineUniforms combineUniforms;
        NeonUniforms::Resolve resolveUniforms;
        NeonUniforms::BatchBlit batchBlitUniforms;
        NeonUniforms::BatchRing batchRingUniforms;
        NeonUniforms::BatchRingField batchRingFieldUniforms;
        NeonUniforms::BatchTile batchTileUniforms;
        NeonUniforms::BatchTileField batchTileFieldUniforms;
        NeonUniforms::Emission emissionUniforms;
        NeonUniforms::GlowCover glowCoverUniforms;
        NeonUniforms::GlowCoverFill glowCoverFillUniforms;
        NeonUniforms::Gather gatherUniforms;
        NeonUniforms::Shade shadeUniforms;           ///< Pass 1b, @c shade.
        NeonUniforms::Shade ringUniforms;            ///< The edge ring, @c ring - the same source, its own object and its own handles.
        NeonUniforms::Shade fieldBakeUniforms;       ///< @c fieldBake: neonShade stopped at the grade.
        NeonUniforms::FieldComposite fieldCompositeUniforms;
        NeonUniforms::RingFieldComposite ringFieldCompositeUniforms;
        NeonUniforms::Fill fillUniforms;
        NeonUniforms::Blit blitUniforms;

        VertexArray fullscreenVertexArray{"NeonRenderer.Fullscreen"}; ///< NDC quad: emission bake, and the ALL-mode opaque fill when a clear cannot stand in.

    private:
        /// Bits of @c mFailedPrograms, one per program, each passed to
        /// @ref ensureProgram with its program. The values only have to be
        /// distinct; nothing stores or orders them.
        static constexpr unsigned int PROGRAM_GATHER = 1u << 0;               ///< @c gather, P1a.
        static constexpr unsigned int PROGRAM_SHADE = 1u << 1;                ///< @c shade, P1b.
        static constexpr unsigned int PROGRAM_BLIT = 1u << 2;                 ///< @c blit, P2b.
        static constexpr unsigned int PROGRAM_RING = 1u << 3;                 ///< @c ring, P2c.
        static constexpr unsigned int PROGRAM_GLOW_COVER = 1u << 4;           ///< @c glowCover, P0b.
        static constexpr unsigned int PROGRAM_FIELD_BAKE = 1u << 5;           ///< @c fieldBake, P1f and P1r.
        static constexpr unsigned int PROGRAM_FIELD_COMPOSITE = 1u << 6;      ///< @c fieldComposite, P1c.
        static constexpr unsigned int PROGRAM_RING_FIELD_COMPOSITE = 1u << 7; ///< @c ringFieldComposite, P2r.
        static constexpr unsigned int PROGRAM_FILL = 1u << 8;                 ///< @c fill, P2a.
        static constexpr unsigned int PROGRAM_EMISSION = 1u << 9;             ///< @c emission, P0 - built in Initialize, whose failure fails it.
        static constexpr unsigned int PROGRAM_GLOW_COVER_FILL = 1u << 10;     ///< @c glowCoverFill, P0f.
        static constexpr unsigned int PROGRAM_COMBINE = 1u << 11;             ///< @c combine.
        static constexpr unsigned int PROGRAM_RESOLVE = 1u << 12;             ///< @c resolve.
        static constexpr unsigned int PROGRAM_BATCH_BLIT = 1u << 13;          ///< @c batchBlit.
        static constexpr unsigned int PROGRAM_BATCH_RING = 1u << 14;          ///< @c batchRing.
        static constexpr unsigned int PROGRAM_BATCH_RING_FIELD = 1u << 15;    ///< @c batchRingField.
        static constexpr unsigned int PROGRAM_BATCH_TILE = 1u << 16;          ///< @c batchTile.
        static constexpr unsigned int PROGRAM_BATCH_TILE_FIELD = 1u << 17;    ///< @c batchTileField.

        /// Uniform blocks a program declares, for @ref ensureProgram.
        static constexpr unsigned int BLOCK_SEGMENT = 1u << 0; ///< SegmentBlock
        static constexpr unsigned int BLOCK_ARC = 1u << 1;     ///< ArcBlock
        static constexpr unsigned int BLOCK_SAMPLES = 1u << 2; ///< LoopSamplesBlock
        static constexpr unsigned int BLOCK_RECT = 1u << 3;    ///< RectBlock
        static constexpr unsigned int BLOCK_BATCH = 1u << 4;   ///< BatchBlock

        /// Build @p program from @p fragSrc over neon.vert, once - every
        /// program goes through here. Returns true if it is ready. A failed
        /// build is recorded in @c mFailedPrograms under @p programBit, logged
        /// once with @p consequence, and never retried, so a broken driver
        /// costs one compile and one log line, not one per frame. @p blocks
        /// (@c BLOCK_*) names the uniform blocks the source declares, each
        /// bound to its binding point.
        ///
        /// @p link runs once, right after a successful build, with the new
        /// program: it resolves that program's uniform handles. A program that
        /// is already built (or never will be) does not run it again, so a
        /// handle's value cache lives exactly as long as the program it caches.
        bool ensureProgram(ShaderProgram &program, const char *fragSrc, const char *name, unsigned int programBit,
                           unsigned int blocks, const char *consequence,
                           const std::function<void(ShaderProgram &)> &link = nullptr);

        /// @c PROGRAM_* bits of the programs that failed to build - see
        /// @ref ensureProgram.
        unsigned int mFailedPrograms = 0;
    };
}

#endif
