// NeonInstance's lifecycle: construction and GL object names, Initialize,
// context loss and the per-frame Update. The config side (OnConfigChanged,
// applyConfig) is in neon-instance-config.cpp, the frame's stages and Render in
// neon-instance-prepare.cpp.

#include "renderer/neon/neon-instance.h"
#include "renderer/neon/neon-inputs.h"
#include "renderer/neon/neon-batch-cells.h"
#include "renderer/neon/neon-formats.h"
#include "renderer/neon/neon-passes.h"
#include "renderer/neon/neon-rect-block.h"
#include "renderer/neon/neon-tuning.h"
#include "renderer/neon/mesh-upload.h"
#include "renderer/neon/neon-geometry.h"
#include "renderer/neon/neon-glow-cover-layout.h"
#include "animation/clock.h"
#include "buffer/format-tier-walk.h"
#include "util/geometry-utils.h"
#include "shaders.h"
#include "util/log-util.h"
#include "gl/gl-utils.h"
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

        using namespace NeonDetail;

        /// How long, in seconds of frame time, the glow coverage table may go
        /// unread before Update releases it. Long enough that an arc animation
        /// passing through a full ring once per loop keeps it; short enough
        /// that a ring which has settled uniform gives back its 0.5-1 MB.
        constexpr float GLOW_COVER_RELEASE_SECONDS = 5.0f;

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
    }

    // -------------------------------------------------------------------------
    // -------------------------------------------------------------------------

    NeonInstance::NeonInstance(NeonPrograms &programs, NeonDetail::EmissionAtlas &atlas, int index)
        : NeonRectState(programs, atlas, index,
                        (index == 0 ? std::string("NeonRenderer.Scaled")
                                    : "NeonRenderer.Scaled#" + std::to_string(index)).c_str(),
                        SCALED_CONSEQUENCE)
    {
        mLabel = index == 0 ? "NeonRenderer" : "NeonRenderer#" + std::to_string(index);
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

        NeonInputs::RebuildLoopSamples(*this, mCurrentConfig);
        NeonInputs::SetupGeometry(*this, mCurrentConfig);
        NeonInputs::SetupFillGeometry(*this, mCurrentConfig);
        // After SetupGeometry: the blit's outer frame reads the glow margin it
        // computes.
        NeonInputs::SetupRingGeometry(*this, mCurrentConfig);
        NeonInputs::BakeLUTs(*this, mCurrentConfig);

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
        NeonInputs::ShowGradientRing(*this, config);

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
}
