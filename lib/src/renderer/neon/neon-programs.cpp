#include "renderer/neon/neon-programs.h"
#include "shaders.h"
#include "util/log-util.h"

namespace EdgeLighting
{
    using NeonDetail::ARC_BLOCK_BINDING;
    using NeonDetail::BATCH_BLOCK_BINDING;
    using NeonDetail::LOOP_SAMPLES_BLOCK_BINDING;
    using NeonDetail::RECT_BLOCK_BINDING;
    using NeonDetail::SEGMENT_BLOCK_BINDING;

    bool NeonPrograms::EnsureEmissionProgram()
    {
        // The one program every frame uses, so it is built in Initialize. Every
        // other one is built the first time a frame needs it.
        return ensureProgram(emission, ShaderSource::NEON_EMISSION_FRAG_SRC, "NeonRenderer.Emission",
                             PROGRAM_EMISSION, BLOCK_SEGMENT | BLOCK_ARC, "the neon layer is disabled",
                             [this](ShaderProgram &p) { emissionUniforms = NeonUniforms::Emission::Link(p); });
    }

    bool NeonPrograms::ensureProgram(ShaderProgram &program, const char *fragSrc, const char *name,
                                     unsigned int programBit, unsigned int blocks, const char *consequence,
                                     const std::function<void(ShaderProgram &)> &link)
    {
        if (program.IsValid())
        {
            return true;
        }
        // Tried and failed before: a retry would cost a full compile on every frame
        // of a path that can never draw.
        if ((mFailedPrograms & programBit) != 0)
        {
            return false;
        }

        program = ShaderProgram(ShaderSource::QUAD_VERT_SRC, fragSrc, name);
        if (!program.IsValid())
        {
            mFailedPrograms |= programBit;
            LOG_E("NeonRenderer: %s failed to compile/link - %s.", name, consequence);
            return false;
        }
        // Each block at its one binding, and only where the source declares it:
        // binding one a program does not declare logs an error.
        if ((blocks & BLOCK_SEGMENT) != 0)
        {
            program.SetUniformBlockBinding("SegmentBlock", SEGMENT_BLOCK_BINDING);
        }
        if ((blocks & BLOCK_ARC) != 0)
        {
            program.SetUniformBlockBinding("ArcBlock", ARC_BLOCK_BINDING);
        }
        if ((blocks & BLOCK_SAMPLES) != 0)
        {
            program.SetUniformBlockBinding("LoopSamplesBlock", LOOP_SAMPLES_BLOCK_BINDING);
        }
        if ((blocks & BLOCK_RECT) != 0)
        {
            program.SetUniformBlockBinding("RectBlock", RECT_BLOCK_BINDING);
        }
        if ((blocks & BLOCK_BATCH) != 0)
        {
            program.SetUniformBlockBinding("BatchBlock", BATCH_BLOCK_BINDING);
        }
        if (link)
        {
            link(program);
        }
        return true;
    }

    bool NeonPrograms::EnsureGlowPrograms()
    {
        // The shading is compiled TWICE, one program object for pass 1b at the
        // reduced scale and one for the edge ring at full resolution, so that each
        // draws ONE render target in one blend state per frame. One program drawing
        // an offscreen buffer unblended and the caller's framebuffer blended
        // measured 93-624x slower on the AMD macOS driver
        // (docs/design/neon-resolution-scale-plan.md section 7, build AB). Do not
        // merge them.
        const char *noGlow = "the glow is not drawn";
        return ensureProgram(gather, ShaderSource::NEON_GATHER_FRAG_SRC, "NeonRenderer.Gather",
                             PROGRAM_GATHER, BLOCK_SEGMENT | BLOCK_SAMPLES | BLOCK_RECT, noGlow,
                             [this](ShaderProgram &p) { gatherUniforms = NeonUniforms::Gather::Link(p); }) &&
               ensureProgram(shade, ShaderSource::NEON_FRAG_SRC, "NeonRenderer.Shade",
                             PROGRAM_SHADE, BLOCK_SEGMENT | BLOCK_ARC | BLOCK_RECT, noGlow,
                             [this](ShaderProgram &p) { shadeUniforms = NeonUniforms::Shade::Link(p, false, true); }) &&
               ensureProgram(ring, ShaderSource::NEON_FRAG_SRC, "NeonRenderer.Ring",
                             PROGRAM_RING, BLOCK_SEGMENT | BLOCK_ARC | BLOCK_RECT, noGlow,
                             [this](ShaderProgram &p) { ringUniforms = NeonUniforms::Shade::Link(p, true, true); }) &&
               ensureProgram(blit, ShaderSource::NEON_BLIT_FRAG_SRC, "NeonRenderer.Blit",
                             PROGRAM_BLIT, 0, noGlow,
                             [this](ShaderProgram &p) { blitUniforms = NeonUniforms::Blit::Link(p); });
    }

    bool NeonPrograms::EnsureGlowCoverProgram()
    {
        // Built on first use: a large program (~10 ms on an AMD Radeon Pro 5300M)
        // that a uniformly lit ring never needs.
        //
        // The shared vertex shader over the NDC quad, the fragment shader keyed off
        // gl_FragCoord, as in the emission pre-pass.
        return ensureProgram(glowCover, ShaderSource::NEON_GLOW_COVER_FRAG_SRC, "NeonRenderer.GlowCover",
                             PROGRAM_GLOW_COVER, BLOCK_SEGMENT | BLOCK_ARC, "a partly lit ring will draw no glow",
                             [this](ShaderProgram &p) { glowCoverUniforms = NeonUniforms::GlowCover::Link(p); });
    }

    bool NeonPrograms::EnsureGlowCoverFillProgram()
    {
        // A fill that will not build is no reason to draw no glow: the rect sends
        // its segments back into the main table's bake.
        return ensureProgram(glowCoverFill, ShaderSource::NEON_GLOW_COVER_FILL_FRAG_SRC,
                             "NeonRenderer.GlowCoverFill", PROGRAM_GLOW_COVER_FILL, 0,
                             "segments are baked into the glow coverage table directly",
                             [this](ShaderProgram &p) { glowCoverFillUniforms = NeonUniforms::GlowCoverFill::Link(p); });
    }

    bool NeonPrograms::EnsureFieldPrograms()
    {
        // The bake is the shading (neonShade) with fieldBake set: hue 1 in, field
        // out. It takes the arc block but, not gathering, no sample block. One
        // object for both scales: it only ever draws a field buffer, unblended.
        const char *direct = "the glow is shaded directly";
        if (!ensureProgram(fieldBake, ShaderSource::NEON_FIELD_BAKE_FRAG_SRC, "NeonRenderer.Field",
                           PROGRAM_FIELD_BAKE, BLOCK_SEGMENT | BLOCK_ARC | BLOCK_RECT, direct,
                           [this](ShaderProgram &p) { fieldBakeUniforms = NeonUniforms::Shade::Link(p, false, false); }) ||
            !ensureProgram(fieldComposite, ShaderSource::NEON_FIELD_FRAG_SRC, "NeonRenderer.FieldComposite",
                           PROGRAM_FIELD_COMPOSITE, 0, direct,
                           [this](ShaderProgram &p) { fieldCompositeUniforms = NeonUniforms::FieldComposite::Link(p); }))
        {
            return false;
        }
        return true;
    }

    bool NeonPrograms::EnsureRingFieldCompositeProgram()
    {
        return ensureProgram(ringFieldComposite, ShaderSource::NEON_RING_FIELD_FRAG_SRC,
                             "NeonRenderer.RingFieldComposite", PROGRAM_RING_FIELD_COMPOSITE, 0,
                             "the ring is shaded directly",
                             [this](ShaderProgram &p) { ringFieldCompositeUniforms = NeonUniforms::RingFieldComposite::Link(p); });
    }

    bool NeonPrograms::EnsureCombineProgram()
    {
        // Only a frame with two or more rects drawing combines their buffers;
        // one rect's buffer IS the shared buffer and needs no program.
        return ensureProgram(combine, ShaderSource::NEON_COMBINE_FRAG_SRC, "NeonRenderer.Combine",
                             PROGRAM_COMBINE, 0, "the shared neon buffer is not drawn for two or more rects",
                             [this](ShaderProgram &p) {
                                 combineUniforms = CombineUniforms{p.Resolve<glm::mat4>("uMVP"),
                                                                   p.Resolve<int>("uCombineSource"),
                                                                   p.Resolve<glm::vec2>("uSourceOrigin")};
                             });
    }

    bool NeonPrograms::EnsureBatchPrograms()
    {
        const char *over = "the rects' glows are composited over each other rather than added";
        return ensureProgram(resolve, ShaderSource::NEON_RESOLVE_FRAG_SRC, "NeonRenderer.Resolve",
                             PROGRAM_RESOLVE, 0, over,
                             [this](ShaderProgram &p) { resolveUniforms = NeonUniforms::Resolve::Link(p); }) &&
               ensureProgram(batchBlit, ShaderSource::NEON_BATCH_BLIT_FRAG_SRC, "NeonRenderer.BatchBlit",
                             PROGRAM_BATCH_BLIT, BLOCK_BATCH, over,
                             [this](ShaderProgram &p) { batchBlitUniforms = NeonUniforms::BatchBlit::Link(p); }) &&
               ensureProgram(batchRing, ShaderSource::NEON_BATCH_RING_FRAG_SRC, "NeonRenderer.BatchRing",
                             PROGRAM_BATCH_RING, BLOCK_SEGMENT | BLOCK_ARC | BLOCK_RECT | BLOCK_BATCH, over,
                             [this](ShaderProgram &p) { batchRingUniforms = NeonUniforms::BatchRing::Link(p); }) &&
               ensureProgram(batchRingField, ShaderSource::NEON_BATCH_RING_FIELD_FRAG_SRC,
                             "NeonRenderer.BatchRingField", PROGRAM_BATCH_RING_FIELD, BLOCK_BATCH, over,
                             [this](ShaderProgram &p) {
                                 batchRingFieldUniforms = NeonUniforms::BatchRingField::Link(p);
                             }) &&
               // The crossing tiles' own objects: they draw our atlas unblended,
               // never the caller's framebuffer (see EnsureGlowPrograms).
               ensureProgram(batchTile, ShaderSource::NEON_BATCH_TILE_FRAG_SRC, "NeonRenderer.BatchTile",
                             PROGRAM_BATCH_TILE, BLOCK_SEGMENT | BLOCK_ARC | BLOCK_RECT, over,
                             [this](ShaderProgram &p) { batchTileUniforms = NeonUniforms::BatchTile::Link(p); }) &&
               ensureProgram(batchTileField, ShaderSource::NEON_BATCH_TILE_FIELD_FRAG_SRC,
                             "NeonRenderer.BatchTileField", PROGRAM_BATCH_TILE_FIELD, 0, over,
                             [this](ShaderProgram &p) {
                                 batchTileFieldUniforms = NeonUniforms::BatchTileField::Link(p);
                             });
    }

    bool NeonPrograms::EnsureFillProgram()
    {
        // Built on first use: a host that never sets an OpaqueMode, or whose fill
        // is always a clear, never compiles it.
        return ensureProgram(fill, ShaderSource::NEON_FILL_FRAG_SRC, "NeonRenderer.Fill",
                             PROGRAM_FILL, 0, "opaque mode will draw no fill",
                             [this](ShaderProgram &p) { fillUniforms = NeonUniforms::Fill::Link(p); });
    }

    void NeonPrograms::SetupFullscreenQuad()
    {
        // Static NDC quad, shared by the offscreen passes that place it with the
        // viewport or a transform of their own: the emission bake, the coverage
        // table's bakes and the shared buffer's combine and resolve.
        // clang-format off
        float ndc[] = {
            -1.0f,  1.0f,  -1.0f, -1.0f,   1.0f, -1.0f,
            -1.0f,  1.0f,   1.0f, -1.0f,   1.0f,  1.0f,
        };
        // clang-format on
        fullscreenVertexArray.SetVertexData(ndc, sizeof(ndc));
        fullscreenVertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
    }
}
