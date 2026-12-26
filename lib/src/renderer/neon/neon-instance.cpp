// NeonInstance's lifecycle, the lazy builders a frame builds its programs and
// buffers with on first use, and Render: the composites on the caller's
// framebuffer. OnConfigChanged is in neon-instance-config.cpp and the offscreen
// phase in neon-instance-prepare.cpp.

#include "renderer/neon/neon-instance.h"
#include "renderer/neon/neon-inputs.h"
#include "renderer/neon/neon-tuning.h"
#include "renderer/neon/neon-glow-cover-layout.h"
#include "animation/clock.h"
#include "renderer/neon/neon-formats.h"
#include "renderer/neon/neon-passes.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <array>
#include <iterator>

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
        //
        // Not before Initialize, which uploads it at mClockTime: with no context the
        // upload goes nowhere, and the ring would still count as shown.
        mClockTime = time;
        if (mInitialized)
        {
            NeonInputs::ShowGradientRing(*this, config);
        }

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
        // The offscreen phase for this frame, if nothing ran it: a host that drives
        // the renderer without EdgeLightingEffect.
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
                NeonPasses::ApplyCompositeState(*this);
                NeonPasses::RenderFillPass(*this, ctx, config);
            }
            return;
        }

        // ===== Caller's framebuffer ==========================================
        // Premultiplied-alpha "over": final = src.rgb + dst * (1 - src.a), for
        // every pass from here on, so each composites cleanly over the last.
        // The whole state, under the host's clip (see ApplyCompositeState).
        NeonPasses::ApplyCompositeState(*this);

        // --- Pass 2a: opaque-mode background fill ---------------------------
        // Full-res on the caller's framebuffer, under the glow: before the
        // blit and the ring.
        if (config.neon.opaqueMode != OpaqueMode::NONE)
        {
            NeonPasses::RenderFillPass(*this, ctx, config);
        }

        if (mFrame.glowReady)
        {
            // --- Pass 2b / 2c: the blit and the edge ring. They cover disjoint areas
            // (SetupRingGeometry), so their order does not matter.
            //
            // ONE full-res transform, handed to both: their partition holds only if
            // the edges they share land on bit-identical positions, which takes the
            // same vertex floats, the same vertex stage (quad.vert's invariant
            // gl_Position) and the same uMVP. Tested by `neon-scale-check
            // partition`.
            const glm::mat4 fullResMvp =
                glm::ortho(0.0f, static_cast<float>(viewportWidth), 0.0f, static_cast<float>(viewportHeight),
                           -1.0f, 1.0f) *
                glm::translate(glm::mat4(1.0f), glm::vec3(centerFull, 0.0f));
            NeonPasses::RenderBlitPass(*this, fullResMvp, centerFull, mFrame.scaledUV, ctx.viewportOrigin, config, *mScaled.Share(),
                                       mBlitMesh);
            if (mFrame.ringField.use)
            {
                NeonPasses::RenderRingFieldCompositePass(*this, fullResMvp, mFrame.gatherUVFull, mFrame.ringField.gain, ctx.viewportOrigin,
                                                         config);
            }
            else
            {
                NeonPasses::RenderRingPass(*this, fullResMvp, mFrame.gatherUVFull, mFrame.huePhase, ctx.viewportOrigin, config);
            }
        }
    }

    bool NeonInstance::ensureGlowCoverFillProgram()
    {
        // A fill that will not build is no reason to draw no glow: the segments go
        // back into the main table's bake, for good.
        if (mGlowCover.segWantedDirect)
        {
            return true;
        }
        if (!mPrograms.EnsureGlowCoverFillProgram())
        {
            mGlowCover.fillUnavailable = true;
            mGlowCover.segWantedDirect = true;
            // The table may exist from an earlier frame: nothing reads it from here
            // on, so give it back now. Offscreen phase only.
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
        // A live buffer is kept while it can hold this config. It cannot when
        // segments have appeared on a two-channel table. A four-channel one with no
        // segments is kept: dropping back would reallocate it every time a
        // transient segment came and went.
        //
        // Nor when the width the config wants (GetGlowCoverWidth) is MORE than it
        // has, or at least two GLOW_COVER_WIDTH_STEPs less: between the two the
        // wider table is used as it is, so a resizing rect does not reallocate it
        // every frame.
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

            // Linear filter: the consumer interpolates between positions round each
            // piece. Resumed from mGlowCover.format, since a released buffer cannot
            // record a refused format. One tier holds for both lists: a row's index
            // is its precision in either.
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
            // Undefined texels until a bake writes them, whatever the flags said
            // about the buffer this one replaces.
            mGlowCover.dirtyArcPieces = GLOW_COVER_ALL_PIECES;
            mGlowCover.dirtySegmentPieces = GLOW_COVER_ALL_PIECES;
        }

        // The segments: baked into the main table directly, or into a table of
        // their own and copied in. A change of mode re-bakes every segment piece,
        // since the main table's .b / .a hold the other mode's values.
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
        // Two channels, with a precision tier of its own: a refused RG16F here must
        // not send the main table's next allocation to RGBA8.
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
}
