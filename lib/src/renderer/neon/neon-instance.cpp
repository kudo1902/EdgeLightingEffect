// NeonInstance's lifecycle: construction and GL object names, Initialize, context
// loss and the per-frame Update.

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
        /// unread before Update releases it: long enough that an arc animation
        /// passing through a full ring once per loop keeps it.
        constexpr float GLOW_COVER_RELEASE_SECONDS = 5.0f;

        /// What a refused half float costs (the list is
        /// ScaledTarget::DefaultFormats). Every pixel the blit draws comes from
        /// this buffer, and the output dither can only break up gradients that
        /// reach it unrounded: in RGBA8 the glow's slow tails are already plateaus
        /// of one level.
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
        // Released while the context is still current: a reader holding the buffer
        // finds it not ready, never dangling. The registry's slot is NeonRenderer's
        // to give back.
        mScaled->Release();
    }

    bool NeonInstance::Initialize()
    {
        // The emission program and its atlas are NeonRenderer's to build; every
        // other program is built the first time a frame needs it (NeonPrograms),
        // and so is the glow coverage table, which a uniformly lit ring never
        // reads.
        //
        // The vertex FORMAT of the two arrays rebuilt at runtime, declared once: a
        // VAO remembers it and the buffer it reads from, and neither ever changes.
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
        // describes objects that no longer exist. The GL wrappers forget their
        // names on their own; this is what only the instance knows.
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

        // Unallocated, so ensureGlowCoverBuffer allocates them with every piece
        // dirty, and the segment table's mode is decided afresh.
        mGlowCover.layout = GlowCoverLayout();
        mGlowCover.split = glm::vec2(0.0f);
        mGlowCover.segLayout = GlowCoverLayout();
        mGlowCover.segSplit = glm::vec2(0.0f);
        mGlowCover.segDirect = true;
        mGlowCover.fillUnavailable = false;
        mGlowCover.unreadSeconds = 0.0f;
        mGlowCover.dirtyArcPieces = GLOW_COVER_ALL_PIECES;
        mGlowCover.dirtySegmentPieces = GLOW_COVER_ALL_PIECES;

        // What the old context refused or fitted says nothing about the new one:
        // the format walks and the table's width start over.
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
        // Every frame, before anything can return: a rate that moves while the
        // layer is off still has to be integrated as it moved.
        mHuePhase.AdvanceCyclePhase(time, config.neon.hueRotationRate);

        // The fade is the config's overlay evaluated at the CLOCK's time. A frame
        // of it re-uploads the ring, which moves the version the emission table's
        // key names; a ring that did not move uploads nothing.
        mClockTime = time;
        NeonInputs::ShowGradientRing(*this, config);

        // Give the glow coverage table back once nothing has read it for
        // GLOW_COVER_RELEASE_SECONDS. Here and not in Render, which must not delete
        // a framebuffer (Framebuffer::Release).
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
