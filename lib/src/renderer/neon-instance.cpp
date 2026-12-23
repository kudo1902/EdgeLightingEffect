#include "renderer/neon-instance.h"
#include "renderer/neon-batch-cells.h"
#include "renderer/neon-rect-block.h"
#include "renderer/neon-tuning.h"
#include "renderer/mesh-upload.h"
#include "neon/neon-geometry.h"
#include "neon/neon-glow-cover-layout.h"
#include "animation/clock.h"
#include "core/format-tier-walk.h"
#include "util/geometry-utils.h"
#include "shaders.h"
#include "util/log-util.h"
#include "util/gl-utils.h"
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
        // The pure helpers live in neon/neon-geometry.h and
        // neon/neon-glow-cover-layout.h; this file keeps what touches GL.
        using namespace NeonGeometry;

        // The value types the header declares for NeonRenderer's members
        // (neon-instance.h, NeonDetail), named here unqualified so the helpers
        // below spell them the same way as the member definitions.
        using NeonDetail::Annulus;
        using NeonDetail::BufferRegion;
        using NeonDetail::ReducedLayout;
        using NeonDetail::GlowCoverLayout;
        using NeonDetail::UVMap;

        /// The uniform-block binding points, one per block and the same in
        /// every program that declares it: NeonInstance::ensureProgram binds
        /// each program's blocks to these by name, and the passes bind the
        /// buffers to them (UniformBuffer::BindBase) before they draw. "The
        /// bakes" below are the emission table's and the glow coverage
        /// table's; "neon.frag" is every program built from it.
        using NeonDetail::ARC_BLOCK_BINDING;

        using NeonDetail::LOOP_SAMPLES_BLOCK_BINDING;
    using NeonDetail::RECT_BLOCK_BINDING;

        using NeonDetail::SEGMENT_BLOCK_BINDING;

        /// One candidate texture format for a buffer that walks a list - the
        /// emission table, the glow coverage table and the gather buffer (see
        /// ResizeInBestFormat).
        typedef struct TargetFormat
        {
            GLint internalFormat; ///< The sized internal format, e.g. GL_RGBA16F.
            GLenum format;        ///< The pixel format of a transfer, e.g. GL_RGBA.
            GLenum type;          ///< Its component type, e.g. GL_HALF_FLOAT.
            const char *name;     ///< For the fallback log line.
        } TargetFormat;

        /// Emission-table formats in PREFERENCE ORDER, best first.
        ///
        /// RGBA16F leads because row 0 carries Arc::intensity and row 1 sums
        /// stacked SegmentBoost::boost values, both of which exceed 1.0 in
        /// ordinary use. GLES 3.0 exposes float colour-renderability only
        /// through an extension, so RGBA8 follows for drivers that refuse it -
        /// the picture is otherwise identical, but highlights above 1.0 clamp.
        ///
        /// Adding a candidate is adding a row; ResizeInBestFormat walks whatever
        /// is here.
        ///
        /// WHY ONLY THIS BUFFER, GLOW_COVER_FORMATS, GATHER_FORMATS AND
        /// ScaledTarget::DefaultFormats HAVE A LIST. They are the only ones that ask for a
        /// format a conforming driver may refuse. RGBA8 - what
        /// LensFlareRenderer's scaled buffer and OffscreenCapture take - is
        /// mandatory colour-renderable in both GL 3.3 core and GLES 3.0, so
        /// there is nothing for those to fall back FROM, and nothing to fall
        /// back TO either: an RGBA8 failure is out-of-memory or a broken
        /// driver, which no other format fixes. They bail instead, and should.
        ///
        /// This one stores arc intensity and stacked segment boosts, which
        /// routinely exceed 1.0; the gather buffer stores data that a shading
        /// pass re-amplifies; the reduced buffer stores output, in [0, 1], but
        /// output the blit dithers on its way out (R7), which 8 bits of storage
        /// would already have rounded - see ScaledTarget::DefaultFormats.
        constexpr TargetFormat EMISSION_FORMATS[] = {
            {GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, "RGBA16F"},
            {GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, "RGBA8"},
        };

        /// Glow-coverage-table formats in PREFERENCE ORDER, best first - walked
        /// by @ref NeonInstance::ensureGlowCoverBuffer. Float for the same
        /// reason as the emission table: the table stores arc coverage TIMES
        /// Arc::intensity, which is unbounded. It is written encoded
        /// c / (1 + c), as the gather buffer is, so the RGBA8 row loses
        /// precision rather than clamping. Half float is texture-filterable in
        /// GLES 3.0 core, which the consumer's linear fetch needs.
        constexpr TargetFormat GLOW_COVER_FORMATS[] = {
            {GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, "RGBA16F"},
            {GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, "RGBA8"},
        };

        /// The same list, row for row, with two channels: the table of a config
        /// with no segments, whose .b / .a (the segments' halo and bloom
        /// coverage) are zero at every texel - half the memory, and half the
        /// bytes per fetch. A row's index is its precision tier in both lists,
        /// so one refused tier (mGlowCover.format) holds for both.
        constexpr TargetFormat GLOW_COVER_FORMATS_RG[] = {
            {GL_RG16F, GL_RG, GL_HALF_FLOAT, "RG16F"},
            {GL_RG8, GL_RG, GL_UNSIGNED_BYTE, "RG8"},
        };

        static_assert(std::size(GLOW_COVER_FORMATS) == std::size(GLOW_COVER_FORMATS_RG),
                      "the glow coverage table's two format lists are walked by one index");

        /// How long, in seconds of frame time, the glow coverage table may go
        /// unread before Update releases it. Long enough that an arc animation
        /// passing through a full ring once per loop keeps it; short enough
        /// that a ring which has settled uniform gives back its 0.5-1 MB.
        constexpr float GLOW_COVER_RELEASE_SECONDS = 5.0f;

        /// Gather-buffer formats in PREFERENCE ORDER, best first - walked by
        /// ResizeInBestFormat, from @ref NeonInstance::renderGatherPass.
        ///
        /// RGBA16F leads because the gather's results are DATA that pass 1 and
        /// the edge ring shade from - multiplied by intensity, the falloffs and
        /// the bloom, then tone-mapped - so a storage step is amplified, not
        /// hidden. Measured on the twelve scenes of `probe scenes`
        /// (docs/design/neon-resolution-scale-plan.md section 13): RGBA8 holds 3/255
        /// of the 1.0 render, RGBA16F 1-2, better than the 2-3 of the edge
        /// ring before the gather was split out, which also stored it in
        /// RGBA8. The buffer is usually one or two hundred texels a side
        /// (0.08-0.4 MB at 1080p), so the doubled texel is cheap; the dear
        /// case is a rect small enough to gather at resolutionScale itself
        /// (1.1 MB for a 120 x 80 rect at 0.5). Half float is texture-filterable
        /// in GLES 3.0 core; only RENDERING to it needs an extension, which is
        /// what the RGBA8 row is for.
        constexpr TargetFormat GATHER_FORMATS[] = {
            {GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, "RGBA16F"},
            {GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, "RGBA8"},
        };

        /// Why the reduced buffer's formats are half float first, RGBA8 second
        /// (the list is ScaledTarget::DefaultFormats, walked by
        /// SharedBuffer::BeginWrite for @c mScaled).
        ///
        /// Half float leads because every pixel the blit draws comes from this
        /// buffer, at every scale (1.0 included), and the output dither (R7,
        /// neonDither) can only break up gradients that reach it unrounded. In
        /// RGBA8 the halo's and bloom's slow tails are already plateaus of one
        /// level, tens of px wide in the dark, before the blit reads them -
        /// bilinear filtering joins the plateaus with ramps one texel long, and
        /// a dither on an exact level does nothing, so the contour rings stay.
        /// RGBA8 follows for drivers that will not render to half float: the
        /// ring is still dithered there, the blit's area bands as before.
        /// Half float is texture-filterable in GLES 3.0 core. Twice the memory:
        /// 1.6 -> 3.2 MB for an 800 x 500 rect at 1080p at 0.5 (752 x 540
        /// texels) - 4.1 MB at 1080p and 0.5 now that the buffer is the whole
        /// viewport.
        constexpr const char *SCALED_CONSEQUENCE =
            "The glow's slow gradients are rounded to 8 bits before the blit dithers them.";

        /// Allocate @p buffer at @p width x @p height in the best of the
        /// @p count @p formats the driver will give: walk the list from
        /// @p tier, resizing to each candidate until one allocates. The walk
        /// of every buffer above that has a format list - the emission table,
        /// the glow coverage table, the gather buffer and the reduced buffer.
        ///
        /// @p tier is where the walk resumes, and is left on the format that
        /// allocated. Keep it beside the buffer and pass it back on every call:
        /// re-asking for a format the driver refused would churn the
        /// attachment - Framebuffer::Resize treats a format change as a
        /// reallocation, and its failure path destroys what was there - and a
        /// buffer that is released between uses cannot record the refusal in
        /// its own attachment. So a driver that refused RGBA16F once, and gave
        /// RGBA8, is not asked again, and logs the fallback once. When every
        /// candidate is refused, @p tier goes back to 0 (I116): a total
        /// failure is not evidence about the formats, and latching the last
        /// tier made one transient failure an 8-bit buffer for the session.
        ///
        /// Each fallback is logged as "@p what target unavailable, falling
        /// back to <next>. @p consequence".
        /// @return false only if no candidate allocated, in which case there
        ///         is no attachment at all.
        inline bool ResizeInBestFormat(Framebuffer &buffer, const TargetFormat *formats, size_t count, size_t &tier,
                                       int width, int height, GLint filter, int attachments, const char *what,
                                       const char *consequence)
        {
            return WalkFormatTiers(
                count, tier,
                [&](size_t t) {
                    const TargetFormat &f = formats[t];
                    return buffer.Resize(width, height, f.internalFormat, f.format, f.type, filter, attachments);
                },
                [&](size_t t) {
                    LOG_E("NeonRenderer: %s %s target unavailable, falling back to %s. %s", formats[t].name, what,
                          formats[t + 1].name, consequence);
                });
        }

        /// GL_NEAREST because the consumer reads the table with texelFetch:
        /// adjacent texels are unrelated perimeter samples (and the two rows
        /// are different quantities entirely), so filtering across them is
        /// meaningless.
        constexpr GLint EMISSION_FILTER = GL_NEAREST;

        /// The emission table's two rows (arc term, segment term): a rect's
        /// slice of the atlas is this many rows tall, starting at this times
        /// its index.
        constexpr int EMISSION_ROWS_PER_RECT = 2;

        /// Width of each segment's row in the segment gradient atlas. Half
        /// the base LUT is enough - a segment's visible span is short so
        /// higher resolution wouldn't be visible; segments also don't wrap
        /// (CLAMP on X), so the extra texels would only pad head/tail.
        constexpr int SEGMENT_LUT_WIDTH = 128;

        /// Width of each arc's row in the arc gradient atlas. Same rationale
        /// as SEGMENT_LUT_WIDTH: an arc's LUT is sampled over the perimeter
        /// hue coordinate (shifted by the hue phase) which cycles slowly, so 128 texels
        /// look identical to 256.
        constexpr int ARC_LUT_WIDTH = 128;

        /// Warn when a host hands over more arcs / segments than the shader
        /// arrays can hold. The excess is dropped silently otherwise: the UBOs
        /// are fixed-size (@c MAX_ARCS / @c MAX_SEGMENT_BOOSTS, shared with the
        /// GLSL array declarations), and everything past the cap never reaches
        /// the GPU. The demo's UI enforces the caps so it never sees this, but
        /// a library host gets no other signal.
        ///
        /// Fires on the TRANSITION into overflow - @p prev at or under the cap,
        /// @p now above it - which is what keeps it to one line per overflow
        /// without a latch to store. The counts are already kept: the arcs and
        /// the segments in @c mCurrentConfig, both read
        /// before @ref NeonInstance::OnConfigChanged overwrites them. Dropping
        /// back under the cap and overflowing again warns again, because the
        /// transition happens again.
        ///
        /// Called from OnConfigChanged rather than per frame, which is also the
        /// only place either count can change.
        inline void WarnOnOverflow(const char *what, size_t prev, size_t now, int cap)
        {
            if (static_cast<int>(now) > cap && static_cast<int>(prev) <= cap)
            {
                LOG_E("NeonRenderer: %zu %s configured but only %d fit - the rest are ignored.",
                      now, what, cap);
            }
        }

        /// A field's render-target format.
        typedef struct FieldFormat
        {
            GLint internalFormat; ///< GL_R16F or GL_RG16F.
            GLenum format;        ///< GL_RED or GL_RG.
        } FieldFormat;

        /// The fields' format: Fa alone (R16F) without segments, Fa and Fs
        /// (RG16F, twice the memory) with them - the composite's
        /// uFieldSegments has to agree, so both read @p segments.
        inline FieldFormat GetFieldFormat(const std::vector<SegmentBoost> &segments)
        {
            return segments.empty() ? FieldFormat{GL_R16F, GL_RED} : FieldFormat{GL_RG16F, GL_RG};
        }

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
        typedef struct EdgeMaskValues
        {
            int glowSide = 0;
            float glowSideSoftness = 0.0f;
            float insideCutoff = 0.0f;
            float insideCutoffSoftness = 0.0f;
            float outsideCutoff = 0.0f;
            float outsideCutoffSoftness = 0.0f;
        } EdgeMaskValues;

        /// What UploadEdgeMaskUniforms sends, as values: the shading's key
        /// (makeShadeUniforms) takes the same six numbers.
        inline EdgeMaskValues GetEdgeMaskValues(float scale, const InstanceConfig &config)
        {
            EdgeMaskValues v;
            v.glowSide = static_cast<int>(config.neon.glowSide);
            v.glowSideSoftness = config.neon.glowSideSoftness * scale;
            v.insideCutoff = GetCutoffSize(config.neon.insideCutoff) * scale;
            v.insideCutoffSoftness = config.neon.insideCutoff.softness * scale;
            v.outsideCutoff = GetCutoffSize(config.neon.outsideCutoff) * scale;
            v.outsideCutoffSoftness = config.neon.outsideCutoff.softness * scale;
            return v;
        }

        inline void UploadEdgeMaskUniforms(NeonUniforms::EdgeMask &mask, float scale, const InstanceConfig &config)
        {
            const EdgeMaskValues v = GetEdgeMaskValues(scale, config);
            mask.glowSide.Set(v.glowSide);
            mask.glowSideSoftness.Set(v.glowSideSoftness);
            mask.insideCutoff.Set(v.insideCutoff);
            mask.insideCutoffSoftness.Set(v.insideCutoffSoftness);
            mask.outsideCutoff.Set(v.outsideCutoff);
            mask.outsideCutoffSoftness.Set(v.outsideCutoffSoftness);
        }
    }

    // -------------------------------------------------------------------------
    // -------------------------------------------------------------------------

    NeonInstance::NeonInstance(NeonPrograms &programs, NeonDetail::EmissionAtlas &atlas, int index)
        : mIndex(index),
          mLabel(index == 0 ? "NeonRenderer" : "NeonRenderer#" + std::to_string(index)),
          mPrograms(programs),
          mAtlas(atlas),
          mScaled((index == 0 ? std::string("NeonRenderer.Scaled")
                              : "NeonRenderer.Scaled#" + std::to_string(index)).c_str(),
                  ScaledTarget::DefaultFormats(), SCALED_CONSEQUENCE)
    {
        nameObjects();
    }

    std::shared_ptr<SharedBuffer> NeonInstance::MakeSharedBuffer(const std::string &name)
    {
        return std::make_shared<SharedBuffer>(name.c_str(), ScaledTarget::DefaultFormats(), SCALED_CONSEQUENCE);
    }

    void NeonInstance::nameObjects()
    {
        if (mIndex == 0)
        {
            return;
        }
        const std::string suffix = "#" + std::to_string(mIndex);
        auto name = [&suffix](const char *base)
        { return std::string(base) + suffix; };
        mLightBlocks.segment.SetName(name("NeonRenderer.SegmentBlock").c_str());
        mLightBlocks.arc.SetName(name("NeonRenderer.ArcBlock").c_str());
        mLoopSamplesBlock.SetName(name("NeonRenderer.LoopSamplesBlock").c_str());
        mRectBlocks.glow.SetName(name("NeonRenderer.RectBlock.Glow").c_str());
        mRectBlocks.ring.SetName(name("NeonRenderer.RectBlock.Ring").c_str());
        mRectBlocks.gather.SetName(name("NeonRenderer.RectBlock.Gather").c_str());
        mGlowCover.buffer.SetName(name("NeonRenderer.GlowCover").c_str());
        mGlowCover.segBuffer.SetName(name("NeonRenderer.GlowCoverSegments").c_str());
        mGather.buffer.SetName(name("NeonRenderer.Gather").c_str());
        mGlowField.buffer.SetName(name("NeonRenderer.Field").c_str());
        mRingField.buffer.SetName(name("NeonRenderer.RingField").c_str());
        mRingField.box.vertexArray.SetName(name("NeonRenderer.RingFieldBox").c_str());
        mGlowMesh.vertexArray.SetName(name("NeonRenderer.Glow").c_str());
        mFillMesh.vertexArray.SetName(name("NeonRenderer.Fill").c_str());
        mRingMesh.vertexArray.SetName(name("NeonRenderer.Ring").c_str());
        mBlitMesh.vertexArray.SetName(name("NeonRenderer.BlitArea").c_str());
        mBatchRingMesh.vertexArray.SetName(name("NeonRenderer.BatchRing").c_str());
        mBatchTileMesh.vertexArray.SetName(name("NeonRenderer.BatchTile").c_str());
        mBatchPlainMesh.vertexArray.SetName(name("NeonRenderer.BatchPlain").c_str());
        mBatchMixedMesh.vertexArray.SetName(name("NeonRenderer.BatchMixed").c_str());
        mGatherMesh.vertexArray.SetName(name("NeonRenderer.GatherArea").c_str());
    }

    NeonInstance::~NeonInstance()
    {
        // The GL buffer released while the context is still current: a reader
        // holding the buffer finds it not ready from here on, never dangling
        // (the registry and any reader share its ownership). Giving the
        // registry's slot back is NeonRenderer's, which claimed it and does it
        // before its instances are destroyed.
        mScaled->Release();
    }

    bool NeonInstance::Initialize()
    {
        // The emission pre-pass's program and its table - this rect's two rows
        // of the atlas - are NeonRenderer's to build (the program is shared, and
        // a failure of either fails its Initialize). Every other program is
        // built the first time a frame needs it - see NeonPrograms.
        //
        // NOT the glow coverage table, although its size is also a pair of
        // compile-time constants: at 1 MB it is most of what this renderer
        // allocates, and a ring lit uniformly - the default - never reads it.
        // It is allocated on the first frame that bakes it; see
        // ensureGlowCoverBuffer.
        //
        // Vertex FORMAT for the two arrays whose contents are rebuilt at
        // runtime, declared once here rather than on every rebuild.
        //
        // A VAO remembers both the attribute format and the buffer it reads
        // from, and neither ever changes for these two: the layout is a fixed
        // vec2, and the VBO ids are fixed for the life of the renderer
        // (VertexArray is move-only and both are members, never reassigned).
        // So re-declaring it alongside each upload was four redundant GL calls
        // - bind VAO, bind VBO, enable array, attrib pointer - describing state
        // that had not moved. glVertexAttribPointer only records the binding;
        // it does not need the store to exist yet, which is why this can run
        // before the uploads below.
        //
        // @ref setupFullscreenQuad keeps its own paired call: that one uploads
        // exactly once and never returns, so there is nothing to separate.
        mGlowMesh.vertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
        mFillMesh.vertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
        mRingMesh.vertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
        mBlitMesh.vertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
        mBatchRingMesh.vertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
        mBatchTileMesh.vertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
        mBatchPlainMesh.vertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
        mBatchMixedMesh.vertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
        mGatherMesh.vertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);
        mRingField.box.vertexArray.SetAttribPointer(0, 2, GL_FLOAT, 2 * sizeof(float), 0);

        rebuildLoopSamples(mCurrentConfig);
        setupGeometry(mCurrentConfig);
        setupFillGeometry(mCurrentConfig);
        // After setupGeometry: the blit's outer frame reads the glow margin it
        // computes.
        setupRingGeometry(mCurrentConfig);
        bakeLUTs(mCurrentConfig);

        mInitialized = true;
        return true;
    }

    void NeonInstance::OnContextLost()
    {
        mTileCache.Invalidate();
        // Every record of a pass drawn, a program built or a table uploaded
        // describes objects that no longer exist. The Framebuffers, LUT
        // textures, UBOs and meshes forgot their names on their own and read as
        // never allocated; this is what only the instance knows.
        mInitialized = false;
        mRebuildOnce = true;
        mFieldProgramsEnsured = false;
        mRingFieldProgramsEnsured = false;
        mIntensityMoving = false;

        mEmission.cache.Invalidate();
        mOffscreen.cache.Invalidate();
        mGather.cache = GatherCache();
        mGlowField.schedule = LazyBake();
        mGlowField.keys.Invalidate();
        mRingField.schedule = LazyBake();
        mRingField.keys.Invalidate();
        mRingField.layout = RingFieldLayout{};
        mFrame = FrameState();

        // The coverage tables: unallocated, so ensureGlowCoverBuffer allocates
        // them (every piece dirty) with the layout it then stores, and the
        // segment table's mode is decided afresh.
        mGlowCover.layout = GlowCoverLayout();
        mGlowCover.split = glm::vec2(0.0f);
        mGlowCover.segLayout = GlowCoverLayout();
        mGlowCover.segSplit = glm::vec2(0.0f);
        mGlowCover.segDirect = true;
        mGlowCover.fillUnavailable = false;
        mGlowCover.unreadSeconds = 0.0f;
        mGlowCover.dirtyArcPieces = GLOW_COVER_ALL_PIECES;
        mGlowCover.dirtySegmentPieces = GLOW_COVER_ALL_PIECES;

        // What the old context refused or fitted says nothing about the new
        // one: the format walks start from the top again, and the coverage
        // table's width hysteresis from its defaults, so the restored renderer
        // allocates what a fresh one does.
        mGlowCover.format = 0;
        mGlowCover.segFormat = 0;
        mGlowCover.wantedWidth = GLOW_COVER_MAX_WIDTH;
        mGlowCover.segWantedWidth = GLOW_COVER_SEG_MIN_WIDTH;
        mGlowCover.segWantedDirect = true;
        mGather.format = 0;

        mScaled.Invalidate();
        mScaled->ForgetFormatTier();
        mScaled->MarkNotReady();
    }

    void NeonInstance::Update(const FrameContext &ctx)
    {
        const float wallDelta = ctx.wallDeltaTime;
        const double time = ctx.clockTime;
        const InstanceConfig &config = mCurrentConfig;
        // The hue's phase, every frame and before anything can return: a rate
        // that moves while the layer is off or the glow skipped still has to
        // be integrated as it moved. RenderOffscreen reads it again for the
        // same time, which moves nothing.
        mHuePhase.AdvanceCyclePhase(time, config.neon.hueRotationRate);

        // A fade frame re-uploads the ring the emission table is baked FROM,
        // without any config change to announce it. Nothing here has to say
        // so: the upload moves the ring's upload count, which is part of the
        // table's key (isEmissionTableStale), and so does anything else that
        // writes it. The fade is the config's overlay evaluated at the CLOCK's
        // time, so it stands still with the clock; a ring that did not move
        // uploads nothing (GradientRingLUT::Show compares bytes).
        mClockTime = time;
        showGradientRing(config);

        // Give the glow coverage table back once nothing has read it for
        // GLOW_COVER_RELEASE_SECONDS: a ring lit uniformly (or a disabled
        // layer, which OnConfigChanged already releases for) never samples it,
        // and I33 kept it allocated through a uniform stretch only because an
        // arc animation passes through one every loop. The delay keeps that
        // case; a ring that has settled frees its 0.5-1 MB. Here and not in
        // Render, which must not delete a framebuffer (Framebuffer::Release).
        // mCurrentConfig is current: the effect refreshes the config, and
        // with it OnConfigChanged, before it forwards Update.
        if (!mGlowCover.buffer.IsValid())
        {
            mGlowCover.unreadSeconds = 0.0f;
        }
        else if (!config.neon.enable || glowCoverUnread(config))
        {
            mGlowCover.unreadSeconds += std::max(wallDelta, 0.0f);
            if (mGlowCover.unreadSeconds >= GLOW_COVER_RELEASE_SECONDS)
            {
                // A fresh allocation sets every piece dirty, so the table that
                // replaces this one is baked whole on the frame it is next read.
                mGlowCover.buffer.Release();
                mGlowCover.segBuffer.Release();
                mGlowCover.unreadSeconds = 0.0f;
            }
        }
        else
        {
            mGlowCover.unreadSeconds = 0.0f;
        }
    }

    void NeonInstance::RenderOffscreen(const FrameContext &ctx)
    {
        // One rect's frame: the stages in order. NeonRenderer calls the same
        // stages on every rect, one stage at a time, instead.
        PrepareOffscreen(ctx);
        RenderEmissionStage(ctx);
        RenderCoverStage(ctx);
        RenderGatherStage(ctx);
        RenderShadeStage(ctx);
        FinishOffscreen(ctx);
    }

    void NeonInstance::PrepareOffscreen(const FrameContext &ctx)
    {
        mGL = ctx.glState;
        mPlan = OffscreenPlan{};
        const int viewportWidth = ctx.viewportSize.x;
        const int viewportHeight = ctx.viewportSize.y;
        const double time = ctx.clockTime;
        const InstanceConfig &config = mCurrentConfig;
        // A new frame. What Render reads of it is filled in at the end, and
        // stays empty - no blit, no ring - on every early return.
        mFrame = FrameState{};
        mFrame.prepared = true;
        mFrame.viewport = glm::ivec2(viewportWidth, viewportHeight);
        if (!config.neon.enable)
        {
            mScaled->MarkNotReady();
            return;
        }
        // Whether the intensity moved since the last frame - the fields' gain
        // (LazyBake). Consumed here, so a frame that changes nothing finds it
        // false: that is the frame a scaled field is baked again exactly.
        const bool intensityMoving = mIntensityMoving;
        mIntensityMoving = false;
        // The hue's phase, the rate integrated over the clock in double
        // (mHuePhase): the only form in which time reaches a neon program
        // (uHuePhase). Advanced in Update already; asked again here for a host
        // that renders without updating.
        const float huePhase = mHuePhase.AdvanceCyclePhase(time, config.neon.hueRotationRate);
        mFrame.huePhase = huePhase;

        // The frame is a pass schedule and nothing else: derive the transform,
        // then one call per pass. Each pass owns its own shader and, where it
        // retargets, its own framebuffer restore. Blend state is owned by the
        // two phase methods.
        //
        // TWO PHASES, in this order: everything that renders OFFSCREEN first
        // (the emission and coverage tables, the gather, pass 1b and the field
        // bakes) - this method - then everything that lands on the caller's
        // framebuffer (the fill, the blit, the edge ring) - Render. The effect
        // runs this phase for every layer before any layer's Render, so the
        // caller's target is drawn in one unbroken run per frame. On a tile-based GPU every switch away
        // from it and back stores its tiles out and loads them in again, and
        // the fill used to go first and force exactly that whenever an
        // offscreen pass followed it. The fill depends on nothing offscreen
        // and only has to land under the glow, so moving it costs nothing.
        // ONE path at every resolution scale, 1.0 included: the glow is
        // shaded into a reduced buffer - full size at 1.0 - blitted back, and
        // the edge ring re-shaded at full resolution. (There used to be a
        // direct path at 1.0 that shaded straight onto the target; no shipped
        // config uses 1.0, and it went with I57.)
        const float scale = GetClampedResolutionScale(config);

        // The rect centre in the caller's framebuffer, full-res px. Viewport y
        // runs down in Config but up in the projection, so the centre is
        // mirrored about the viewport height. The offscreen passes draw
        // through their own region projections (GetBufferRegion,
        // GetRegionProjection) in SCALED space, so the quads, the rect size and
        // the loop samples all agree; the passes on the caller's framebuffer
        // share one full-res transform, built below.
        const float halfRectW = config.geometry.width * 0.5f;
        const float halfRectH = config.geometry.height * 0.5f;
        const glm::vec2 centerFull(config.geometry.position.x + halfRectW,
                                   static_cast<float>(viewportHeight) - config.geometry.position.y - halfRectH);

        // Debug: the fill and nothing else. What lands on
        // screen is the opaque silhouette by itself - which is how the fill's
        // square corner at cornerRadius 0 gets compared against the emission's
        // round one. DebugRenderer honours the same flag, so the overlays do
        // not reappear over a fill-only frame.
        //
        // The one field this renderer reads out of DebugConfig. It lives there
        // because it is a debug control, and it is read HERE because it is a
        // mode of this renderer's pass schedule rather than something another
        // layer can draw - no other renderer can decline to run these passes.
        // Ahead of everything else, so fill-only mode compiles no neon program,
        // uploads no UBO and bakes no table it would never sample.
        if (config.debug.opaqueOnly)
        {
            // No glow this frame, so nothing to share - what the buffer holds
            // is an earlier frame's - and nothing offscreen to draw: Render
            // draws the fill alone.
            mScaled->MarkNotReady();
            return;
        }
        mPlan.active = true;
        mPlan.scale = scale;
        mPlan.huePhase = huePhase;
        mPlan.centerFull = centerFull;
        mPlan.viewport = glm::ivec2(viewportWidth, viewportHeight);

        // The programs the glow draws with, compiled on the first frame -
        // see ensureGlowPrograms. A failure is logged once and the
        // frame degrades to the fill: no glow, nothing stale. The glow
        // coverage table's program and buffer likewise, but only on a ring
        // that reads the table. The gather is its own pass at every scale.
        bool glowReady = mPrograms.EnsureGlowPrograms() &&
                         (glowCoverUnread(config) ||
                          (mPrograms.EnsureGlowCoverProgram() && ensureGlowCoverFillProgram() &&
                           ensureGlowCoverBuffer(!mCurrentConfig.neon.segmentBoosts.empty())));

        // The render target this renderer was handed - framebuffer AND
        // viewport - is @p ctx's, and every pass that retargets puts both back
        // from it (RestoreTarget); nothing here asks GL what is bound. It is
        // the caller's target, not always the window's: an offscreen frame
        // capture (@ref OffscreenCapture) binds a real FBO.
        //
        // The restore is only needed on a frame whose offscreen phase draws
        // anything: one that reuses its offscreen buffers (mOffscreen.cache hit)
        // and bakes no field never leaves the caller's framebuffer.

        // What the offscreen phase has to draw this frame. The light blocks
        // are packed first, because the emission table's staleness reads
        // their upload counts - the pack touches no framebuffer state, so the
        // target is still the caller's at the restore below.
        if (glowReady)
        {
            packLightBlocks(config);
        }
        // Pass 0 only when something it reads has actually moved - see
        // isEmissionTableStale. A still ring therefore costs one FBO bind,
        // eight uniform sets, three texture binds and a draw on the frame its
        // inputs change, and nothing on the frames after.
        const bool emissionStale =
            glowReady && (bypasses(NeonBypass::EMISSION) || isEmissionTableStale(huePhase, config));
        // NeonBypass::GLOW_COVER: every piece, on every frame that reads the
        // table.
        if (glowReady && bypasses(NeonBypass::GLOW_COVER))
        {
            mGlowCover.dirtyArcPieces = GLOW_COVER_ALL_PIECES;
            mGlowCover.dirtySegmentPieces = GLOW_COVER_ALL_PIECES;
        }
        // Pass 0b on a change to its inputs only. It never depends on time,
        // and nothing else writes the buffer. Nor on a ring lit uniformly,
        // which never reads it: the flag stays set, so the first change that
        // breaks the uniformity bakes it.
        const bool glowCoverStale =
            glowReady && (mGlowCover.dirtyArcPieces | mGlowCover.dirtySegmentPieces) != 0 &&
            !glowCoverUnread(config);
        // Passes 1a and 1b not at all when what their buffers already hold is
        // what they would draw - see mOffscreen.cache. Then the frame never
        // leaves the caller's framebuffer, so there is no target to restore
        // either.
        //
        // The reduced buffer's layout is derived first, since a re-laid-out
        // buffer holds nothing the old layout drew. It is the whole viewport
        // (it is the shared buffer) with one rect; with several, the window of
        // that grid the glow quad writes - whole texels of it, so every texel
        // centre is where the whole one has it. Either way the glow quad
        // writes only the window, which is both the field's region and what a
        // write has to clear (SharedBuffer::BeginWrite).
        const BufferRegion scaledRegion = GetViewportRegion(centerFull, viewportWidth, viewportHeight, scale);
        const glm::ivec4 glowWindow = GetSubWindow(scaledRegion, mGlowBounds.outer);
        const BufferRegion fieldRegion = GetWindowRegion(scaledRegion, glowWindow);
        ReducedLayout layout;
        layout.grid = scaledRegion.texels;
        layout.texels = scaledRegion.texels;
        if (mRegionBuffers)
        {
            layout = GetRegionLayout(scaledRegion.texels, glowWindow);
        }
        const glm::ivec2 viewport(viewportWidth, viewportHeight);
        const glm::mat4 scaledProj = GetRegionProjection(scaledRegion, scale);
        // Pass 1b is held when its own key matches AND the gather would be: the
        // emission table and the coverage table draw before pass 1b's key is
        // read this frame and the gather draws after this decision, so what
        // they would do is predicted rather than named - a table that bakes, or
        // a gather whose key or quad moved, redraws pass 1b too. The gather's
        // own bypass is not asked: a held pass 1b needs no gather, whether or
        // not the gather would skip itself.
        bool reuseOffscreen = false;
        // Whether mKeyScratch.gather holds this frame's gather key already: it
        // is built here only past the two staleness tests, which are the only
        // passes before the gather that move what it names (the emission
        // table's stamp), so the build below it, under the same two, is the
        // same key (I125).
        bool gatherKeyBuilt = false;
        if (glowReady && !emissionStale && !glowCoverStale && mGather.buffer.IsValid() &&
            (gatherKeyBuilt = true) &&
            mGather.cache.key.Hit(makeGatherKey(config, viewportWidth, viewportHeight), false) &&
            AnnulusCovers(mGather.cache.bounds, mGatherBounds))
        {
            reuseOffscreen = mOffscreen.cache.Hit(
                makeShadeKey(scaledProj, scale, huePhase, layout, glowWindow,
                             GetRegionUVMap(mGather.cache.region, scale), viewport, config),
                bypasses(NeonBypass::OFFSCREEN));
        }
        // The shading factored into the hue-invariant field (1f) and its
        // composite (1c), in pass 1b's place where the config allows it, on
        // LazyBake's schedule. A frame that reuses its offscreen buffers has
        // no pass 1b for the field to replace.
        // The fields' schedules are invalidated by what the fields are a
        // function of (makeFieldKey, makeRingFieldKey), not by a config change
        // wide enough to cover it: a frame whose key moved waits a frame for
        // the config to hold before either field is baked again. An intensity move alone changes neither key
        // (the field serves it as a gain, I56), and neither does another
        // layer's change or a field of the config neither reads. Read on every
        // frame that can draw, whether or not a field serves it, so the schedule
        // sees every change when it next decides.
        const RingFieldLayout ringLayout =
            NeonGeometry::ComputeRingFieldLayout(mRingBounds, centerFull, viewportWidth, viewportHeight);
        if (glowReady)
        {
            const PassKey &fieldKey = makeFieldKey(scale, config);
            if (!mGlowField.keys.Hit(fieldKey, false))
            {
                mGlowField.schedule.Invalidate();
            }
            mGlowField.keys.Commit(fieldKey, true);
            if (ringLayout.atlas.x > 0 && ringLayout.atlas.y > 0)
            {
                const PassKey &ringKey = makeRingFieldKey(ringLayout, config);
                if (!mRingField.keys.Hit(ringKey, false))
                {
                    mRingField.schedule.Invalidate();
                }
                mRingField.keys.Commit(ringKey, true);
            }
        }
        LazyBake::Decision field;
        // The first-frame bake is THIS rect's: the programs are shared, so
        // whether they exist says only that another rect built them.
        const bool fieldProgramsBuilt = mFieldProgramsEnsured;
        if (glowReady && !mGlowField.schedule.unavailable && !bypasses(NeonBypass::GLOW_FIELD) &&
            IsFieldEligible(config, mGradientLUT.IsOpaque(), intensityMoving) &&
            FieldFillsRegion(GetAnnulusArea(mGlowBounds), fieldRegion, scale) && ensureFieldPrograms() &&
            (mFieldProgramsEnsured = true) && !reuseOffscreen)
        {
            field = mGlowField.schedule.Decide(viewport, mGradientLUT.GetVersion(), !fieldProgramsBuilt,
                                               config.neon.intensity, intensityMoving);
        }
        // The edge ring factored the same way (pass 1r bakes its field, pass
        // 2r composites it in pass 2c's place), on a schedule of its own - it
        // serves configs the shading's field does not (a hue that is not
        // rotating) - and on still frames too, since the ring is re-shaded on
        // every frame.
        LazyBake::Decision ringField;
        if (glowReady && mRingMesh.count > 0 && !mRingField.schedule.unavailable &&
            !bypasses(NeonBypass::RING_FIELD) && IsRingFieldEligible(config, mGradientLUT.IsOpaque()))
        {
            const RingFieldLayout &layout = ringLayout;
            const bool firstFrame = !mRingFieldProgramsEnsured;
            if (layout.atlas.x > 0 && layout.atlas.y > 0 && ensureRingFieldPrograms())
            {
                mRingFieldProgramsEnsured = true;
                ringField = mRingField.schedule.Decide(viewport, mGradientLUT.GetVersion(), firstFrame,
                                                       config.neon.intensity, intensityMoving);
                if (ringField.bake)
                {
                    mRingField.layout = layout;
                }
            }
        }

        // NeonBypass::FIELD_REBAKE: a field that would be composited from what
        // it already holds is baked again first, at this frame's intensity, so
        // its composite carries gain 1 and `sequence` can hold the reused
        // field to a fresh bake byte for byte (a missing input in a field key
        // is then a stale field the comparison sees). The schedule's other
        // decisions are untouched.
        if (bypasses(NeonBypass::FIELD_REBAKE))
        {
            if (field.use && !field.bake)
            {
                field.bake = true;
                field.gain = 1.0f;
            }
            if (ringField.use && !ringField.bake)
            {
                ringField.bake = true;
                ringField.gain = 1.0f;
                mRingField.layout = ringLayout;
            }
        }

        mPlan.glowReady = glowReady;
        mPlan.enteredGlow = glowReady;
        mPlan.emissionStale = emissionStale;
        mPlan.glowCoverStale = glowCoverStale;
        mPlan.gatherKeyBuilt = gatherKeyBuilt;
        mPlan.reuseOffscreen = reuseOffscreen;
        mPlan.scaledProj = scaledProj;
        mPlan.scaledRegion = scaledRegion;
        mPlan.fieldRegion = fieldRegion;
        mPlan.glowWindow = glowWindow;
        mPlan.layout = layout;
        mPlan.field = field;
        mPlan.ringField = ringField;
    }

    // ===== The offscreen phase, one method per stage ===========================
    // The passes below ran in this order inside one function, over locals; the
    // locals are mPlan now. Each stage is the rect's own, so NeonRenderer can
    // run a stage on every rect before the next.

    void NeonInstance::RenderEmissionStage(const FrameContext &ctx)
    {
        // --- Pass 0: per-sample emission table ------------------------------
        // This rect alone; NeonRenderer runs one Begin and End around every
        // rect's DrawEmissionSlice instead.
        if (WantsEmission())
        {
            BeginEmissionStage(*mGL, mPrograms, mAtlas);
            DrawEmissionSlice();
            EndEmissionStage(ctx, mPrograms);
        }
    }

    void NeonInstance::RenderCoverStage(const FrameContext &ctx)
    {
        // --- Pass 0b: the glow coverage table, when glowCoverStale says.
        if (mPlan.active && mPlan.glowReady && mPlan.glowCoverStale)
        {
            // The bake reads the arc and segment blocks: rebound, as above.
            bindLightBlocks();
            renderGlowCoverPass(ctx, mCurrentConfig);
        }
    }

    void NeonInstance::RenderGatherStage(const FrameContext &)
    {
        if (!mPlan.active || !mPlan.glowReady)
        {
            return;
        }
        const InstanceConfig &config = mCurrentConfig;
        const float scale = mPlan.scale;
        const int viewportWidth = mPlan.viewport.x;
        const int viewportHeight = mPlan.viewport.y;
        // The offscreen buffers cover a REGION of the frame, not the
        // viewport (GetBufferRegion): each pass draws through an ortho
        // onto its region, in pass 1's scaled rect-local space - where
        // every scaled quad lives - and each reader maps its own
        // rect-local px onto the buffer's uv.
        //
        // --- Pass 1a: the gather, at its own coarse scale, into the
        // gather buffer. Unblended: the buffer is data. Read by pass 1b
        // from scaled px and by the ring from full-res px.
        //
        // Not when what it last drew still answers this frame: the same
        // key (makeGatherKey - the table's stamp among them, so pass 0
        // above has had its say) over a quad covering this frame's. Then
        // every reader reads the buffer through the region it was drawn
        // over (mGather.cache). A config change that moves only the glow's
        // reach - an intensity or bloom pulse - moves the quad every frame
        // and no texel of it: the quad settles on the widest one the
        // animation reaches, and the gather stops running.
        const PassKey &gatherKey = (mPlan.gatherKeyBuilt && !mPlan.emissionStale && !mPlan.glowCoverStale)
                                       ? mKeyScratch.gather
                                       : makeGatherKey(config, viewportWidth, viewportHeight);
        const bool gatherCurrent = mGather.buffer.IsValid() &&
                                   mGather.cache.key.Hit(gatherKey, bypasses(NeonBypass::GATHER)) &&
                                   AnnulusCovers(mGather.cache.bounds, mGatherBounds);
        const BufferRegion gatherRegion =
            gatherCurrent ? mGather.cache.region
                          : GetBufferRegion(mGatherBounds.outer, mPlan.centerFull, viewportWidth, viewportHeight,
                                            GetGatherScale(config, scale));
        // Scaled rect-local px -> gather buffer uv, for pass 1b; and the
        // full-res map for the passes on the caller's framebuffer (the ring's
        // onto the gather buffer). Computed either way: they read through it.
        mPlan.gatherUV = GetRegionUVMap(gatherRegion, scale);
        mPlan.gatherUVFull = GetRegionUVMap(gatherRegion, 1.0f);
        if (!mPlan.reuseOffscreen && !gatherCurrent)
        {
            bindLightBlocks();
            mPlan.glowReady =
                renderGatherPass(GetRegionProjection(gatherRegion, scale), gatherRegion.texels, scale, config);
            mGather.cache.key.Commit(gatherKey, mPlan.glowReady);
            mGather.cache.bounds = mGatherBounds;
            mGather.cache.region = gatherRegion;
        }
    }

    void NeonInstance::RenderShadeStage(const FrameContext &)
    {
        if (!mPlan.active || !mPlan.glowReady)
        {
            return;
        }
        const InstanceConfig &config = mCurrentConfig;
        const float scale = mPlan.scale;
        // --- Pass 1b: the shading, at the reduced scale, into the
        // reduced buffer, from that gather. Still unblended: the buffer
        // was just cleared and the quad covers each texel once, so
        // premultiplied-over would only add zero, at the price of a
        // destination read per texel. A failed allocation in either
        // pass skips both composites below, so a failed frame degrades
        // to the fill rather than compositing a stale buffer from an
        // earlier frame. Read by the blit, from full-res px.
        //
        // Or, where the field holds - under a rotating hue or a moving
        // intensity, once the config has held for a frame - pass 1c in its
        // place, into the same buffer: the field times this frame's gathered hue, with
        // pass 1f baking the field first on the frame that needs it.
        // The field's region is a window of this buffer's texel grid
        // (GetFieldRegion) holding the whole glow quad, so each composite
        // fragment reads the field texel under it. The buffer itself is
        // the whole viewport (GetViewportRegion): it is the neon's shared
        // buffer, read wherever a reader's pixel falls.
        //
        // The blit reads the buffer through its own region: the grid,
        // or the window of it the buffer holds.
        mPlan.scaledUV = GetRegionUVMap(
            mRegionBuffers ? GetWindowRegion(mPlan.scaledRegion, glm::ivec4(mPlan.layout.origin,
                                                                           mPlan.layout.origin + mPlan.layout.texels))
                           : mPlan.scaledRegion,
            1.0f);
        if (mPlan.reuseOffscreen)
        {
            return;
        }
        // Unblended: each of these passes applies PipelineState::Opaque
        // itself, so none depends on pass 1a having run - it is skipped on a
        // frame its inputs held.
        bindLightBlocks();
        if (mPlan.field.bake)
        {
            // How pass 1f runs: bake the field over the field's own region - a
            // window of the reduced buffer's grid - through that region's
            // projection at this frame's scale, after the gather it reads.
            // Unblended: the buffer is data. Records how pass 1c finds a
            // fragment's texel: the region's origin and its texels per px,
            // both in the composite's vPos space (scaled px). A failed bake
            // composites nothing: the frame shades directly.
            const BufferRegion &region = mPlan.fieldRegion;
            const bool baked = renderFieldPass(GetRegionProjection(region, scale), region.texels, mPlan.gatherUV,
                                               scale, mPlan.huePhase, config);
            mPlan.field.use = mPlan.field.use && baked;
            mGlowField.schedule.OnBaked(baked, config.neon.intensity);
            mGlowField.origin = region.origin * scale;
            mGlowField.texelScale = glm::vec2(region.texels) / (region.size * scale);
        }
        if (mPlan.field.use)
        {
            mPlan.glowReady = renderFieldCompositePass(mPlan.scaledProj, mPlan.layout, mPlan.glowWindow,
                                                       mPlan.gatherUV, mPlan.field.gain, scale, config);
        }
        else
        {
            mPlan.glowReady = renderShadePass(mPlan.scaledProj, mPlan.layout, mPlan.glowWindow, mPlan.gatherUV,
                                              mPlan.huePhase, config);
        }
    }

    void NeonInstance::FinishOffscreen(const FrameContext &ctx)
    {
        if (!mPlan.active)
        {
            return;
        }
        const InstanceConfig &config = mCurrentConfig;
        if (mPlan.enteredGlow)
        {
            // --- Pass 1r: the edge ring's field, after the gather it reads.
            if (mPlan.ringField.bake && mPlan.glowReady)
            {
                bindLightBlocks();
                const bool baked = renderRingFieldPass(mPlan.gatherUVFull, mPlan.huePhase, config);
                mRingField.schedule.OnBaked(baked, config.neon.intensity);
                mPlan.ringField.use = mPlan.ringField.use && baked;
            }

            if (!mPlan.reuseOffscreen || mPlan.field.bake || mPlan.ringField.bake)
            {
                // Back to the caller's target and viewport, both at once.
                // Unconditional: the pass may have bound its target before
                // failing, and leaving the caller on our buffer would silently
                // redirect every renderer after this one.
                RestoreTarget(ctx);
            }
        }
        // What the offscreen buffers hold from here on: this frame's passes 1a
        // and 1b, drawn or reused - unless a pass failed, or pass 1b's buffer
        // holds the field's composite rather than the shading. Under a
        // rotating hue nothing is reused anyway; otherwise the composite is
        // there only because the intensity moved (I56) - scaled, or within a
        // level of the shading - and the frame it settles on redraws pass 1b
        // exactly.
        if (!mPlan.reuseOffscreen)
        {
            if (mPlan.glowReady && !mPlan.field.use)
            {
                mOffscreen.cache.Commit(makeShadeKey(mPlan.scaledProj, mPlan.scale, mPlan.huePhase, mPlan.layout,
                                                     mPlan.glowWindow, mPlan.gatherUV, mPlan.viewport, config),
                                        true);
            }
            else
            {
                mOffscreen.cache.Invalidate();
            }
        }

        // The shared buffer holds this frame's image now - drawn, or reused,
        // which keeps its version - unless a pass failed. Every frame that has
        // it, read or not; the composites, this layer's blit and any other
        // renderer's, only READ it.
        if (mPlan.glowReady)
        {
            mScaled->MarkReady(mPlan.viewport);
        }
        else
        {
            mScaled->MarkNotReady();
        }

        // What Render needs of this phase.
        mFrame.glowReady = mPlan.glowReady;
        mFrame.linear = mPlan.glowReady && mLinearWanted && mScaled->HoldsSubLevels();
        mFrame.gridUV = GetRegionUVMap(mPlan.scaledRegion, 1.0f);
        mFrame.scaledUV = mPlan.scaledUV;
        mFrame.gatherUVFull = mPlan.gatherUVFull;
        mFrame.ringField = mPlan.ringField;
        mPlan.active = false;
    }

    void NeonInstance::Render(const FrameContext &ctx)
    {
        mGL = ctx.glState;
        const int viewportWidth = ctx.viewportSize.x;
        const int viewportHeight = ctx.viewportSize.y;
        const InstanceConfig &config = mCurrentConfig;
        if (!config.neon.enable)
        {
            mFrame.prepared = false;
            return;
        }
        // The offscreen phase for this frame, if nothing ran it - a host that
        // drives the renderer without EdgeLightingEffect, which runs every
        // layer's RenderOffscreen before any layer's Render.
        if (!mFrame.prepared || mFrame.viewport != glm::ivec2(viewportWidth, viewportHeight))
        {
            RenderOffscreen(ctx);
        }
        mFrame.prepared = false;

        // The rect centre in the caller's framebuffer, full-res px, mirrored
        // about the viewport height as the offscreen phase mirrors it.
        const glm::vec2 centerFull(config.geometry.position.x + config.geometry.width * 0.5f,
                                   static_cast<float>(viewportHeight) - config.geometry.position.y -
                                       config.geometry.height * 0.5f);

        // Debug: the fill and nothing else - see RenderOffscreen, which drew
        // nothing for it.
        if (config.debug.opaqueOnly)
        {
            if (config.neon.opaqueMode != OpaqueMode::NONE)
            {
                applyCompositeState();
                renderFillPass(ctx, config);
            }
            return;
        }

        // ===== Caller's framebuffer ==========================================
        // Premultiplied-alpha "over": final = src.rgb + dst * (1 - src.a), for
        // every pass from here on, so each composites cleanly over the last.
        // The whole state, under the host's clip (see applyCompositeState).
        applyCompositeState();

        // --- Pass 2a: opaque-mode background fill ---------------------------
        // Full-res on the caller's framebuffer, under the glow: before the
        // blit and the ring.
        if (config.neon.opaqueMode != OpaqueMode::NONE)
        {
            renderFillPass(ctx, config);
        }

        if (mFrame.glowReady)
        {
            // --- Pass 2b / 2c: the blit and the edge ring. They cover
            // disjoint areas (setupRingGeometry), so their order between
            // themselves does not matter for the result.
            //
            // ONE full-res transform, built here and handed to both. Their
            // partition holds only if the edges they share land on
            // bit-identical pixel positions, which takes the same vertex
            // floats (setupRingGeometry), the same vertex stage (neon.vert's
            // invariant gl_Position) and the same uMVP. Two copies of one
            // expression gave the same bits too, until someone edited one
            // of them; a single matrix cannot drift. tools/neon-scale-check
            // `partition` tests the result.
            const glm::mat4 fullResMvp =
                glm::ortho(0.0f, static_cast<float>(viewportWidth), 0.0f, static_cast<float>(viewportHeight),
                           -1.0f, 1.0f) *
                glm::translate(glm::mat4(1.0f), glm::vec3(centerFull, 0.0f));
            renderBlitPass(fullResMvp, centerFull, mFrame.scaledUV, ctx.viewportOrigin, config, *mScaled.Share(),
                           mBlitMesh);
            if (mFrame.ringField.use)
            {
                renderRingFieldCompositePass(fullResMvp, mFrame.gatherUVFull, mFrame.ringField.gain, ctx.viewportOrigin,
                                             config);
            }
            else
            {
                renderRingPass(fullResMvp, mFrame.gatherUVFull, mFrame.huePhase, ctx.viewportOrigin, config);
            }
        }
    }

    void NeonInstance::FillBatchRect(NeonBatchRect &out) const
    {
        const InstanceConfig &config = mCurrentConfig;
        const glm::ivec2 viewport = mFrame.viewport;
        // The centre as Render places it, mirrored about the viewport height.
        const glm::vec2 half(config.geometry.width * 0.5f, config.geometry.height * 0.5f);
        const glm::vec2 centre(config.geometry.position.x + half.x,
                               static_cast<float>(viewport.y) - config.geometry.position.y - half.y);
        // A box as lo, hi: an empty one (0 on either axis) holds no pixel.
        auto box = [&](const glm::vec2 &extent)
        {
            const glm::vec2 e = (extent.x > 0.0f && extent.y > 0.0f) ? extent : glm::vec2(0.0f);
            return glm::vec4(centre - e, centre + e);
        };
        out = NeonBatchRect{};
        out.centerHalf = glm::vec4(centre, half);
        out.shape = glm::vec4(GeometryUtils::GetEffectiveCornerRadius(config.geometry),
                              static_cast<float>(config.neon.glowSide), config.neon.glowSideSoftness,
                              static_cast<float>(config.neon.opaqueMode));
        out.cut = glm::vec4(GetCutoffSize(config.neon.insideCutoff), config.neon.insideCutoff.softness,
                            GetCutoffSize(config.neon.outsideCutoff), config.neon.outsideCutoff.softness);
        const Cutoff &fillIn = config.neon.opaqueInsideCutoff;
        const Cutoff &fillOut = config.neon.opaqueOutsideCutoff;
        out.fillCut = glm::vec4(GetCutoffSize(fillIn), fillIn.softness, GetCutoffSize(fillOut), fillOut.softness);
        out.uvMap = glm::vec4(mFrame.scaledUV.scale, mFrame.scaledUV.offset);
        out.bandOuter = NeonBatchCells::Snap(box(mBlitBounds.outer));
        out.bandHole = NeonBatchCells::Snap(box(mBlitBounds.hole));
        out.ringOuter = NeonBatchCells::Snap(box(mRingMesh.count > 0 ? mRingBounds.outer : glm::vec2(0.0f)));
        out.ringHole = NeonBatchCells::Snap(box(mRingBounds.hole));
    }

    void NeonInstance::RenderFill(const FrameContext &ctx)
    {
        mGL = ctx.glState;
        const InstanceConfig &config = mCurrentConfig;
        if (config.neon.enable && config.neon.opaqueMode != OpaqueMode::NONE)
        {
            applyCompositeState();
            renderFillPass(ctx, config);
        }
    }

    void NeonInstance::RenderBatchRing(const FrameContext &ctx, int self)
    {
        mGL = ctx.glState;
        if (mBatchRingMesh.count == 0 || mRingMesh.count == 0)
        {
            return;
        }
        const InstanceConfig &config = mCurrentConfig;
        const glm::ivec2 viewport = ctx.viewportSize;
        const glm::vec2 centre(config.geometry.position.x + config.geometry.width * 0.5f,
                               static_cast<float>(viewport.y) - config.geometry.position.y -
                                   config.geometry.height * 0.5f);
        const glm::mat4 mvp = glm::ortho(0.0f, static_cast<float>(viewport.x), 0.0f, static_cast<float>(viewport.y),
                                         -1.0f, 1.0f) *
                              glm::translate(glm::mat4(1.0f), glm::vec3(centre, 0.0f));
        applyCompositeState();
        if (mFrame.ringField.use)
        {
            const RingFieldLayout &layout = mRingField.layout;
            NeonUniforms::BatchRingField &u = mPrograms.batchRingFieldUniforms;
            mPrograms.batchRingField.Use();
            u.mvp.Set(mvp);
            u.viewportOrigin.Set(glm::vec2(ctx.viewportOrigin));
            mRingField.buffer.BindTexture(7);
            u.field.Set(7);
            u.ringLo.Set(layout.origin);
            u.ringHole.Set(glm::vec4(layout.hole));
            u.ringRows.Set(glm::vec2(layout.rows));
            u.fieldGain.Set(mFrame.ringField.gain);
            u.fieldSegments.Set(config.neon.segmentBoosts.empty() ? 0 : 1);
            bindGatherBuffer(u.gather, mFrame.gatherUVFull);
            u.self.Set(self);
            for (int k = 0; k < NEON_BATCH_RECTS; ++k)
            {
                u.windows.window[k].Set(NeonDetail::BATCH_WINDOW_UNIT + k);
            }
            u.tileAtlas.Set(NeonDetail::BATCH_TILE_UNIT);
            mBatchRingMesh.Draw();
            mPrograms.batchRingField.Unuse();
            return;
        }
        bindLightBlocks();
        NeonUniforms::BatchRing &u = mPrograms.batchRingUniforms;
        mPrograms.batchRing.Use();
        uploadNeonUniforms(u.shade, mRectBlocks.ring, mvp, 1.0f, mFrame.huePhase, mRingLimits, false, config);
        u.shade.viewportOrigin.Set(glm::vec2(ctx.viewportOrigin));
        bindGatherBuffer(u.shade.gather, mFrame.gatherUVFull);
        u.self.Set(self);
        for (int k = 0; k < NEON_BATCH_RECTS; ++k)
        {
            u.windows.window[k].Set(NeonDetail::BATCH_WINDOW_UNIT + k);
        }
        u.tileAtlas.Set(NeonDetail::BATCH_TILE_UNIT);
        mBatchRingMesh.Draw();
        mPrograms.batchRing.Unuse();
    }

    bool NeonInstance::RenderBatchTiles(const NeonBatchBlockData &block, int self)
    {
        const int first = static_cast<int>(block.rects[self].tiles.x);
        const int count = static_cast<int>(block.rects[self].tiles.y);
        if (count == 0)
        {
            return false;
        }
        std::vector<float> vertices;
        for (int i = first; i < first + count; ++i)
        {
            NeonBatchCells::PushBox(vertices, block.tiles[i].box);
        }
        const InstanceConfig &config = mCurrentConfig;
        const glm::ivec2 viewport = mFrame.viewport;
        if (!uploadFrameVertices(mBatchTileMesh, viewport, vertices))
        {
            return false;
        }
        const glm::vec2 centre = frameCentre(viewport);

        // Each tile has its own place in the atlas, so its own viewport and
        // projection: frame pixel p lands on texel floor(p) + offset, and
        // vPos is the rect-local position the ring itself would shade at.
        auto draw = [&](Uniform<glm::mat4> &mvp)
        {
            for (int i = 0; i < count; ++i)
            {
                const NeonBatchTile &tile = block.tiles[first + i];
                const glm::ivec4 box(tile.box);
                const glm::ivec2 offset(tile.offset.x, tile.offset.y);
                glViewport(box.x + offset.x, box.y + offset.y, box.z - box.x, box.w - box.y);
                mvp.Set(glm::ortho(tile.box.x - centre.x, tile.box.z - centre.x, tile.box.y - centre.y,
                                   tile.box.w - centre.y, -1.0f, 1.0f));
                mBatchTileMesh.vertexArray.DrawArrays(GL_TRIANGLES, 6, 6 * i);
            }
        };

        if (mFrame.ringField.use)
        {
            const RingFieldLayout &layout = mRingField.layout;
            NeonUniforms::BatchTileField &u = mPrograms.batchTileFieldUniforms;
            mPrograms.batchTileField.Use();
            mRingField.buffer.BindTexture(7);
            u.field.Set(7);
            u.ringLo.Set(layout.origin);
            u.ringHole.Set(glm::vec4(layout.hole));
            u.ringRows.Set(glm::vec2(layout.rows));
            u.fieldGain.Set(mFrame.ringField.gain);
            u.fieldSegments.Set(config.neon.segmentBoosts.empty() ? 0 : 1);
            bindGatherBuffer(u.gather, mFrame.gatherUVFull);
            u.ceiling.Set(static_cast<float>(NEON_LINEAR_MAX));
            draw(u.mvp);
            mPrograms.batchTileField.Unuse();
            return true;
        }
        bindLightBlocks();
        NeonUniforms::BatchTile &u = mPrograms.batchTileUniforms;
        mPrograms.batchTile.Use();
        uploadNeonUniforms(u.shade, mRectBlocks.ring, glm::mat4(1.0f), 1.0f, mFrame.huePhase, mRingLimits, false,
                           config);
        bindGatherBuffer(u.shade.gather, mFrame.gatherUVFull);
        u.ceiling.Set(static_cast<float>(NEON_LINEAR_MAX));
        draw(u.shade.mvp);
        mPrograms.batchTile.Unuse();
        return true;
    }

    const PassKey &NeonInstance::makeTileKey(const NeonBatchBlockData &block, int self,
                                             const Framebuffer &atlas) const
    {
        // Everything RenderBatchTiles draws from. Add an input to that draw (or
        // to the two tile programs) and it belongs here, or a still crossing
        // keeps the light of the frame before the input moved.
        //
        // SHADOWING, as in makeShadeKey:
        //  - the viewport vs the centre and the boxes: it only places them.
        //  - a tile's offset vs the other tiles' boxes: NeonBatchTiles::Pack
        //    is a function of the whole set, so a rect whose own tiles held
        //    still is redrawn when another's moved them.
        //  - the atlas stamp vs a change of size: it also covers a release and
        //    a new context, which nothing else here would see.
        //  - on the field path, the ring field's layout vs its produced stamp
        //    (a layout change re-bakes the field).
        //  - on the shading path, the LUT and block versions vs the gather's
        //    stamp: what re-bakes the emission table redraws the gather.
        PassKey &key = mKeyScratch.tiles;
        key.Clear();
        key.Add(atlas.GetStamp());
        const int first = static_cast<int>(block.rects[self].tiles.x);
        const int count = static_cast<int>(block.rects[self].tiles.y);
        for (int i = first; i < first + count; ++i)
        {
            key.Add(block.tiles[i].box);
            key.Add(block.tiles[i].offset);
        }
        key.Add(frameCentre(mFrame.viewport));
        key.Add(mFrame.viewport);
        key.Add(mFrame.ringField.use ? 1 : 0);
        key.Add(mGather.produced.stamp);
        key.Add(mFrame.gatherUVFull.scale);
        key.Add(mFrame.gatherUVFull.offset);
        const InstanceConfig &config = mCurrentConfig;
        if (mFrame.ringField.use)
        {
            const RingFieldLayout &layout = mRingField.layout;
            key.Add(layout.origin);
            key.Add(layout.hole);
            key.Add(layout.rows);
            key.Add(mRingField.produced.stamp);
            key.Add(mFrame.ringField.gain);
            key.Add(config.neon.segmentBoosts.empty() ? 0 : 1);
            return key;
        }
        // The ring's shading: every uniform (the transform is per tile, and
        // the boxes and centre above stand for it), the textures and blocks by
        // version.
        makeShadeUniforms(glm::mat4(1.0f), 1.0f, mFrame.huePhase, mRingLimits, false, config).AppendTo(key);
        key.Add(mGradientLUT.GetVersion());
        key.Add(mSegmentLUT.GetVersion());
        key.Add(mArcLUT.GetVersion());
        key.Add(mLightBlocks.segment.GetVersion());
        key.Add(mLightBlocks.arc.GetVersion());
        key.Add(mGlowCover.produced.stamp);
        return key;
    }

    bool NeonInstance::AreBatchTilesCurrent(const NeonBatchBlockData &block, int self, const Framebuffer &atlas) const
    {
        return mTileCache.Hit(makeTileKey(block, self, atlas), bypasses(NeonBypass::TILE_REUSE));
    }

    void NeonInstance::CommitBatchTiles(const NeonBatchBlockData &block, int self, const Framebuffer &atlas)
    {
        mTileCache.Commit(makeTileKey(block, self, atlas), true);
    }

    void NeonInstance::RenderBatchPlain(const FrameContext &ctx, const std::vector<float> &vertices,
                                        const SharedBuffer &sum)
    {
        mGL = ctx.glState;
        if (!uploadFrameVertices(mBatchPlainMesh, ctx.viewportSize, vertices))
        {
            return;
        }
        const InstanceConfig &config = mCurrentConfig;
        const glm::vec2 centre = frameCentre(ctx.viewportSize);
        applyCompositeState();
        // This rect's own blit, mask and all, of the summed buffer.
        renderBlitPass(frameMVP(ctx.viewportSize), centre, mFrame.gridUV, ctx.viewportOrigin, config, sum,
                       mBatchPlainMesh);
    }

    void NeonInstance::RenderBatchMixed(const FrameContext &ctx, const std::vector<float> &vertices)
    {
        mGL = ctx.glState;
        if (!uploadFrameVertices(mBatchMixedMesh, ctx.viewportSize, vertices))
        {
            return;
        }
        applyCompositeState();
        NeonUniforms::BatchBlit &u = mPrograms.batchBlitUniforms;
        mPrograms.batchBlit.Use();
        u.mvp.Set(frameMVP(ctx.viewportSize));
        u.viewportOrigin.Set(glm::vec2(ctx.viewportOrigin));
        for (int k = 0; k < NEON_BATCH_RECTS; ++k)
        {
            u.windows.window[k].Set(NeonDetail::BATCH_WINDOW_UNIT + k);
        }
        mBatchMixedMesh.Draw();
        mPrograms.batchBlit.Unuse();
    }

    glm::vec2 NeonInstance::frameCentre(const glm::ivec2 &viewport) const
    {
        const InstanceConfig &config = mCurrentConfig;
        return glm::vec2(config.geometry.position.x + config.geometry.width * 0.5f,
                         static_cast<float>(viewport.y) - config.geometry.position.y - config.geometry.height * 0.5f);
    }

    glm::mat4 NeonInstance::frameMVP(const glm::ivec2 &viewport) const
    {
        return glm::ortho(0.0f, static_cast<float>(viewport.x), 0.0f, static_cast<float>(viewport.y), -1.0f, 1.0f) *
               glm::translate(glm::mat4(1.0f), glm::vec3(frameCentre(viewport), 0.0f));
    }

    bool NeonInstance::uploadFrameVertices(Mesh &mesh, const glm::ivec2 &viewport,
                                           const std::vector<float> &vertices)
    {
        const glm::vec2 centre = frameCentre(viewport);
        mScratchVertices.clear();
        for (size_t i = 0; i + 1 < vertices.size(); i += 2)
        {
            mScratchVertices.push_back(vertices[i] - centre.x);
            mScratchVertices.push_back(vertices[i + 1] - centre.y);
        }
        mesh.Upload(mScratchVertices.data(), mScratchVertices.size());
        return mesh.count > 0;
    }

    void NeonInstance::applyCompositeState()
    {
        mGL->Apply(mGL->OnCaller(PipelineState::PremultipliedOver()));
    }

    void NeonInstance::OnConfigChanged(const NeonRectConfig &rect, const Shape &shape, const NeonLayerInputs &layer)
    {
        // The config the passes read, built from this rect's own inputs: the
        // rect, the layer's resolution scale (D2) and enable folded in, ALL
        // read as NONE where it may not run (D8), and the layer's opaqueOnly.
        // Every other field is the default and is never read.
        mNextConfig.geometry = shape.geometry;
        static_cast<NeonRectConfig &>(mNextConfig.neon) = rect;
        mNextConfig.neon.glowSide = shape.glowSide;
        mNextConfig.neon.glowSideSoftness = shape.glowSideSoftness;
        mNextConfig.neon.enable = layer.enable && rect.enable && shape.enable;
        mNextConfig.neon.resolutionScale = layer.resolutionScale;
        mNextConfig.debug.opaqueOnly = layer.opaqueOnly;
        // Read by the offscreen phase, which lays the reduced buffer out from
        // it and compares that layout to the last one drawn - so a change
        // needs no rebuild here, and the early return below may stand.
        mRegionBuffers = layer.regionBuffers;
        const bool demote = rect.opaqueMode == OpaqueMode::ALL && !layer.fillAllAllowed;
        if (demote)
        {
            mNextConfig.neon.opaqueMode = OpaqueMode::NONE;
        }
        if (demote && !mFillAllDemoted)
        {
            LOG_W("%s: OpaqueMode::ALL is honoured only on the backmost enabled rect (it clears the whole "
                  "viewport); drawn as NONE.",
                  mLabel.c_str());
        }
        mFillAllDemoted = demote;

        // Nothing this rect reads moved: another rect's animation, or another
        // layer's, brought us here. The body would find every field equal and
        // do nothing but recompute what is idempotent, so do not run it - but
        // the first call always runs, and so does every call under
        // NeonBypass::REBUILD, which exists to run the rebuilds regardless.
        if (mConfigured && !rebuilding() && mNextConfig.geometry == mCurrentConfig.geometry &&
            mNextConfig.neon == mCurrentConfig.neon && mNextConfig.debug.opaqueOnly == mCurrentConfig.debug.opaqueOnly)
        {
            return;
        }
        mConfigured = true;
        applyConfig(mNextConfig);
        mRebuildOnce = false;
    }

    void NeonInstance::applyConfig(const InstanceConfig &config)
    {
        // Nothing is invalidated here: pass 1b's reuse (mOffscreen) and the
        // fields' schedules read what they are functions of when they next
        // decide (RenderOffscreen), so this call - which comes whenever the
        // COMPOSITED config changed, another layer's fields included, and for
        // an animation of one every frame - clears nothing it does not move.
        // Accumulated until the next Render consumes it: this call can come
        // more than once between two frames.
        mIntensityMoving = mIntensityMoving || config.neon.intensity != mCurrentConfig.neon.intensity;

        // Snapshot dirtiness before we overwrite mCurrentConfig. Each rebuild
        // is gated on the exact set of fields it reads (see the corresponding
        // methods below) - dragging a slider like `bloomStrength` used to
        // re-upload the whole LUT and loop-samples UBO every frame; now only
        // the geometry quad refreshes.
        //
        // resolutionScale and numSamples join geometry on the sample walk:
        // the samples are stored pre-scaled, and only the first numSamples of
        // them are filled. Both therefore reach the quad as well, through
        // samplesDirty.
        //
        // NeonBypass::REBUILD sets every one of these gates, below too.
        const bool rebuildAll = rebuilding();
        const bool samplesDirty = rebuildAll || config.geometry != mCurrentConfig.geometry ||
                                  config.neon.resolutionScale != mCurrentConfig.neon.resolutionScale ||
                                  config.neon.numSamples != mCurrentConfig.neon.numSamples;
        const bool geometryDirty = samplesDirty ||
                                   config.neon.glowRadius != mCurrentConfig.neon.glowRadius ||
                                   config.neon.bloomStrength != mCurrentConfig.neon.bloomStrength ||
                                   config.neon.intensity != mCurrentConfig.neon.intensity ||
                                   // lineWidth feeds setupGeometry's filament-reach floor, which is
                                   // what sizes the quad whenever glowRadius is small. Miss it and a
                                   // widened filament keeps the old, tighter margin and gets clipped
                                   // on the OUTSIDE only (the quad bounds the exterior; the interior
                                   // is always covered) - the "outer glow dropped at glowRadius 0"
                                   // report. Only bites at small glowRadius, because above
                                   // lineWidth / 10.4 the glow term wins the max() anyway.
                                   config.neon.lineWidth != mCurrentConfig.neon.lineWidth ||
                                   // filamentFalloff sets how many sigmas the filament
                                   // reaches, so it sizes the quad too (see setupGeometry).
                                   config.neon.filamentFalloff != mCurrentConfig.neon.filamentFalloff ||
                                   config.neon.outsideCutoff != mCurrentConfig.neon.outsideCutoff ||
                                   // glowSide and insideCutoff BOUND THE QUAD NOW. They did not
                                   // when this gate was written - the quad was rect + glow reach
                                   // whatever the glow did with its own interior, so both of these
                                   // moved only the shader's discards. @ref setupGeometry now caps
                                   // the margin under GlowSide::INSIDE and cuts a hole for the
                                   // other two, so a change to either has to rebuild it.
                                   //
                                   // Missing them does not under-draw, it draws the PREVIOUS
                                   // config's bound: switching BOTH + insideCutoff 8 to INSIDE with
                                   // no cutoff kept the ring built for the first and rendered the
                                   // second through it, holing out 48131 px of lit interior and
                                   // leaving a 12 px frame of glow round the inside of the edge.
                                   // The same shape of mistake as adding a field to a Config struct
                                   // and not to its operator== - see AGENTS.md.
                                   config.neon.glowSide != mCurrentConfig.neon.glowSide ||
                                   config.neon.insideCutoff != mCurrentConfig.neon.insideCutoff;
        // The fill ring is bounded by the FILL's own cutoff pair (sizes and
        // feathers), not by the glow reach, so it gets its own gate rather
        // than riding on geometryDirty: opaqueMode and the fill cutoffs move
        // the ring but not the glow quad, and glowRadius / bloomStrength / the
        // glow cutoffs move the glow quad but not the ring. Only the geometry
        // moves both.
        const bool fillDirty = rebuildAll || config.geometry != mCurrentConfig.geometry ||
                               config.neon.opaqueMode != mCurrentConfig.neon.opaqueMode ||
                               config.neon.opaqueInsideCutoff != mCurrentConfig.neon.opaqueInsideCutoff ||
                               config.neon.opaqueOutsideCutoff != mCurrentConfig.neon.opaqueOutsideCutoff;
        // The segment list is read straight from the config (the renderer keeps
        // no copy of it), so this flag only gates the glow coverage table's
        // dirty-piece mask below.
        const bool segmentsDirty = rebuildAll || config.neon.segmentBoosts != mCurrentConfig.neon.segmentBoosts;
        const bool arcsDirty = rebuildAll || config.neon.arcs != mCurrentConfig.neon.arcs;
        // The glow coverage table's inputs, exactly: the two light blocks
        // and
        // what renderGlowCoverPass reads off the config - the perimeter, the
        // drawn corner radius and the straights, all from width, height and
        // cornerRadius; the winding; and the glow radius. Not the rect's
        // POSITION: the table is in perimeter units, so a moving rect bakes
        // nothing. Add a uniform to that pass and it belongs here.
        //
        // The config-side half moves every piece of the table; the light
        // blocks move only the pieces a changed light reaches, worked out
        // below once the segment lists are compared
        // (GetGlowCoverDirtyArcPieces, GetGlowCoverDirtySegmentPieces).
        const bool glowCoverShapeDirty = rebuildAll || config.geometry.width != mCurrentConfig.geometry.width ||
                                         config.geometry.height != mCurrentConfig.geometry.height ||
                                         config.geometry.cornerRadius != mCurrentConfig.geometry.cornerRadius ||
                                         config.geometry.winding != mCurrentConfig.geometry.winding ||
                                         config.neon.glowRadius != mCurrentConfig.neon.glowRadius;
        // Overflow warnings, before mCurrentConfig is overwritten below: the
        // previous counts are still in it, which is what lets these fire once
        // per overflow without a latch of their own.
        //
        // Both count what the HOST ASKED FOR, not what survives: every
        // consumer of the segment list clamps to MAX_SEGMENT_BOOSTS itself, so
        // the list is never truncated in a copy where its length could be
        // measured.
        WarnOnOverflow("arcs", mCurrentConfig.neon.arcs.size(), config.neon.arcs.size(),
                       int(MAX_ARCS));
        WarnOnOverflow("segments", mCurrentConfig.neon.segmentBoosts.size(),
                       config.neon.segmentBoosts.size(), int(MAX_SEGMENT_BOOSTS));

        // The segment block as the glow coverage table last saw it: packed
        // from the previous config's list, before mCurrentConfig is replaced.
        const SegmentBlockData oldSegmentBlock = PackSegmentBlock(mCurrentConfig.neon.segmentBoosts);

        // The quad's interior hole is sized for the brightest emission the
        // glow can carry (GetGlowInnerReach), which moves with the arcs'
        // intensities and the segments' boosts - inputs geometryDirty does not
        // otherwise have. Gated on that one number, after the refill above,
        // rather than on the two lists: a segment travelling round the ring
        // changes its list every frame and the number never. Miss it and a
        // boost raised under a hole cut for a dimmer glow clips its halo.
        const bool emissionDirty = rebuildAll || GetGlowEmissionBound(config, config.neon.segmentBoosts) != mGlowEmission;

        // The emission table needs nothing from here. It is keyed on what its
        // pass binds - two uniforms by value, three LUTs and two light blocks
        // by upload count (isEmissionTableStale) - so a change that moves one
        // of those re-bakes it through that count, and a change that moves
        // none (intensity, bloom, the glow, the rect) re-bakes nothing.
        //
        // The glow coverage table is gated here instead, on the narrow,
        // visible set of inputs above. Gated wide, it re-ran every frame under
        // any animation at all - intensity, colour, or a field of another
        // layer entirely - for a table none of those move. And per PIECE: a
        // light that moved re-bakes only the pieces its old and new supports
        // reach, so a segment travelling along one straight re-bakes that
        // straight's band, not the whole table. Accumulated, because OnConfigChanged can
        // run more than once between frames.
        //
        // And per light TYPE: the arcs' channels and the segments' are dirtied
        // separately, so arcs animating over still segments never re-integrate
        // the segments' bells (see GlowCoverTable::dirtyArcPieces).
        if (glowCoverShapeDirty)
        {
            mGlowCover.dirtyArcPieces = GLOW_COVER_ALL_PIECES;
            mGlowCover.dirtySegmentPieces = GLOW_COVER_ALL_PIECES;
        }
        else
        {
            if (arcsDirty)
            {
                mGlowCover.dirtyArcPieces |= GetGlowCoverDirtyArcPieces(PackArcBlock(mCurrentConfig.neon.arcs, GetPerimeter(mCurrentConfig)),
                                                                        PackArcBlock(config.neon.arcs, GetPerimeter(config)), config);
            }
            if (segmentsDirty)
            {
                mGlowCover.dirtySegmentPieces |=
                    GetGlowCoverDirtySegmentPieces(oldSegmentBlock, PackSegmentBlock(config.neon.segmentBoosts), config);
            }
        }
        // The width the table wants for this config, applied by
        // ensureGlowCoverBuffer on the next frame that reads it (GL calls are
        // Render's). Every input is in glowCoverShapeDirty, so a new width
        // only ever comes with every piece already dirty; it is computed
        // whatever that says anyway, since a host whose first config matches
        // the defaults it is compared against never sets that flag.
        mGlowCover.wantedWidth = GetGlowCoverWidth(config);
        // And the segments': a table of their own at the width their
        // narrowest bell wants, or none - no segments, or segments so short
        // their table would be nearly the main one's width, where the copy
        // saves nothing. With a margin on the way back out, so a segment
        // whose length swings round the threshold does not flip the mode
        // (each flip re-bakes every segment piece) every frame.
        mGlowCover.segWantedWidth =
            GetGlowCoverSegmentWidth(PackSegmentBlock(config.neon.segmentBoosts), config, mGlowCover.wantedWidth);
        const float directShare = static_cast<float>(GLOW_COVER_SEG_DIRECT_SHARE) * (mGlowCover.segDirect ? 1.0f : 1.2f);
        mGlowCover.segWantedDirect = mGlowCover.fillUnavailable || config.neon.segmentBoosts.empty() ||
                                     float(mGlowCover.segWantedWidth) >= directShare * float(mGlowCover.wantedWidth);
        // The light blocks have no gate here: packLightBlocks packs them on
        // every frame and UniformBuffer::SetData skips an upload whose bytes
        // match the last one. They used to be gated on segmentsDirty ||
        // arcsDirty, which missed the perimeter - PackArcFlags turns the
        // feathers' px into perimeter fractions - so a resized rect kept the
        // old abutment flags, up to 3 levels off until the arcs next changed
        // (V28). A gate on a hand-written input list is what can go stale; the
        // byte compare cannot.

        mCurrentConfig = config;

        // Give the reduced buffer back the moment the layer is switched off.
        // With the glow coverage table below it is one of the only allocations in this
        // renderer that are not a handful of KB: at 1920x1080 and scale 0.5
        // the reduced buffer is 2.1 MB of colour attachment, and nothing else
        // here freed it, so a host that enabled the neon at a reduced scale
        // during setup and then turned it off held that for the life of the
        // effect. Everything else the renderer owns - the three atlases, the
        // emission table, the UBOs, the quads - is fixed-size and small enough
        // that reclaiming it would cost more in reallocation than it saves.
        //
        // Cheap to get wrong in only one direction, and this is the safe one:
        // @ref renderShadePass re-Resizes before it binds, so a release of a
        // buffer that turns out to be wanted again costs one allocation on the
        // next drawn frame and nothing else. Resize's own early-out then keeps
        // it allocated for as long as the size and format hold.
        //
        // Here rather than in Render because Render must not be the thing that
        // deletes a framebuffer - see Framebuffer::Release on why the deletion
        // wants to be outside a pass. This runs between frames, from SetConfig
        // or the effect's active-config refresh.
        //
        // BEFORE the shader-validity return below, which guards REBUILDS: a
        // release is not one, and this path is also reachable pre-Initialize
        // (AddRenderer calls OnConfigChanged), where Release no-ops on the
        // buffer it finds unallocated.
        if (!config.neon.enable)
        {
            // The shared buffer: a reader finds it not ready from here on.
            mScaled->Release();
        }
        // The glow coverage table, 1 MB at RGBA16F, is given back only when the
        // layer is switched off - not when the ring turns uniform and stops
        // reading it, which an arc animation reaching length 1 does once per
        // loop, and which would then reallocate it on the way back. Released
        // or never allocated, ensureGlowCoverBuffer reallocates it, and marks
        // it for a bake, on the next frame that reads it. The gather buffer
        // likewise: every frame gathers into it at every scale, so only a
        // disabled layer has no use for it.
        if (!config.neon.enable)
        {
            mGlowCover.buffer.Release();
            mGather.buffer.Release();
        }
        // The segment table goes with the main one, and whenever the segments
        // are baked into the main table directly. Here, as the main table's
        // release is, because Render must not delete a framebuffer; a table
        // released and wanted again is reallocated (and baked whole) by
        // ensureGlowCoverBuffer.
        if (!config.neon.enable || mGlowCover.segWantedDirect)
        {
            mGlowCover.segBuffer.Release();
        }

        // Rebuilds need the GL objects Initialize creates. The neon.frag
        // programs are no gate any more - they are built on first draw, so a
        // valid program no longer means "initialised".
        if (!mInitialized)
        {
            return;
        }

        if (samplesDirty)
        {
            rebuildLoopSamples(config);
        }

        if (geometryDirty || emissionDirty)
        {
            setupGeometry(config);
            // The blit / ring partition, after setupGeometry because the blit's
            // outer frame reads the glow margin it computes. Gated on the same
            // set: the ring is sized by the filament and the scale and clipped
            // by glowSide and the cutoffs, and the blit is bounded by the glow
            // margin too - all of them in geometryDirty already.
            setupRingGeometry(config);
        }

        if (fillDirty)
        {
            setupFillGeometry(config);
        }

        bakeLUTs(config);

        // The field goes with any config that cannot use it: a hue that
        // stopped rotating with the intensity still. Not on the ring's opacity, which is the upload's rather
        // than the config's: a rotating hue over a ring that is not opaque
        // keeps a field it does not read until the next change.
        if (!IsFieldEligible(config, true, mIntensityMoving) ||
            !FieldFillsRegion(GetAnnulusArea(mGlowBounds),
                              GetFieldRegion(config, mGlowBounds.outer, mGlowField.schedule.viewport.x,
                                             mGlowField.schedule.viewport.y),
                              GetClampedResolutionScale(config)))
        {
            mGlowField.buffer.Release();
            mGlowField.schedule.current = false;
        }
        // The ring's field likewise, on its own conditions.
        if (!IsRingFieldEligible(config, true))
        {
            mRingField.buffer.Release();
            mRingField.schedule.current = false;
        }
    }

    void NeonInstance::Mesh::Upload(const float *data, size_t floatCount)
    {
        if (MeshUploadIsRedundant(last, vertexArray.HoldsData(), data, floatCount))
        {
            count = static_cast<int>(floatCount / 2);
            return;
        }
        vertexArray.SetVertexData(data, floatCount * sizeof(float), GL_DYNAMIC_DRAW);
        stamp.Bump();
        last.assign(data, data + floatCount);
        count = static_cast<int>(floatCount / 2);
    }

    void NeonInstance::Mesh::Draw()
    {
        vertexArray.DrawArrays(GL_TRIANGLES, count);
    }

    NeonInstance::LazyBake::Decision NeonInstance::LazyBake::Decide(const glm::ivec2 &frameViewport,
                                                                    uint64_t frameGradientVersion, bool firstFrame,
                                                                    float frameIntensity, bool intensityMoving)
    {
        if (frameViewport != viewport || frameGradientVersion != gradientVersion)
        {
            viewport = frameViewport;
            gradientVersion = frameGradientVersion;
            Invalidate();
        }
        Decision decision;
        if (current)
        {
            decision.use = true;
            if (frameIntensity != intensity)
            {
                // Scaled while the intensity moves below the bake's - whose
                // quad covers this one's - and baked again, exactly, when it
                // climbs past it or stops anywhere else.
                if (intensityMoving && frameIntensity >= 0.0f && frameIntensity < intensity)
                {
                    decision.gain = frameIntensity / intensity;
                }
                else
                {
                    decision.bake = true;
                }
            }
        }
        else if (settled)
        {
            decision.bake = true;
            decision.use = true;
        }
        else if (firstFrame)
        {
            decision.bake = true;
        }
        else
        {
            settled = true;
        }
        return decision;
    }

    bool NeonInstance::ensureGlowCoverFillProgram()
    {
        // Only for segments that get a table of their own. A fill that will
        // not build is no reason to draw no glow: the segments go back into
        // the main table's bake, for good, and that path needs nothing more.
        if (mGlowCover.segWantedDirect)
        {
            return true;
        }
        if (!mPrograms.EnsureGlowCoverFillProgram())
        {
            mGlowCover.fillUnavailable = true;
            mGlowCover.segWantedDirect = true;
            // The table may exist from an earlier frame (the fill failed on
            // a later one, I130): nothing reads it from here on, so give it
            // back now rather than at the next config change. Offscreen
            // phase only - this is not called from the caller-target run.
            mGlowCover.segBuffer.Release();
        }
        return true;
    }

    bool NeonInstance::ensureFieldPrograms()
    {
        if (!mPrograms.EnsureFieldPrograms())
        {
            mGlowField.schedule.unavailable = true;
            return false;
        }
        return true;
    }

    bool NeonInstance::ensureRingFieldPrograms()
    {
        if (!ensureFieldPrograms())
        {
            mRingField.schedule.unavailable = true;
            return false;
        }
        if (!mPrograms.EnsureRingFieldCompositeProgram())
        {
            mRingField.schedule.unavailable = true;
            return false;
        }
        return true;
    }

    bool NeonInstance::ensureGlowCoverBuffer(bool segments)
    {
        // A live buffer is kept while it can hold this config: this runs every
        // frame a partly lit ring draws. It cannot when segments have appeared
        // on a two-channel table, which has nowhere to put them. The other way
        // round keeps what it has: a four-channel table with no segments reads
        // its .b / .a as zeros like a two-channel one, and dropping back to two
        // would reallocate the table every time a transient segment came and
        // went - so a reallocation for any reason keeps four channels too.
        //
        // Nor when the width the config wants (mGlowCover.wantedWidth,
        // GetGlowCoverWidth) is MORE than it has, or at least two
        // GLOW_COVER_WIDTH_STEPs less. Between the two the wider table stays
        // and is used as it is - more interior columns than needed, which is
        // correct and costs a little more bake - so a resizing rect, or a glow
        // radius that oscillates, does not reallocate it every frame.
        auto widthHolds = [](int wanted, int width)
        { return wanted <= width && wanted > width - 2 * int(GLOW_COVER_WIDTH_STEP); };
        bool fourChannel = segments;
        bool mainHolds = false;
        if (mGlowCover.buffer.IsValid())
        {
            const GLint format = mGlowCover.buffer.GetInternalFormat();
            const bool twoChannel = (format == GL_RG16F || format == GL_RG8);
            mainHolds = (!segments || !twoChannel) && widthHolds(mGlowCover.wantedWidth, mGlowCover.layout.width);
            fourChannel = segments || !twoChannel;
        }
        if (!mainHolds)
        {
            const GlowCoverLayout layout = MakeGlowCoverLayout(mGlowCover.wantedWidth);

            // Over GLOW_COVER_FORMATS (or its RG twin), with a linear filter:
            // the consumer interpolates between neighbouring positions round
            // each piece. Resumed from mGlowCover.format, because this buffer
            // is released with the layer and when it goes unread, and cannot
            // record a refused format in its own attachment. One tier holds
            // for both lists: a row's index is its precision in either.
            const TargetFormat *formats = fourChannel ? GLOW_COVER_FORMATS : GLOW_COVER_FORMATS_RG;
            if (!ResizeInBestFormat(mGlowCover.buffer, formats, std::size(GLOW_COVER_FORMATS), mGlowCover.format,
                                    layout.width, GLOW_COVER_HEIGHT, GL_LINEAR, 1, "glow coverage",
                                    "The halo and bloom coverage will be stored at 8 bits."))
            {
                return false;
            }
            // The layout the bake and every read take from now on - set with
            // the allocation, since its width IS the texture's.
            mGlowCover.layout = layout;
            // Undefined texels until a bake writes them - whatever the flag
            // said about the buffer this one replaces. In the segment table's
            // mode the segment pieces' fill has to run again too, which the
            // segment mask does.
            mGlowCover.dirtyArcPieces = GLOW_COVER_ALL_PIECES;
            mGlowCover.dirtySegmentPieces = GLOW_COVER_ALL_PIECES;
        }

        // The segments: baked into the main table directly, or into a table
        // of their own and copied in. Either way, a change of mode re-bakes
        // every segment piece: the main table's .b / .a hold the other mode's
        // values until then.
        const bool direct = !segments || mGlowCover.segWantedDirect;
        if (direct != mGlowCover.segDirect)
        {
            mGlowCover.segDirect = direct;
            mGlowCover.dirtySegmentPieces = GLOW_COVER_ALL_PIECES;
        }
        if (direct)
        {
            return true;
        }
        if (mGlowCover.segBuffer.IsValid() && widthHolds(mGlowCover.segWantedWidth, mGlowCover.segLayout.width))
        {
            return true;
        }
        // Two channels, a precision tier of its own (I116): a refused RG16F
        // here must not send the main table's next allocation to RGBA8. Should it fail, the
        // segments go back into the main table, which needs nothing more.
        const GlowCoverLayout segLayout = MakeGlowCoverSegmentLayout(mGlowCover.segWantedWidth);
        if (!ResizeInBestFormat(mGlowCover.segBuffer, GLOW_COVER_FORMATS_RG, std::size(GLOW_COVER_FORMATS_RG),
                                mGlowCover.segFormat, segLayout.width, GLOW_COVER_HEIGHT, GL_LINEAR, 1,
                                "segment coverage", "The segments' coverage will be stored at 8 bits."))
        {
            mGlowCover.fillUnavailable = true;
            mGlowCover.segWantedDirect = true;
            mGlowCover.segDirect = true;
            mGlowCover.dirtySegmentPieces = GLOW_COVER_ALL_PIECES;
            return true;
        }
        mGlowCover.segLayout = segLayout;
        mGlowCover.dirtySegmentPieces = GLOW_COVER_ALL_PIECES;
        return true;
    }

    void NeonInstance::rebuildLoopSamples(const InstanceConfig &config)
    {
        // Evenly spaced points (by arc length) around the rounded-rect perimeter.
        // Drives the additive halo/spill/colour gather in the fragment shader.
        // Uploaded directly to the std140 UBO: vec4[N] where .xy holds the
        // position in SCALED px - raw float32 through the constant cache, no
        // decode step in the shader. (.zw stays 0 - the shader recovers a
        // fragment's continuous perimeter position geometrically from vPos, so
        // the per-sample phase pairs are no longer needed.)
        //
        // Only the first `n` entries are written; the rest of the block stays
        // (0,0,0,0) and is never read, because the shader's loop bound is the
        // same `n`. The spacing is 1/n of the perimeter, so lowering the count
        // spreads the samples rather than truncating the walk partway round.
        const float scale = GetClampedResolutionScale(config);
        const int n = GetClampedNumSamples(config);

        LoopSamplesBlockData block = {};
        for (int i = 0; i < n; ++i)
        {
            float t = static_cast<float>(i) / static_cast<float>(n);
            glm::vec2 p = GeometryUtils::GetPointOnRectangle(t, config.geometry) * scale;
            block.samples[i] = glm::vec4(p, 0.0f, 0.0f);
        }
        mLoopSamplesBlock.SetData(&block, sizeof(block));
    }

    void NeonInstance::bakeLUTs(const InstanceConfig &config)
    {
        // All three LUT wrappers self-guard: each re-bakes only when the inputs
        // it actually reads have moved, so this is called unconditionally and
        // no dirty flag lives at the call site. The live fields an animation
        // rewrites every frame (a segment's position / length / boost, an arc's
        // start / length / intensity) ride the UBOs and never dirty a LUT.
        //
        // The ring width is a runtime knob; a change to it makes GradientRingLUT
        // SNAP rather than fade, since two rings of different length cannot be
        // blended element-wise. The two atlases below keep fixed widths - a
        // segment or arc span is short and does not wrap, so extra texels would
        // only pad head and tail.
        showGradientRing(config);
        mSegmentLUT.Bake(config.neon.segmentBoosts, SEGMENT_LUT_WIDTH, MAX_SEGMENT_BOOSTS);
        mArcLUT.Bake(config.neon.arcs, ARC_LUT_WIDTH, MAX_ARCS);
    }

    void NeonInstance::showGradientRing(const InstanceConfig &config)
    {
        mGradientLUT.Show(config.neon.colorStops, config.neon.blendSpace, config.neon.gradientLutSize,
                          config.neon.colorTransition, mClockTime);
    }

    void NeonInstance::packLightBlocks(const InstanceConfig &config)
    {
        // Both the emission pre-pass and the main pass read these, so they are
        // current before either draws.
        //
        // Packed on EVERY frame, ungated: the contents are a pure function of
        // the config, so a frame that changed nothing reproduces the bytes and
        // UniformBuffer::SetData skips the upload (moving no upload count, so
        // nothing downstream re-bakes). The cost is PackArcFlags' 8 x 8 loop
        // and two 144-byte compares; a gate on a list of inputs missed the
        // perimeter once (V28). The binding is unconditional too:
        // glBindBufferBase writes global context state that a host (or a
        // future pass) can repoint between frames, and re-asserting it costs
        // two calls against a whole frame's worth of drawing, so it stays
        // unconditional rather than being inferred from a flag this class
        // owns.
        packLightBlockData(config);
        bindLightBlocks();
    }

    void NeonInstance::bindLightBlocks()
    {
        mLightBlocks.segment.BindBase(SEGMENT_BLOCK_BINDING);
        mLightBlocks.arc.BindBase(ARC_BLOCK_BINDING);
    }

    void NeonInstance::packLightBlockData(const InstanceConfig &config)
    {
        // Pack the segment vector as vec4(position, invSigma, boost, hasStops)
        // into the std140 SegmentBlock UBO (DALi-compatible pattern - see
        // neon.frag). Empty vector -> uSegmentCount=0 and both shaders skip the
        // whole feature.
        // Read from @p config as it stands: the renderer keeps no copy of the
        // segment list, so there is nothing to refill and nothing to go stale.
        const SegmentBlockData segBlock = PackSegmentBlock(config.neon.segmentBoosts);
        mLightBlocks.segment.SetData(&segBlock, sizeof(segBlock));

        // The arcs, with .w the PackArcFlags bitmask: it picks between the
        // winner arc's own atlas row and the base gradient in the shader's
        // winner-take-all branch, and carries the abut bits.
        const ArcBlockData arcBlock = PackArcBlock(config.neon.arcs, GetPerimeter(config));
        mLightBlocks.arc.SetData(&arcBlock, sizeof(arcBlock));
    }


    void NeonInstance::setupGeometry(const InstanceConfig &config)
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
        mGlowLimits.quadMargin = margin;

        // The edge ring shades at FULL resolution and applies its own masks,
        // so it fades against the margin at scale 1.0 with no guard band,
        // rather than this one - which carries the Nyquist-widened filament
        // and the guard. See renderRingPass.
        mRingLimits.quadMargin = GetGlowMargin(config, 1.0f, false);

        float halfW = config.geometry.width * 0.5f * scale;
        float halfH = config.geometry.height * 0.5f * scale;

        // GlowSide::INSIDE discards every fragment past the rect edge, so the
        // entire exterior margin is rasterised and thrown away - at glowRadius
        // 20 on a 900x600 rect that is 1248 px of quad per side, shaded and
        // discarded, for a lit region that stops at the edge.
        //
        // This is the same move @ref setupGeometry already makes for an outside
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
        // (setupRingGeometry), and pass 1 writes colour only, which nothing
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
        mGlowEmission = GetGlowEmissionBound(config, config.neon.segmentBoosts);
        // NeonBypass::GLOW_HOLE: the sentinel GetGlowInnerReach itself returns
        // when the glow never falls under the level - no hole, the plain quad.
        mGlowInnerReach =
            bypasses(NeonBypass::GLOW_HOLE) ? CUTOFF_DISABLED_SIZE : GetGlowInnerReach(config, scale, mGlowEmission);
        // Where neon.frag may skip a corner arc outright, for pass 1 and for
        // the edge ring - from the same emission bound, so under the same gate.
        // NeonBypass::CORNER_SKIP: the sentinel GetCornerSkip returns when no
        // distance qualifies, so addCornerPiece never returns early.
        const bool skipCorners = !bypasses(NeonBypass::CORNER_SKIP);
        mGlowLimits.cornerSkip =
            skipCorners ? GetCornerSkip(config, scale, mGlowEmission) : CUTOFF_DISABLED_SIZE * scale;
        mRingLimits.cornerSkip =
            skipCorners ? GetCornerSkip(config, 1.0f, mGlowEmission) : CUTOFF_DISABLED_SIZE;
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
            innerReach = std::min(innerReach, mGlowInnerReach);
        }
        const float innerMargin = (innerReach + GLOW_EDGE_SAFETY) * scale;

        const float ow = halfW + geomMargin;
        const float oh = halfH + geomMargin;

        // HOLE, by the same construction @ref setupFillGeometry uses and for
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
        // setupRingGeometry. A hole exists only when both extents are positive.
        mGlowBounds.outer = glm::vec2(ow, oh) / scale;
        mGlowBounds.hole = (iw > 0.0f && ih > 0.0f) ? glm::vec2(iw, ih) / scale : glm::vec2(0.0f);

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
            mGlowMesh.Upload(quad, sizeof(quad) / sizeof(float));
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
        // an implicit sync. Same reasoning in @ref setupFillGeometry.
        mGlowMesh.Upload(verts, sizeof(verts) / sizeof(float));
    }

    void NeonInstance::setupFillGeometry(const InstanceConfig &config)
    {
        // Bound the opaque fill with geometry, exactly as @ref setupGeometry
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
        // all - @ref renderFillPass clears instead. That is ALL by
        // definition and BOTH with both cutoffs disabled by arithmetic; see
        // @ref FillsWholeViewport, which is the ONE place the two passes agree
        // on the question. NONE never reaches the pass at all.
        const OpaqueMode mode = config.neon.opaqueMode;
        if (mode == OpaqueMode::NONE || FillsWholeViewport(config.neon))
        {
            mFillMesh.count = 0;
            return;
        }

        // How far the fill's coverage can run past each rect edge side: out
        // to the END of that side's feather (GetCutoffEnd) - solid up to
        // size, gone by size + softness at or above the floor. The floor is
        // black-rect.frag's `aa`, fwidth(d): a nominal ONE pixel is passed,
        // as setupGeometry does for the edge ring, so a near-zero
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
        // at the end of @ref setupGeometry. Latent here rather than live: the
        // ring's dirty set (geometry, opaqueMode, the fill's two cutoffs)
        // contains no animatable field today, so this fires on host
        // edits and not per frame. It is hinted correctly anyway, because the
        // day a cutoff or the geometry becomes animatable is not the day
        // anyone will think to come back and look at a usage flag.
        mFillMesh.Upload(verts, sizeof(verts) / sizeof(float));
    }

    void NeonInstance::setupRingGeometry(const InstanceConfig &config)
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
        // exactly - the same argument as setupFillGeometry's outer edge. HOLE:
        // the largest axis-aligned rectangle inside the INWARD parallel curve.
        // The ring over-covers its band near the corners, and those few pixels
        // are shaded at full resolution, which is exact.
        const EdgeExtent ring = GetRingExtent(config, scale);
        const glm::vec2 ringOuter = GetCircumscribedBox(halfW, halfH, ring.out);
        const glm::vec2 ringHole = GetInscribedBox(halfW, halfH, radius, -ring.in);
        mRingBounds = Annulus{ringOuter, ringHole};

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
        const float glowBound = (mGlowLimits.quadMargin + FOOTPRINT_TEXELS) / scale + 1.0f;
        const float glowInnerBound = mGlowInnerReach + FOOTPRINT_TEXELS / scale + 1.0f;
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
        mBlitBounds = Annulus{blitOuter, blitHole};

        // A summed frame's ring: a pixel wider each way, the predicate in the
        // shader deciding which pixels are its own.
        std::vector<float> batchRingVerts;
        batchRingVerts.reserve(48);
        if (ringOuter.x > 0.0f && ringOuter.y > 0.0f)
        {
            PushAnnulus(batchRingVerts, ringOuter + glm::vec2(1.0f),
                        glm::max(ringHole - glm::vec2(1.0f), glm::vec2(0.0f)));
        }
        mBatchRingMesh.Upload(batchRingVerts.data(), batchRingVerts.size());

        // The GATHER pass's area, in pass 1's SCALED space: everything pass 1
        // or the ring will read the gather at, plus the gather's own bilinear
        // footprint. Pass 1 reads it at every texel of its quad and the ring at
        // every pixel of its annulus, so this is the union of the two, grown
        // by FOOTPRINT_TEXELS gather texels plus a pixel at both edges - the
        // inner one included, since the passes that shade can reach into a
        // hole by that footprint too. Drawn with no culls (see neon.frag), so
        // every texel either of them can touch holds a real gather.
        const float gatherPad = FOOTPRINT_TEXELS / GetGatherScale(config, scale) + 1.0f;
        const glm::vec2 gatherOuter = glm::max(mGlowBounds.outer, ringOuter) + glm::vec2(gatherPad);
        const glm::vec2 holeBoth = glm::min(mGlowBounds.hole, ringHole);
        const glm::vec2 gatherHole = (holeBoth.x > 0.0f && holeBoth.y > 0.0f)
                                         ? glm::max(holeBoth - glm::vec2(gatherPad), glm::vec2(0.0f))
                                         : glm::vec2(0.0f);
        std::vector<float> gatherVerts;
        gatherVerts.reserve(48);
        PushAnnulus(gatherVerts, gatherOuter * scale, gatherHole * scale);
        mGatherBounds = Annulus{gatherOuter, gatherHole};

        // GL_DYNAMIC_DRAW and no SetAttribPointer, as in setupGeometry - and
        // for its reason too: this runs under geometryDirty, which an
        // intensity animation sets every frame.
        mGatherMesh.Upload(gatherVerts.data(), gatherVerts.size());
        mRingMesh.Upload(ringVerts.data(), ringVerts.size());
        mBlitMesh.Upload(blitVerts.data(), blitVerts.size());
    }

    const PassKey &NeonInstance::makeEmissionKey(float huePhase, const InstanceConfig &config) const
    {
        // Exactly what DrawEmissionSlice uploads and binds. Add an input to
        // that pass and it belongs here, or the table goes stale whenever that
        // input alone moves.
        //
        // The hue phase is the whole of the shader's time (`float ti = si -
        // uHuePhase`). While the hue rate is 0 it does not move (mHuePhase), so
        // time then never re-bakes the table. Compared bitwise: the shader is
        // handed the identical float, so two bakes at the same bits agree bit
        // for bit, and a moving clock essentially never lands on the same phase
        // twice.
        PassKey &key = mKeyScratch.emission;
        key.Clear();
        key.Add(GetClampedNumSamples(config));
        key.Add(mGradientLUT.GetVersion());
        key.Add(mSegmentLUT.GetVersion());
        key.Add(mArcLUT.GetVersion());
        key.Add(mLightBlocks.segment.GetVersion());
        key.Add(mLightBlocks.arc.GetVersion());
        key.Add(huePhase);
        return key;
    }

    bool NeonInstance::isEmissionTableStale(float huePhase, const InstanceConfig &config) const
    {
        return !mEmission.cache.Hit(makeEmissionKey(huePhase, config), bypasses(NeonBypass::EMISSION));
    }

    const PassKey &NeonInstance::makeGatherKey(const InstanceConfig &config, int viewportWidth, int viewportHeight) const
    {
        // Exactly what renderGatherPass uploads and binds, besides the
        // projection - its region - and the quad: uploadShapeUniforms'
        // shape, bindGatherInputs' samples and table, and the attachment
        // count. Add an input to that pass and it belongs here, or the gather
        // is skipped on a frame that input alone moved.
        //
        // The viewport is NOT dead although dropping it survived the gates.
        // A height change is shadowed: the centre's y below is measured from
        // the viewport's top. A WIDTH-only change is not: the buffer's region
        // is clipped to the viewport plus the bilinear footprint
        // (GetBufferRegion), so widening it under a quad that crossed the old
        // right edge needs texels the held buffer never drew. No scripted or
        // random case widens the viewport under a rect that straddles that
        // edge, which is why the mutation lives; the entry stays.
        const float scale = GetClampedResolutionScale(config);
        PassKey &key = mKeyScratch.gather;
        key.Clear();
        key.Add(mEmission.produced.stamp);
        key.Add(mLoopSamplesBlock.GetVersion());
        key.Add(GetClampedNumSamples(config));
        key.Add(scale);
        key.Add(glm::vec2(config.geometry.width * scale, config.geometry.height * scale));
        key.Add(GeometryUtils::GetEffectiveCornerRadius(config.geometry) * scale);
        key.Add(config.neon.segmentBoosts.empty() ? 1 : 2);
        key.Add(glm::ivec2(viewportWidth, viewportHeight));
        key.Add(glm::vec2(config.geometry.position.x + config.geometry.width * 0.5f,
                          static_cast<float>(viewportHeight) - config.geometry.position.y -
                              config.geometry.height * 0.5f));
        return key;
    }

    void NeonInstance::uploadShapeUniforms(NeonUniforms::Shape &shape, const glm::mat4 &mvp, float scale,
                                           const InstanceConfig &config)
    {
        // Every pixel-valued uniform here and in uploadNeonUniforms is
        // multiplied by `scale` - the reduced passes' scale, or 1.0 for the
        // edge ring, which shades at full resolution. The shader converts
        // neon-tuning.h's own full-res px constants with uResolutionScale to
        // land in the same space.
        shape.mvp.Set(mvp);
        shape.rectSize.Set(glm::vec2(config.geometry.width * scale,
                                     config.geometry.height * scale));
        shape.cornerRadius.Set(GeometryUtils::GetEffectiveCornerRadius(config.geometry) * scale);
    }

    NeonShadeUniforms NeonInstance::makeShadeUniforms(const glm::mat4 &mvp, float scale, float huePhase,
                                                      const ShadeLimits &limits, bool blitOwnsCut,
                                                      const InstanceConfig &config) const
    {
        // Every pixel-valued uniform here is multiplied by `scale` - the
        // reduced passes' scale, or 1.0 for the edge ring, which shades at full
        // resolution. The shader converts neon-tuning.h's own full-res px
        // constants with uResolutionScale to land in the same space.
        NeonShadeUniforms u;
        u.mvp = mvp;
        u.rectSize = glm::vec2(config.geometry.width * scale, config.geometry.height * scale);
        u.cornerRadius = GeometryUtils::GetEffectiveCornerRadius(config.geometry) * scale;
        u.resolutionScale = scale;
        u.blitOwnsCut = blitOwnsCut ? 1 : 0;
        u.lineWidth = config.neon.lineWidth * scale;
        u.filamentFalloff = config.neon.filamentFalloff;
        u.intensity = config.neon.intensity;
        u.huePhase = huePhase;
        u.glowRadius = config.neon.glowRadius * scale;
        u.bloomStrength = config.neon.bloomStrength;
        const EdgeMaskValues edge = GetEdgeMaskValues(scale, config);
        u.glowSide = edge.glowSide;
        u.glowSideSoftness = edge.glowSideSoftness;
        u.insideCutoff = edge.insideCutoff;
        u.insideCutoffSoftness = edge.insideCutoffSoftness;
        u.outsideCutoff = edge.outsideCutoff;
        u.outsideCutoffSoftness = edge.outsideCutoffSoftness;
        u.winding = static_cast<int>(config.geometry.winding);
        // NeonBypass::PERIMETER_UNREAD / GLOW_COVER_UNREAD: the shader walks the
        // pieces / reads the table as it would for any partly lit ring. The
        // table is baked and bound for the second one (see IsGlowCoverUnread's
        // callers, which take the same bit).
        u.perimeterUnread = (!bypasses(NeonBypass::PERIMETER_UNREAD) &&
                             IsPerimeterUnread(config.neon.segmentBoosts, config, mGradientLUT.IsOpaque()))
                                ? 1
                                : 0;
        u.uniformCover = glowCoverUnread(config) ? 1 : 0;
        // The layout and split the table was baked with, never the config's
        // own: see GlowCoverLayout.
        u.glowCoverLayout = mGlowCover.layout.AsUniform();
        u.glowCoverSplit = mGlowCover.split;
        u.quadMargin = limits.quadMargin;
        u.cornerSkip = limits.cornerSkip;
        return u;
    }

    void NeonInstance::uploadGatherRect(UniformBuffer &rectBlock, float scale, const InstanceConfig &config)
    {
        // The gather reads the rect's size and corner radius, in the same
        // scaled space as every other pass (see makeShadeUniforms).
        NeonShadeUniforms u;
        u.rectSize = glm::vec2(config.geometry.width * scale, config.geometry.height * scale);
        u.cornerRadius = GeometryUtils::GetEffectiveCornerRadius(config.geometry) * scale;
        const NeonRectBlockData block = PackNeonRect(u);
        rectBlock.SetData(&block, sizeof(block));
        rectBlock.BindBase(RECT_BLOCK_BINDING);
    }

    void NeonInstance::uploadNeonUniforms(NeonUniforms::Shade &u, UniformBuffer &rectBlock, const glm::mat4 &mvp,
                                          float scale, float huePhase, const ShadeLimits &limits, bool blitOwnsCut,
                                          const InstanceConfig &config)
    {
        const NeonShadeUniforms v = makeShadeUniforms(mvp, scale, huePhase, limits, blitOwnsCut, config);
        u.mvp.Set(v.mvp);
        u.resolutionScale.Set(v.resolutionScale);
        u.blitOwnsCut.Set(v.blitOwnsCut);
        // Every other value is the rect's: one block, one upload, skipped when
        // its bytes are the ones already there. The field bake's cut handles
        // used to be null on a compiler that drops dead code; a block member
        // read by nothing costs nothing, so there is nothing to guard.
        const NeonRectBlockData block = PackNeonRect(v);
        rectBlock.SetData(&block, sizeof(block));
        rectBlock.BindBase(RECT_BLOCK_BINDING);

        // The three LUT atlases are no longer read by the gather (the emission
        // pre-pass consumes them instead), but the pointwise path still samples
        // them for the colour-stop alpha - see the alpha reads in neon.frag.
        mGradientLUT.Bind(0);
        u.gradientLUT.Set(0);
        mSegmentLUT.Bind(1);
        u.segmentLUT.Set(1);
        mArcLUT.Bind(2);
        u.arcLUT.Set(2);
        // The glow coverage table from pass 0b, on its own unit - 3 and 4 are
        // the emission table or the gather buffer, depending on the path.
        //
        // On a ring lit uniformly it may never have been allocated, and the
        // shader's uniformCover branch then never reads it - IsGlowCoverUnread,
        // which skips the allocation, is the stricter of the two tests. The
        // unit still gets a COMPLETE texture rather than 0: Apple's driver logs
        // a sampler bound to an unloadable texture at draw time whether or not
        // it is read, and the direct path drew without that line before the
        // table became lazy. The gradient ring stands in - already bound on
        // unit 0 for this same program, so baked, and never a render target,
        // so no feedback loop with any pass. Never sampled through this unit.
        if (mGlowCover.buffer.IsValid())
        {
            mGlowCover.buffer.BindTexture(5);
        }
        else
        {
            mGradientLUT.Bind(5);
        }
        u.glowCover.Set(5);
    }

    const PassKey &NeonInstance::makeShadeKey(const glm::mat4 &mvp, float scale, float huePhase, const ReducedLayout &layout,
                                       const glm::ivec4 &window, const UVMap &gatherUV, const glm::ivec2 &viewport,
                                       const InstanceConfig &config) const
    {
        // Everything renderShadePass uploads, binds and writes. Add an input to
        // that pass and it belongs here (a uniform, through NeonShadeUniforms),
        // or pass 1b is skipped on a frame that input alone moved.
        //
        // SHADOWING - several inputs below are covered by another one, which
        // is why a mutation that drops any ONE of them survives the gates.
        // Keep them: they are the safety margin, and dropping two that cover
        // each other together is caught only by a case that moves exactly one
        // (dropping the whole uniform list AND the mesh stamp together was
        // killed). The pairs:
        //  - the uniforms vs the mesh stamp: bloom, line width, filament
        //    falloff, intensity, glow radius, winding, glow side and the
        //    cutoffs all rebuild the glow quad (geometryDirty), which bumps
        //    mGlowMesh.stamp; the stamp covers them and the uniforms cover
        //    the ones that do not (hue phase, mvp, the gather's UV).
        //  - the three LUT and two block versions vs the emission table: a
        //    change to any of them makes isEmissionTableStale true, which the
        //    reuse test (RenderOffscreen) refuses before this key is asked.
        //  - the gather stamp and gather UV vs the gather's own prediction in
        //    that reuse test (the gather must hold) - the stamp names what was
        //    drawn, the prediction what is about to be.
        //  - the coverage table's stamp vs glowCoverStale, likewise.
        //  - mScaled's id and version vs the gather buffer's IsValid: a release
        //    ends both.
        //  - glow side softness and the outside cutoff's softness are dead for
        //    pass 1b (the blit owns the cut), so they move nothing alone.
        PassKey &key = mKeyScratch.shade;
        key.Clear();
        makeShadeUniforms(mvp, scale, huePhase, mGlowLimits, true, config).AppendTo(key);
        key.Add(gatherUV.scale);
        key.Add(gatherUV.offset);
        // The textures and blocks it reads, by version: a LUT re-baked by a
        // cross-fade moves no config field.
        key.Add(mGradientLUT.GetVersion());
        key.Add(mSegmentLUT.GetVersion());
        key.Add(mArcLUT.GetVersion());
        key.Add(mLightBlocks.segment.GetVersion());
        key.Add(mLightBlocks.arc.GetVersion());
        key.Add(mLoopSamplesBlock.GetVersion());
        key.Add(mGlowCover.produced.stamp);
        key.Add(mGather.produced.stamp);
        // The quad it draws (the hole, the margin, the bounds all go through
        // setupGeometry's upload) and the window of the buffer it writes.
        key.Add(mGlowMesh.stamp);
        key.Add(window);
        key.Add(layout.origin);
        key.Add(layout.texels);
        key.Add(layout.grid);
        key.Add(viewport);
        // The buffer it writes: a release (the layer switched off) holds
        // nothing, which no config comparison would see.
        key.Add(mScaled->GetId());
        key.Add(mScaled->GetVersion());
        key.Add(mLinearWanted ? 1 : 0); // uLinearOut: linear emission, not tone-mapped
        return key;
    }

    void NeonInstance::appendFieldInputs(PassKey &key, const InstanceConfig &config) const
    {
        // The rule: a field key holds EVERYTHING the bake reads except the hue
        // phase and the intensity, or says here where another input shadows it.
        // The bake (neon-field-bake.frag) reads:
        //  - the shade uniforms: in the callers, through makeShadeUniforms;
        //  - uSegmentLUT, uArcLUT and the two light blocks: by version, below
        //    (the gradient ring's version is LazyBake::Decide's own);
        //  - the glow coverage table: a function of the arcs, segments, shape,
        //    winding and glow radius, all of which are the blocks and uniforms
        //    above, so its re-bakes move nothing the key lacks. Its layout and
        //    split are zeroed by the callers (a re-layout re-bakes the same
        //    function);
        //  - the gather buffer's coverage channels (the hues are the bake's
        //    constants), which are a function of the sample walk: the count
        //    and the sample block, below, plus the shape and centre (uniforms
        //    and the position), the arc / segment tables above and the
        //    emission table, whose own inputs are those tables, the blocks, the
        //    gradient ring and the count - the table's PRODUCED STAMP is not
        //    usable, since it moves on every hue frame, which is exactly the
        //    frame the field exists to serve - and the segment attachment's
        //    presence.
        key.Add(config.geometry.position);
        key.Add(GetClampedNumSamples(config));
        key.Add(mLoopSamplesBlock.GetVersion());
        key.Add(config.neon.segmentBoosts.empty() ? 1 : 2);
        key.Add(mSegmentLUT.GetVersion());
        key.Add(mArcLUT.GetVersion());
        key.Add(mLightBlocks.segment.GetVersion());
        key.Add(mLightBlocks.arc.GetVersion());
    }

    const PassKey &NeonInstance::makeFieldKey(float scale, const InstanceConfig &config) const
    {
        // Pass 1f's own uniforms with everything the field is NOT a function of
        // zeroed. The hue phase (the field is hue-invariant) and the intensity
        // (served as a gain, I56). And what the intensity moves: the glow
        // quad's margin and the corner skip are bounds on how far the glow
        // reaches, which grows and shrinks with it, and so does the region the
        // field is baked over - a field baked at I0 serves every lower
        // intensity, whose quad lies inside its own (LazyBake::Decide bakes
        // again when the intensity climbs past I0). Everything those bounds
        // are computed FROM is a uniform or a light block, so a change to them
        // moves the key through its source. The mesh stamp is not usable for
        // the same reason (it moves with the intensity). The projection is the
        // rect's position instead, since it places the field's texel grid.
        NeonShadeUniforms u = makeShadeUniforms(glm::mat4(1.0f), scale, 0.0f, ShadeLimits{}, true, config);
        u.intensity = 0.0f;
        u.glowCoverLayout = glm::vec4(0.0f);
        u.glowCoverSplit = glm::vec2(0.0f);
        PassKey &key = mKeyScratch.field;
        key.Clear();
        u.AppendTo(key);
        appendFieldInputs(key, config);
        return key;
    }

    const PassKey &NeonInstance::makeRingFieldKey(const RingFieldLayout &layout, const InstanceConfig &config) const
    {
        // As makeFieldKey, at full resolution: the ring's margin and corner
        // skip are bounds that move with the intensity, so they are left out,
        // and what they are computed from stays in.
        NeonShadeUniforms u = makeShadeUniforms(glm::mat4(1.0f), 1.0f, 0.0f, ShadeLimits{}, false, config);
        u.intensity = 0.0f;
        u.glowCoverLayout = glm::vec4(0.0f);
        u.glowCoverSplit = glm::vec2(0.0f);
        PassKey &key = mKeyScratch.ringField;
        key.Clear();
        u.AppendTo(key);
        appendFieldInputs(key, config);
        key.Add(layout.origin);
        key.Add(layout.size);
        key.Add(layout.hole);
        key.Add(layout.rows);
        key.Add(layout.atlas);
        return key;
    }

    bool NeonInstance::glowCoverUnread(const InstanceConfig &config) const
    {
        return !bypasses(NeonBypass::GLOW_COVER_UNREAD) && IsGlowCoverUnread(config.neon.segmentBoosts, config);
    }

    void NeonInstance::bindGatherInputs(NeonUniforms::Gather &u, const InstanceConfig &config)
    {
        // Loop sample positions come from the LoopSamplesBlock UBO (see
        // neon-gather.frag) - raw float32 vec4[N], .xy holds the perimeter point in
        // the same scaled space as the transform.
        mLoopSamplesBlock.BindBase(LOOP_SAMPLES_BLOCK_BINDING);
        u.numSamples.Set(GetClampedNumSamples(config));
        // Emission table from pass 0 on unit 3; the gather texelFetches both
        // of its rows per sample.
        mAtlas.buffer.BindTexture(3);
        u.emission.Set(3);
        u.emissionRow.Set(EMISSION_ROWS_PER_RECT * mIndex);
    }

    void NeonInstance::bindGatherBuffer(NeonUniforms::GatherRead &u, const UVMap &gatherUV)
    {
        // Attachment 1 exists only with segments. Without them the shader's
        // uSegmentCount branch never reads uGatherSeg, but the unit still gets
        // a COMPLETE texture - attachment 0 again - rather than texture 0:
        // Apple's driver logs a sampler bound to an unloadable texture at draw
        // time whether or not it is read (the I33 stand-in, for unit 5, has
        // the same reason). Attachment 0 is this same frame's input, never a
        // target of the pass that reads it, so there is no feedback loop.
        mGather.buffer.BindTexture(3, 0);
        u.gather.Set(3);
        mGather.buffer.BindTexture(4, mGather.buffer.GetAttachmentCount() > 1 ? 1 : 0);
        u.gatherSeg.Set(4);
        u.uvScale.Set(gatherUV.scale);
        u.uvOffset.Set(gatherUV.offset);
    }

    void NeonInstance::BeginEmissionStage(GLState &state, NeonPrograms &programs, NeonDetail::EmissionAtlas &atlas)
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

    void NeonInstance::DrawEmissionSlice()
    {
        const InstanceConfig &config = mCurrentConfig;
        // Marked before the draw, not after: the texels may change from here on,
        // and a failure partway must not leave the old stamp on new texels.
        mEmission.produced.MarkDrawn();

        // This rect's two rows: the viewport clips the quad to them, so the
        // fragments' gl_FragCoord.y runs from the slice's first row (uSliceRow
        // subtracts it) and no other rect's texels are touched.
        const int firstRow = EMISSION_ROWS_PER_RECT * mIndex;
        glViewport(0, firstRow, NEON_MAX_LOOP_SAMPLES, EMISSION_ROWS_PER_RECT);
        // The light blocks' binding points are the context's, and another
        // rect's draw (or its PrepareOffscreen) may have repointed them.
        bindLightBlocks();

        mPrograms.emissionUniforms.huePhase.Set(mPlan.huePhase);
        // The SAME count the gather is given - texel i here has to be
        // sample i there, or every fragment reads emission belonging to a
        // different perimeter position. Both go through GetClampedNumSamples
        // for exactly that reason.
        mPrograms.emissionUniforms.numSamples.Set(GetClampedNumSamples(config));
        mPrograms.emissionUniforms.sliceRow.Set(firstRow);
        mGradientLUT.Bind(0);
        mPrograms.emissionUniforms.gradientLUT.Set(0);
        mSegmentLUT.Bind(1);
        mPrograms.emissionUniforms.segmentLUT.Set(1);
        mArcLUT.Bind(2);
        mPrograms.emissionUniforms.arcLUT.Set(2);
        mPrograms.fullscreenVertexArray.DrawArrays(GL_TRIANGLES, 6);

        // What the slice now holds. Recorded by the only writer of it, so the
        // staleness test upstream can never describe a bake that did not run.
        mEmission.cache.Commit(makeEmissionKey(mPlan.huePhase, config), true);
    }

    void NeonInstance::EndEmissionStage(const FrameContext &ctx, NeonPrograms &programs)
    {
        programs.emission.Unuse();
        // Hand the framebuffer and viewport back from the context: NOT
        // necessarily the window's framebuffer (an offscreen frame capture or
        // a host's own target is a real FBO), and the gather that follows
        // has no bind of its own.
        RestoreTarget(ctx);
    }

    bool NeonInstance::AllocateEmissionAtlas(NeonDetail::EmissionAtlas &atlas)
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

    void NeonInstance::renderGlowCoverPass(const FrameContext &ctx, const InstanceConfig &config)
    {
        // Hand back the framebuffer and viewport from @p ctx, and keep a
        // host scissor off the table's texels - both for the reasons
        // DrawEmissionSlice gives. Each group below applies its own colour
        // mask, so the host's is neither read nor put back.
        mGL->Apply(PipelineState::Opaque());

        // Every length as a fraction of the full-res perimeter, which is what
        // lets the reduced-scale shading and the full-res ring share the
        // table: their px lengths all scale together. The widths are
        // neon.frag's kh and bw at scale 1, the straights its 2 * straight.
        const float perimeter = std::max(GetPerimeter(config), 1e-3f);
        const float glowRadius = config.neon.glowRadius;
        const float haloWidth = std::max(glowRadius, static_cast<float>(EMISSION_MIN_WIDTH));
        const float bloomWidth = std::max(glowRadius * static_cast<float>(BLOOM_REACH_TO_GLOW),
                                          static_cast<float>(EMISSION_MIN_WIDTH));
        const float radius = GetDrawnCornerRadius(config);
        const glm::vec2 straights(std::max(config.geometry.width - 2.0f * radius, 0.0f),
                                  std::max(config.geometry.height - 2.0f * radius, 0.0f));
        // The split, with the layout the buffer was allocated at; recorded
        // for the reads, which take both from the table.
        const GlowCoverLayout &layout = mGlowCover.layout;
        const glm::vec2 split = GetGlowCoverSplit(config, layout);
        mGlowCover.split = split;

        // Draws the pieces of @p pieces of a table laid out as @p tableLayout
        // and split as @p tableSplit, through the program whose uMVP is @p mvpUniform: the whole table in
        // one draw when all are dirty, else each band's straight and corner
        // as rectangles.
        auto drawPieces = [&](Uniform<glm::mat4> &mvpUniform, uint32_t pieces, const GlowCoverLayout &tableLayout,
                              const glm::vec2 &tableSplit)
        {
            if (pieces == GLOW_COVER_ALL_PIECES)
            {
                mvpUniform.Set(glm::mat4(1.0f));
                mPrograms.fullscreenVertexArray.DrawArrays(GL_TRIANGLES, 6);
                return;
            }
            // Only the dirty pieces, each band's straight and corner as one
            // rectangle where both are dirty. Bounded by GEOMETRY, not a
            // scissor: the bake keys every texel off gl_FragCoord, so the NDC
            // quad drawn through a matrix onto a texel-aligned rectangle writes
            // exactly that rectangle's texels and no others (its edges sit on
            // whole texels, and every centre is half a texel inside one), and
            // nothing of the host's scissor state is touched.
            const float width = static_cast<float>(tableLayout.width);
            const float height = static_cast<float>(GLOW_COVER_HEIGHT);
            for (int band = 0; band < 4; ++band)
            {
                const bool straight = (pieces & (1u << (2 * band))) != 0;
                const bool corner = (pieces & (1u << (2 * band + 1))) != 0;
                if (!straight && !corner)
                {
                    continue;
                }
                // The band's straight is the columns left of the split, its
                // corner the rest - glowCoverTexel's own test.
                const float inner = (band < 2) ? tableSplit.x : tableSplit.y;
                const float splitColumn = static_cast<float>(2 * tableLayout.overhang) + inner;
                const float x0 = straight ? 0.0f : splitColumn;
                const float x1 = corner ? width : splitColumn;
                const float y0 = static_cast<float>(band * GLOW_COVER_ROWS);
                const float y1 = y0 + static_cast<float>(GLOW_COVER_ROWS);
                const glm::mat4 rect =
                    glm::translate(glm::mat4(1.0f), glm::vec3((x0 + x1) / width - 1.0f, (y0 + y1) / height - 1.0f, 0.0f)) *
                    glm::scale(glm::mat4(1.0f), glm::vec3((x1 - x0) / width, (y1 - y0) / height, 1.0f));
                mvpUniform.Set(rect);
                mPrograms.fullscreenVertexArray.DrawArrays(GL_TRIANGLES, 6);
            }
        };

        // --- P0b: the main table. Binds the FBO and sets the viewport to the
        // table; no clear, the quads cover every texel they mean to write.
        mGlowCover.buffer.Bind();
        mPrograms.glowCover.Use();
        mPrograms.glowCoverUniforms.headFeather.Set(static_cast<float>(HEAD_FEATHER_PX) / perimeter);
        mPrograms.glowCoverUniforms.tailFeather.Set(static_cast<float>(TAIL_FEATHER_PX) / perimeter);
        mPrograms.glowCoverUniforms.haloWidth.Set(haloWidth / perimeter);
        mPrograms.glowCoverUniforms.bloomWidth.Set(bloomWidth / perimeter);
        mPrograms.glowCoverUniforms.straightSize.Set(straights / perimeter);
        mPrograms.glowCoverUniforms.radius.Set(radius / perimeter);
        mPrograms.glowCoverUniforms.winding.Set(static_cast<int>(config.geometry.winding));
        mPrograms.glowCoverUniforms.glowCoverSplit.Set(split);
        mPrograms.glowCoverUniforms.glowCoverLayout.Set(layout.AsUniform());
        mPrograms.glowCoverUniforms.bakeTarget.Set(0);

        // Per light type: a piece only the arcs dirtied integrates the arcs and
        // writes .r / .g alone, a piece only the segments dirtied .b / .a alone
        // - the channels left alone already hold what a full bake would write,
        // since each kind's depend on that kind and the geometry only. The
        // colour mask is the host's state, so it is put back. With a segment
        // table, the segments are not baked here at all: passes 0s and 0f
        // below write .b / .a.
        const uint32_t arcs = mGlowCover.dirtyArcPieces;
        const uint32_t segments = mGlowCover.dirtySegmentPieces;
        const bool viaSegmentTable = !mGlowCover.segDirect;
        // The table changes iff some piece is dirty: the direct groups cover
        // arcs | segments, the arcs-only group arcs, and the segment table and
        // its fill (P0s, P0f) run for non-zero segments alone. Marked before
        // the first draw; two zero masks draw nothing and must not move it.
        if ((arcs | segments) != 0)
        {
            mGlowCover.produced.MarkDrawn();
        }
        typedef struct Group
        {
            uint32_t pieces;
            bool arcs;
            bool segments;
        } Group;
        const Group direct[] = {{arcs & segments, true, true},
                                {arcs & ~segments, true, false},
                                {segments & ~arcs, false, true}};
        const Group arcsOnly[] = {{arcs, true, false}};
        const Group *groups = viaSegmentTable ? arcsOnly : direct;
        const size_t groupCount = viaSegmentTable ? std::size(arcsOnly) : std::size(direct);
        for (size_t g = 0; g < groupCount; ++g)
        {
            const Group &group = groups[g];
            if (group.pieces == 0)
            {
                continue;
            }
            mPrograms.glowCoverUniforms.bakeArcs.Set(group.arcs ? 1 : 0);
            mPrograms.glowCoverUniforms.bakeSegments.Set(group.segments ? 1 : 0);
            mGL->Apply(PipelineState::Opaque().WithMask(group.arcs, group.arcs, group.segments, group.segments));
            drawPieces(mPrograms.glowCoverUniforms.mvp, group.pieces, layout, split);
        }

        if (viaSegmentTable && segments != 0)
        {
            // --- P0s: the dirty segment pieces into the segment table, at its
            // own layout and split - the same program and integrals, the
            // segments' two channels on .r / .g (uBakeTarget 1).
            const GlowCoverLayout &segLayout = mGlowCover.segLayout;
            const glm::vec2 segSplit = GetGlowCoverSplit(config, segLayout);
            mGlowCover.segSplit = segSplit;
            mGlowCover.segBuffer.Bind();
            mPrograms.glowCoverUniforms.glowCoverSplit.Set(segSplit);
            mPrograms.glowCoverUniforms.glowCoverLayout.Set(segLayout.AsUniform());
            mPrograms.glowCoverUniforms.bakeTarget.Set(1);
            mPrograms.glowCoverUniforms.bakeArcs.Set(0);
            mPrograms.glowCoverUniforms.bakeSegments.Set(1);
            mGL->Apply(PipelineState::Opaque());
            drawPieces(mPrograms.glowCoverUniforms.mvp, segments, segLayout, segSplit);
            mPrograms.glowCover.Unuse();

            // --- P0f: the same pieces of the main table, .b / .a only, copied
            // from the segment table through both layouts.
            mGlowCover.buffer.Bind();
            mPrograms.glowCoverFill.Use();
            mGlowCover.segBuffer.BindTexture(0);
            mPrograms.glowCoverFillUniforms.segCover.Set(0);
            mPrograms.glowCoverFillUniforms.glowCoverLayout.Set(layout.AsUniform());
            mPrograms.glowCoverFillUniforms.glowCoverSplit.Set(split);
            mPrograms.glowCoverFillUniforms.segCoverLayout.Set(segLayout.AsUniform());
            mPrograms.glowCoverFillUniforms.segCoverSplit.Set(segSplit);
            mPrograms.glowCoverFillUniforms.haloWidth.Set(haloWidth / perimeter);
            mPrograms.glowCoverFillUniforms.straightSize.Set(straights / perimeter);
            mPrograms.glowCoverFillUniforms.radius.Set(radius / perimeter);
            mGL->Apply(PipelineState::Opaque().WithMask(false, false, true, true));
            drawPieces(mPrograms.glowCoverFillUniforms.mvp, segments, layout, split);
            mPrograms.glowCoverFill.Unuse();
        }
        else
        {
            mPrograms.glowCover.Unuse();
        }

        // Stays although RenderOffscreen restores after its passes: a pass
        // that returns early on a failure never reaches that one.
        RestoreTarget(ctx);
        mGlowCover.dirtyArcPieces = 0;
        mGlowCover.dirtySegmentPieces = 0;
    }

    bool NeonInstance::renderGatherPass(const glm::mat4 &mvp, const glm::ivec2 &texels, float scale,
                                        const InstanceConfig &config)
    {
        // A reduced-size target, so the host's scissor is in the wrong
        // coordinates here - see renderShadePass.
        mGL->Apply(PipelineState::Opaque());

        // Attachment 0 holds the hue and the arc coverage, attachment 1 the
        // segments' - only when there ARE segments, keyed on the count so an
        // animation that moves segments never reallocates.
        //
        // In the best format the driver gives (GATHER_FORMATS), resumed from
        // mGather.format: the buffer is released whenever the glow has nothing
        // to draw (OnConfigChanged), so its own attachment cannot record how
        // far down the list a driver forced it.
        const int attachments = mCurrentConfig.neon.segmentBoosts.empty() ? 1 : 2;
        // Marked before the resize and the clear: either may replace the texels,
        // and a failed pass must not keep a stamp that names the old image.
        mGather.produced.MarkDrawn();
        if (!ResizeInBestFormat(mGather.buffer, GATHER_FORMATS, std::size(GATHER_FORMATS), mGather.format, texels.x,
                                texels.y, GL_LINEAR, attachments, "gather",
                                "Below resolutionScale 1.0 the glow reads up to ~2/255 further from 1.0."))
        {
            return false;
        }
        mGather.buffer.Bind();
        mGather.buffer.ClearBuffer();

        // The SAME transform as pass 1 - its scaled space, its samples -
        // drawn onto a smaller buffer: the ortho maps the scaled viewport onto
        // whatever viewport is bound, so only the texel grid changes, and vPos
        // at a gather texel centre is the scaled rect-local position that
        // texel stands for.
        //
        // The shape uniforms only, not uploadNeonUniforms: everything else is
        // shading, which neon-gather.frag does not have: the gather's handles
        // (NeonUniforms::Gather) hold only what its source declares.
        mPrograms.gather.Use();
        mPrograms.gatherUniforms.mvp.Set(mvp);
        uploadGatherRect(mRectBlocks.gather, scale, config);
        bindGatherInputs(mPrograms.gatherUniforms, config);
        mGatherMesh.Draw();
        mPrograms.gather.Unuse();
        return true;
    }

    bool NeonInstance::renderFieldPass(const glm::mat4 &mvp, const glm::ivec2 &texels, const UVMap &gatherUV,
                                       float scale, float huePhase, const InstanceConfig &config)
    {
        // An offscreen target: the host's scissor is in the wrong coordinates
        // here - see renderShadePass.
        mGL->Apply(PipelineState::Opaque());

        // Half float: Fa, and Fs beside it with segments (GetFieldFormat). No
        // 8-bit fallback: Fa runs well past 1 and the tone map is steep near 0,
        // so 8 bits would move whole levels - a driver that cannot render to
        // half float shades directly instead. NEAREST: the composite reads one
        // texel per fragment, its own.
        const FieldFormat format = GetFieldFormat(mCurrentConfig.neon.segmentBoosts);
        mGlowField.produced.MarkDrawn(); // Before the resize and the clear; see renderGatherPass.
        if (!mGlowField.buffer.Resize(texels.x, texels.y, format.internalFormat, format.format, GL_HALF_FLOAT,
                                      GL_NEAREST))
        {
            LOG_E("%s: no half-float target for the hue-invariant field - the glow is shaded directly.", mLabel.c_str());
            return false;
        }
        // Cleared to 0: a texel the quad does not reach composites to nothing.
        // The bake culls nothing (V35) - pass 1c makes every cull, from pass
        // 1b's own vPos.
        mGlowField.buffer.Bind();
        mGlowField.buffer.ClearBuffer();

        // Every uniform pass 1b takes, from the same upload, so the bake shades
        // exactly what that pass would, with the hue at 1.
        mPrograms.fieldBake.Use();
        uploadNeonUniforms(mPrograms.fieldBakeUniforms, mRectBlocks.glow, mvp, scale, huePhase, mGlowLimits, true,
                           config);
        bindGatherBuffer(mPrograms.fieldBakeUniforms.gather, gatherUV);
        mGlowMesh.Draw();
        mPrograms.fieldBake.Unuse();
        return true;
    }

    bool NeonInstance::renderShadePass(const glm::mat4 &mvp, const ReducedLayout &layout, const glm::ivec4 &window,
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
        mGL->Apply(PipelineState::Opaque());
        if (bypasses(NeonBypass::CLEAR))
        {
            mScaled->ForgetContents();
        }
        if (!mScaled->BeginWrite(*mGL, layout.texels, window, layout.origin, layout.grid))
        {
            return false;
        }

        // Pass 1b's own program object - the ring's is the same source, but
        // draws the caller's framebuffer blended (see ensureGlowPrograms).
        // The blit applies the cut and the cutoffs to what this writes.
        mPrograms.shade.Use();
        uploadNeonUniforms(mPrograms.shadeUniforms, mRectBlocks.glow, mvp, scale, huePhase, mGlowLimits, true, config);
        // After BeginWrite, which decides the buffer's format: an 8-bit
        // fallback cannot hold linear light.
        mPrograms.shadeUniforms.linearOut.Set(mLinearWanted && mScaled->HoldsSubLevels() ? 1 : 0);
        bindGatherBuffer(mPrograms.shadeUniforms.gather, gatherUV);

        // Tight glow quad - opaque's far region is covered by the fill pass,
        // so the shading never runs fullscreen.
        mGlowMesh.Draw();
        mPrograms.shade.Unuse();
        return true;
    }

    bool NeonInstance::renderFieldCompositePass(const glm::mat4 &mvp, const ReducedLayout &layout,
                                                const glm::ivec4 &window, const UVMap &gatherUV, float gain,
                                                float scale, const InstanceConfig &config)
    {
        // Pass 1b's target, set up as renderShadePass sets it up - the host's
        // scissor lifted, the reduced buffer sized, bound and cleared - for
        // the same reasons, given there.
        mGL->Apply(PipelineState::Opaque());
        if (bypasses(NeonBypass::CLEAR))
        {
            mScaled->ForgetContents();
        }
        if (!mScaled->BeginWrite(*mGL, layout.texels, window, layout.origin, layout.grid))
        {
            return false;
        }

        // The glow quad the shading draws, through its transform: the same
        // fragments, each reading its own field texel.
        mPrograms.fieldComposite.Use();
        NeonUniforms::FieldComposite &composite = mPrograms.fieldCompositeUniforms;
        composite.shape.mvp.Set(mvp);
        mGlowField.buffer.BindTexture(6);
        composite.field.Set(6);
        composite.fieldOrigin.Set(mGlowField.origin);
        composite.fieldGain.Set(gain);
        composite.fieldTexelScale.Set(mGlowField.texelScale);
        composite.fieldSegments.Set(mCurrentConfig.neon.segmentBoosts.empty() ? 0 : 1);
        composite.linearOut.Set(mLinearWanted && mScaled->HoldsSubLevels() ? 1 : 0);
        // Pass 1b's discards, which the composite repeats so the shared
        // buffer ends where pass 1b's does (I76) - the only ones, since the
        // bake makes none (V35).
        uploadShapeUniforms(composite.shape, mvp, scale, config);
        composite.resolutionScale.Set(scale);
        UploadEdgeMaskUniforms(composite.edge, scale, config);
        bindGatherBuffer(composite.gather, gatherUV);
        mGlowMesh.Draw();
        mPrograms.fieldComposite.Unuse();
        return true;
    }

    bool NeonInstance::renderRingFieldPass(const UVMap &gatherUV, float huePhase, const InstanceConfig &config)
    {
        // An offscreen target: the host's scissor is in the wrong coordinates
        // here - see renderShadePass.
        mGL->Apply(PipelineState::Opaque());

        // Half float, one channel or two, NEAREST - as the shading's field,
        // for its reasons (renderFieldPass).
        const RingFieldLayout &layout = mRingField.layout;
        const FieldFormat format = GetFieldFormat(mCurrentConfig.neon.segmentBoosts);
        mRingField.produced.MarkDrawn(); // Before the resize and the clear; see renderGatherPass.
        if (!mRingField.buffer.Resize(layout.atlas.x, layout.atlas.y, format.internalFormat, format.format,
                                      GL_HALF_FLOAT, GL_NEAREST))
        {
            LOG_E("%s: no half-float target for the edge ring's field - the ring is shaded directly.", mLabel.c_str());
            return false;
        }
        // Cleared to 0 for the atlas texels no strip covers, which are never
        // read: the bake culls nothing (V35), so it writes every strip texel,
        // and pass 2r's masks make the ring's culls.
        mRingField.buffer.Bind();
        mRingField.buffer.ClearBuffer();

        // Every uniform the ring takes (renderRingPass), so the bake shades
        // exactly what pass 2c would - with the hue at 1. Only the transform
        // changes per strip.
        mPrograms.fieldBake.Use();
        uploadNeonUniforms(mPrograms.fieldBakeUniforms, mRectBlocks.ring, glm::mat4(1.0f), 1.0f, huePhase,
                           mRingLimits, false, config);
        bindGatherBuffer(mPrograms.fieldBakeUniforms.gather, gatherUV);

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
        mRingField.box.Upload(boxVerts, sizeof(boxVerts) / sizeof(float));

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
            mPrograms.fieldBakeUniforms.mvp.Set(
                glm::ortho(0.0f, static_cast<float>(width), 0.0f, static_cast<float>(height), -1.0f, 1.0f) *
                toStrip);
            mRingField.box.Draw();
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
        mPrograms.fieldBake.Unuse();
        return true;
    }

    void NeonInstance::renderFillPass(const FrameContext &ctx, const InstanceConfig &config)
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
        // ...except that the two of those whose coverage is 1 everywhere never
        // reach the shader at all - see @ref FillsWholeViewport and the clear
        // below.
        //
        // Everything here is FULL-RES and unscaled, unlike every other pass:
        // this one always draws on the caller's framebuffer. Rounded corners
        // anti-alias analytically via fwidth(d), so drawing the silhouette at
        // a reduced scale and letting the blit stretch it would trade its one
        // real advantage - a clean edge at any radius - for nothing.
        //
        // The centre is derived here rather than taken from Render's scaled
        // transform for the same reason. Viewport y runs down in Config but up
        // in gl_FragCoord, hence the mirror about the viewport height.
        const float halfRectW = config.geometry.width * 0.5f;
        const float halfRectH = config.geometry.height * 0.5f;
        const glm::vec2 centerFull(config.geometry.position.x + halfRectW,
                                   static_cast<float>(viewportHeight) - config.geometry.position.y - halfRectH);

        // A shaped mode reaching the shader below draws the band ring built by
        // @ref setupFillGeometry, which is in full-res rect-local pixels and so
        // needs a full-res transform to place it. A coverage-1 mode that could
        // not take the clear draws the identity-MVP fullscreen quad instead,
        // which is what `ring` selects between - no ring was built for it. The
        // SDF is unaffected either way: it reads gl_FragCoord, not the vertex
        // position, so the transform decides only WHICH fragments are shaded,
        // never what they shade to.
        // A fill whose coverage is 1 at every pixel is a flat overwrite, so it
        // does not need a shader at all. Premultiplied-over with coverage 1
        // leaves exactly uOpaqueColor.rgb and alpha 1, which is what glClear
        // writes - and a clear costs no fragments, no blending and no vertex
        // work. Measured here at 3840x2160 it takes ~0.4 ms off the pass, the
        // one case @ref setupFillGeometry's ring cannot help with because the
        // coverage really is the whole screen.
        //
        // The test is @ref FillsWholeViewport, not `mode == ALL`: BOTH with
        // both cutoffs disabled produces identical output, and that is the
        // DEFAULT cutoff state, so it was the common way into this cost rather
        // than a corner case. @ref setupFillGeometry asks the same function, so
        // a coverage-1 mode always arrives with an empty mFillMesh.
        //
        // Measured on that BOTH case with debug.opaqueOnly isolating the pass,
        // 3600x2126, min of 200 frames around glFinish: 1.18 ms before the
        // routing, 0.59 ms after, stable to +-0.07 ms across runs. The frame
        // is byte-identical either way - and byte-identical to ALL, which is
        // the whole argument for the routing.
        //
        // WHAT THIS DOES NOT BUY, because an earlier version of this comment
        // claimed it did: on a tile-based GPU a clear can mean "the previous
        // contents are dead, never load the tile from memory". That is a
        // property of an UNSCISSORED, full-attachment clear at the START of a
        // render pass, and this clear is neither. It runs mid-pass - the host
        // has already drawn its backdrop into this target and the neon is
        // still to come - so the load has happened either way; and it is
        // scissored by construction (see the box derivation below), which is
        // enough on its own to keep most tilers off the fast path. Expect the
        // saving here to be exactly what the numbers above measure - no
        // fragments, no blending, no vertex work - and nothing structural
        // beyond it. Still a clear win, just a smaller one than advertised.
        // Both measurements are desktop macOS, an immediate-mode renderer;
        // the tiler behaviour is reasoned, not measured on device.
        //
        if (FillsWholeViewport(config.neon))
        {
            // The state is applied whole first: the composite state has depth
            // and stencil tests off, so a clear and the quad it replaces clip
            // identically (the old guard against a host's tests is not
            // needed), and the colour mask is full.
            applyCompositeState();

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
            const PipelineState &hostClip = mGL->GetHostClipState();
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

            const PipelineState composite = mGL->OnCaller(PipelineState::PremultipliedOver());
            mGL->Apply(composite.WithScissor(clearX, clearY, clearW, clearH));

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
            mGL->Apply(composite);
            return;
        }

        const bool ring = (mFillMesh.count > 0);
        glm::mat4 fillMvp(1.0f);
        if (ring)
        {
            const glm::mat4 proj = glm::ortho(0.0f, static_cast<float>(viewportWidth),
                                              0.0f, static_cast<float>(viewportHeight), -1.0f, 1.0f);
            fillMvp = proj * glm::translate(glm::mat4(1.0f), glm::vec3(centerFull, 0.0f));
        }

        if (!mPrograms.EnsureFillProgram())
        {
            return;
        }
        mPrograms.fill.Use();
        NeonUniforms::Fill &fill = mPrograms.fillUniforms;
        fill.mvp.Set(fillMvp);
        fill.rectSize.Set(glm::vec2(config.geometry.width, config.geometry.height));
        fill.cornerRadius.Set(GeometryUtils::GetEffectiveCornerRadius(config.geometry));
        fill.rectCenter.Set(centerFull);
        fill.viewportOrigin.Set(glm::vec2(ctx.viewportOrigin));
        // The FILL's own cutoff pair, never the glow's - see
        // NeonRectConfig::opaqueInsideCutoff. Same size, sentinel and softness as
        // setupFillGeometry reads, so the ring bounds exactly what this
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
            mFillMesh.Draw();
        }
        else
        {
            mPrograms.fullscreenVertexArray.DrawArrays(GL_TRIANGLES, 6);
        }
        mPrograms.fill.Unuse();
    }

    void NeonInstance::renderBlitPass(const glm::mat4 &mvp, const glm::vec2 &centerFull, const UVMap &scaledUV,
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
        // that can be lit (setupRingGeometry). That is not a failure to fall
        // back from: drawing anything here would draw over the ring.
        if (mesh.count == 0)
        {
            return;
        }
        mPrograms.blit.Use();

        // FULL-RES geometry, under the full-res transform Render built for
        // this pass and the ring together - not Render's scaled one; the same
        // y mirror as @ref renderFillPass, the other always-full-res pass.
        // uGlowSideSoftness goes up UNSCALED for the same reason: this pass
        // measures in destination pixels, the gather measures in buffer ones.
        //
        // The area this pass covers is everything outside the edge ring that
        // can still be lit (setupRingGeometry) - mBlitMesh, in full-res
        // rect-local px. vPos is then rect-local px rather than NDC, and maps
        // onto the reduced buffer through @p scaledUV - the map of its region,
        // the whole viewport (GetViewportRegion), which RenderOffscreen derives
        // and leaves in mFrame.
        // The ring finds its gather texels the same way.
        NeonUniforms::Blit &blit = mPrograms.blitUniforms;
        blit.mvp.Set(mvp);
        blit.uvScale.Set(scaledUV.scale);
        blit.uvOffset.Set(scaledUV.offset);
        blit.rectSize.Set(glm::vec2(config.geometry.width, config.geometry.height));
        blit.cornerRadius.Set(GeometryUtils::GetEffectiveCornerRadius(config.geometry));
        blit.rectCenter.Set(centerFull);
        blit.viewportOrigin.Set(glm::vec2(viewportOrigin)); // dither and the cut read the window position
        blit.edge.glowSide.Set(static_cast<int>(config.neon.glowSide));
        blit.edge.glowSideSoftness.Set(config.neon.glowSideSoftness);
        // The four values renderShadePass gives neon.frag, without the scale. A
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
        mPrograms.blit.Unuse();
    }

    void NeonInstance::renderRingPass(const glm::mat4 &mvp, const UVMap &gatherUV, float huePhase,
                                      const glm::ivec2 &viewportOrigin, const InstanceConfig &config)
    {
        if (mRingMesh.count == 0)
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
        // rect's packLightBlocks. The LUTs are bound by the upload.
        bindLightBlocks();
        mPrograms.ring.Use();
        uploadNeonUniforms(mPrograms.ringUniforms, mRectBlocks.ring, mvp, 1.0f, huePhase, mRingLimits, false, config);
        // Only this draw writes the caller's target through neon.frag (pass 1b
        // is undithered, so it never reads the origin): set here, not in the
        // shared upload.
        mPrograms.ringUniforms.viewportOrigin.Set(glm::vec2(viewportOrigin));
        mPrograms.ringUniforms.linearOut.Set(0);

        // What the gather pass produced, in place of running the loop here -
        // the same buffer pass 1 shaded from, through the same region, here
        // mapped from full-res px.
        bindGatherBuffer(mPrograms.ringUniforms.gather, gatherUV);

        mRingMesh.Draw();
        mPrograms.ring.Unuse();
    }

    void NeonInstance::renderRingFieldCompositePass(const glm::mat4 &mvp, const UVMap &gatherUV, float gain,
                                                    const glm::ivec2 &viewportOrigin, const InstanceConfig &config)
    {
        // The ring the blit left its hole for, through the blit's matrix, each
        // fragment reading its own pixel's texel of the packed field - and,
        // like the ring's own shading at scale 1.0, the rect's shape and the
        // cut and cutoffs it multiplies in after the tone map.
        const RingFieldLayout &layout = mRingField.layout;
        mPrograms.ringFieldComposite.Use();
        NeonUniforms::RingFieldComposite &composite = mPrograms.ringFieldCompositeUniforms;
        uploadShapeUniforms(composite.shape, mvp, 1.0f, config);
        UploadEdgeMaskUniforms(composite.edge, 1.0f, config);
        composite.viewportOrigin.Set(glm::vec2(viewportOrigin));
        mRingField.buffer.BindTexture(7);
        composite.field.Set(7);
        composite.ringLo.Set(layout.origin);
        composite.ringHole.Set(glm::vec4(layout.hole));
        composite.ringRows.Set(glm::vec2(layout.rows));
        composite.fieldGain.Set(gain);
        composite.fieldSegments.Set(mCurrentConfig.neon.segmentBoosts.empty() ? 0 : 1);
        bindGatherBuffer(composite.gather, gatherUV);
        mRingMesh.Draw();
        mPrograms.ringFieldComposite.Unuse();
    }

}
