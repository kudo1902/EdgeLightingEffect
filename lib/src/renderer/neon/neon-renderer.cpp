#include "renderer/neon/neon-renderer.h"
#include "renderer/neon/neon-passes.h"
#include "renderer/neon/neon-instance-retry.h"
#include "renderer/neon/neon-batch-cells.h"
#include "renderer/neon/neon-batch-tiles.h"
#include "gl/gl-state-scope.h"
#include "gl/framebuffer.h"
#include "gl/gl-utils.h"
#include "util/log-util.h"
#include <algorithm>
#include <vector>

namespace EdgeLighting
{
    NeonRenderer::NeonRenderer()
    {
        mInstances.push_back(std::make_unique<NeonInstance>(mPrograms, mEmissionAtlas, 0));
        // Creates no GL object: the buffer allocates on the first combine.
        mCombined = NeonInstance::MakeSharedBuffer("NeonRenderer.Combined");
        // Half float or nothing: 8 bits cannot hold linear light.
        mSum = std::make_shared<SharedBuffer>(
            "NeonRenderer.Sum", std::vector<SharedBuffer::Format>{{GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, "RGBA16F", true}},
            "the rects' glows are composited over each other rather than added");
        mWithOver = NeonInstance::MakeSharedBuffer("NeonRenderer.SumAndOver");
    }

    NeonRenderer::~NeonRenderer()
    {
        // The slot back first: a reader holding the buffer then finds it a
        // released, not-ready shell (each instance releases its GL buffer in
        // its own destructor, while the context is still current).
        releaseSlot();
        mCombined->Release();
        mSum->Release();
        mWithOver->Release();
    }

    bool NeonRenderer::Initialize()
    {
        if (!mPrograms.EnsureEmissionProgram())
        {
            LOG_E("Failed to compile/link NeonRenderer shaders.");
            return false;
        }
        // Every rect's emission table, once: the atlas is allocated here and
        // never revisited, as each rect's own table was in its Initialize.
        if (!NeonPasses::AllocateEmissionAtlas(mEmissionAtlas))
        {
            LOG_E("Failed to allocate the emission table in any supported format.");
            return false;
        }
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            if (!instance->Initialize())
            {
                return false;
            }
        }
        mPrograms.SetupFullscreenQuad();
        mInitialized = true;
        ClaimSharedSlot();
        return true;
    }

    void NeonRenderer::ClaimSharedSlot()
    {
        // The slot is claimed once, here, for instance 0's reduced buffer - the
        // placeholder every layer starts with - and moved by updateSharedBuffer
        // as the rects that draw change. A second neon in one effect is
        // refused and keeps its buffers to itself.
        //
        // The claim is per REGISTRY: a neon the host kept after its first effect
        // died, and adds to another, holds a claim in a registry that is no longer
        // its effect's. It gives that one back and claims the new one, or a reader
        // in the new effect would find nothing (I121).
        if (mScaledShared && mClaimRegistry != GetSharedBufferRegistry())
        {
            releaseSlot();
        }
        if (GetSharedBufferRegistry() && !mScaledShared)
        {
            mRegistered = mInstances.front()->GetScaledBuffer();
            mScaledShared = GetSharedBufferRegistry()->Register(SharedBufferId::NEON, mRegistered);
            mClaimRegistry = mScaledShared ? GetSharedBufferRegistry() : nullptr;
        }
    }

    void NeonRenderer::releaseSlot()
    {
        if (mScaledShared && mClaimRegistry)
        {
            mClaimRegistry->Unregister(SharedBufferId::NEON, mRegistered.get());
        }
        mScaledShared = false;
        mClaimRegistry = nullptr;
    }

    void NeonRenderer::OnContextLost()
    {
        mPrograms.OnContextLost();
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            instance->OnContextLost();
        }
        // The combined buffer's framebuffer is stale (it reads not ready); what
        // it was drawn from and when is gone with it.
        mCombined->MarkNotReady();
        mCombined->ForgetFormatTier();
        mCombineCache.Invalidate();
        mSum->MarkNotReady();
        mSum->ForgetFormatTier();
        mSumRefused = false;
        mSummedImage.valid = false;
        mWithOver->MarkNotReady();
        mWithOver->ForgetFormatTier();
        mWithOverCache.Invalidate();
        mOverRects.clear();
        mFrameMode = FrameMode::OVER;
        mSummed.clear();
        mOffscreenDone = false;
        mInitialized = false;
        mFailedInstanceCount = 0;
    }

    bool NeonRenderer::OnContextRestored()
    {
        // Rebuilds the emission program and each instance's fixed buffers and
        // meshes; every other program is built lazily by the first frame that
        // needs it, as on a fresh renderer. The registry slot stays claimed.
        mFailedInstanceCount = 0;
        return Initialize();
    }

    void NeonRenderer::Update(const FrameContext &ctx)
    {
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            instance->Update(ctx);
        }
    }

    void NeonRenderer::RenderOffscreen(const FrameContext &hostCtx)
    {
        // The instances and the combine share one state cache: the effect's,
        // or - driven without an effect - this call's own scope, which
        // captures the host's state now and gives it back on return. The
        // instances are handed the cache and never capture again.
        GLStateScope glScope = EnterGLState(hostCtx);
        const FrameContext &ctx = glScope.Context();
        const int viewportWidth = ctx.viewportSize.x;
        const int viewportHeight = ctx.viewportSize.y;
        // Whether this frame sums the rects' glows. The programs are built on
        // the first such frame; a failure composites them over each other.
        const bool linear = mDrawingRects >= 2 && !mSumRefused && mPrograms.EnsureCombineProgram() &&
                            mPrograms.EnsureBatchPrograms();
        // The sum reads NEON_BATCH_RECTS windows, so it takes the backmost
        // that many drawing rects; each later one stays tone-mapped and goes
        // over them, leaving how the first ones look unchanged.
        mOverRects.clear();
        int slot = 0;
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            const bool summedSlot = instance->WillDraw() && slot < NEON_BATCH_RECTS;
            if (linear && instance->WillDraw() && !summedSlot)
            {
                mOverRects.push_back(instance.get());
            }
            slot += instance->WillDraw() ? 1 : 0;
            instance->SetLinearWanted(linear && summedSlot);
        }
        // PASS-MAJOR (C2a): every rect's stage 0 (the decisions), then every
        // rect's emission, every rect's coverage tables, every rect's gather,
        // every rect's shading, then each rect's closing. A rect's passes keep
        // their order and every decision is its own; passes of different rects
        // read and write nothing of each other's, so the frame is the one the
        // rect-by-rect order drew. What changes is that the draws of one pass
        // kind sit together, so the driver sees the same bound target and
        // program across them.
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            instance->PrepareOffscreen(ctx);
        }
        // The emission stage is ONE render pass for every rect's table: the
        // atlas is bound once and each rect draws its two rows through a
        // viewport of them. Binding it when no rect has a table to draw would
        // cost a pass for nothing, so it waits for the first that does.
        bool emissionBegun = false;
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            if (!instance->WantsEmission())
            {
                continue;
            }
            if (!emissionBegun)
            {
                NeonPasses::BeginEmissionStage(*ctx.glState, mPrograms, mEmissionAtlas);
                emissionBegun = true;
            }
            NeonPasses::DrawEmissionSlice(*instance);
        }
        if (emissionBegun)
        {
            NeonPasses::EndEmissionStage(ctx, mPrograms);
        }
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            NeonPasses::RenderCoverStage(*instance, ctx);
        }
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            NeonPasses::RenderGatherStage(*instance, ctx);
        }
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            NeonPasses::RenderShadeStage(*instance, ctx);
        }
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            NeonPasses::FinishOffscreen(*instance, ctx);
        }
        updateSharedBuffer(ctx);
        if (mFrameMode == FrameMode::SUMMED)
        {
            prepareBatch(ctx);
        }
        mOffscreenDone = true;
        mOffscreenViewport = glm::ivec2(viewportWidth, viewportHeight);
    }

    void NeonRenderer::Render(const FrameContext &hostCtx)
    {
        GLStateScope glScope = EnterGLState(hostCtx);
        const FrameContext &ctx = glScope.Context();
        const int viewportWidth = ctx.viewportSize.x;
        const int viewportHeight = ctx.viewportSize.y;
        // The offscreen phase for this frame, if nothing ran it - a host that
        // drives the renderer without EdgeLightingEffect. Run here, at the
        // layer, so the shared buffer is combined too; the instances then
        // find their own phase done.
        if (!mOffscreenDone || mOffscreenViewport != glm::ivec2(viewportWidth, viewportHeight))
        {
            RenderOffscreen(ctx);
        }
        mOffscreenDone = false;
        if (mFrameMode == FrameMode::OVER)
        {
            // Back to front: instance 0 first, each over what is already there.
            for (const std::unique_ptr<NeonInstance> &instance : mInstances)
            {
                instance->Render(ctx);
            }
            return;
        }
        renderSummed(ctx);
        // The rects past the summed ones: each its own fill, blit and ring,
        // premultiplied over everything below, as without a sum.
        for (NeonInstance *instance : mOverRects)
        {
            instance->Render(ctx);
        }
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            instance->EndFrame();
        }
    }

    void NeonRenderer::resizeInstances(int count)
    {
        const int old = static_cast<int>(mInstances.size());
        // Released from the end: identity is the index, so removing rect 1 of
        // 3 makes instance 1 take over rect 2's config (a rebuild frame for it)
        // and releases the last. The instances' GL objects go in their
        // destructors, with the context current as it is for every config
        // change.
        if (count < old)
        {
            mInstances.resize(static_cast<size_t>(count));
        }
        for (int i = old; i < count; ++i)
        {
            mInstances.push_back(std::make_unique<NeonInstance>(mPrograms, mEmissionAtlas, i));
            mInstances.back()->SetBypass(mBypass);
        }
    }

    void NeonRenderer::OnConfigChanged(const Config &config)
    {
        // The cap, applied here for want of a validation layer: rects past it
        // are ignored, and logged once per change of the configured count.
        const int configured = static_cast<int>(config.neon.rects.size());
        if (configured != mLoggedRectCount)
        {
            if (configured > MAX_NEON_RECTS)
            {
                LOG_W("NeonRenderer: %d neon rects configured but only %d are drawn - the rest are ignored.",
                      configured, MAX_NEON_RECTS);
            }
            mLoggedRectCount = configured;
        }
        int count = config.GetDrawnNeonRectCount();
        // A count whose build just failed is not tried again (I117): the rects
        // past the instances that exist are simply not drawn until the count
        // changes. Instance 0 always exists, so the floor is 1.
        if (!ShouldRetryInstances(std::max(count, 1), mFailedInstanceCount))
        {
            count = std::min(count, static_cast<int>(mInstances.size()));
        }
        else if (std::max(count, 1) != mFailedInstanceCount)
        {
            mFailedInstanceCount = 0;
        }
        // Instance 0 always exists: it owns the reduced buffer registered as the
        // shared buffer, and an empty group (D10) draws nothing by handing it a
        // disabled rect - which releases its buffers and leaves the shared
        // buffer not ready, exactly as a disabled layer does.
        const int wanted = std::max(count, 1);
        const int old = static_cast<int>(mInstances.size());
        resizeInstances(wanted);

        // Each instance gets its own rect and the layer-wide inputs, and
        // nothing else: it cannot see another rect's change, or another
        // layer's. The resolution scale is the group's (D2, by type).
        // OpaqueMode::ALL clears the whole viewport, so it is honoured only on
        // the backmost ENABLED rect (D8): a rect that is disabled is not drawn
        // and does not count, so the rect behind it inherits the right.
        NeonLayerInputs layer;
        layer.enable = config.neon.enable;
        layer.resolutionScale = config.neon.resolutionScale;
        layer.opaqueOnly = config.debug.opaqueOnly;
        // The shape each rect is drawn on: a dangling id falls back to the
        // first shape (logged once per change), and a shape that is off hides
        // its rects, so the EFFECTIVE switch below is the layer's AND the
        // rect's AND the shape's - the one that counts the drawing rects, the
        // "behind" rects for OpaqueMode::ALL and Config::IsAnyNeonEnabled.
        std::vector<const Shape *> shapes(static_cast<size_t>(wanted), nullptr);
        std::vector<bool> effective(static_cast<size_t>(wanted), false);
        bool anyDangling = false;
        for (int i = 0; i < count; ++i)
        {
            bool dangling = false;
            const NeonRectConfig &rect = config.neon.rects[static_cast<size_t>(i)];
            shapes[static_cast<size_t>(i)] = &config.GetShapeOf(rect, &dangling);
            anyDangling = anyDangling || dangling;
            effective[static_cast<size_t>(i)] = rect.enable && shapes[static_cast<size_t>(i)]->enable;
        }
        if (anyDangling != mLoggedDanglingShape)
        {
            if (anyDangling)
            {
                LOG_W("NeonRenderer: a neon rect names a shape id no shape carries - it is drawn on the first shape.");
            }
            mLoggedDanglingShape = anyDangling;
        }
        // Known before any instance draws: with two or more rects drawing,
        // each one's reduced buffer is sized to its own glow window instead
        // of the viewport (plan section 5). One rect keeps the viewport-wide
        // buffer it shares. The count is the rects that WILL draw, which is
        // what NeonInstance computes its own switch from.
        int drawing = 0;
        for (int i = 0; layer.enable && !layer.opaqueOnly && i < count; ++i)
        {
            drawing += effective[static_cast<size_t>(i)] ? 1 : 0;
        }
        layer.regionBuffers = drawing >= 2;
        mDrawingRects = drawing;
        const bool pastSum = drawing > NEON_BATCH_RECTS;
        if (pastSum && !mLoggedPastSum)
        {
            LOG_I("NeonRenderer: %d neon rects draw - the backmost %d add their glows, the rest are composited over "
                  "them.",
                  drawing, NEON_BATCH_RECTS);
        }
        mLoggedPastSum = pastSum;
        NeonRectConfig absent;
        absent.enable = false;
        const Shape &absentShape = config.ResolveShape(0);
        bool enabledBehind = false;
        for (int i = 0; i < wanted; ++i)
        {
            const bool present = i < count;
            const NeonRectConfig &rect = present ? config.neon.rects[static_cast<size_t>(i)] : absent;
            const Shape &shape = present ? *shapes[static_cast<size_t>(i)] : absentShape;
            const bool on = present && effective[static_cast<size_t>(i)];
            layer.fillAllAllowed = !on || !enabledBehind;
            mInstances[static_cast<size_t>(i)]->OnConfigChanged(rect, shape, layer);
            enabledBehind = enabledBehind || on;
        }

        // An instance created after Initialize builds its GL state from the
        // config it was just handed. One that fails is dropped, with the ones
        // after it: the rest of the layer carries on.
        if (mInitialized)
        {
            for (int i = old; i < wanted; ++i)
            {
                if (!mInstances[static_cast<size_t>(i)]->Initialize())
                {
                    LOG_E("NeonRenderer: neon rect %d failed to initialise - it and the rects after it are dropped.", i);
                    mInstances.resize(static_cast<size_t>(i));
                    mFailedInstanceCount = wanted;
                    break;
                }
            }
        }
    }

    void NeonRenderer::SetBypass(uint32_t mask)
    {
        mBypass = mask;
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            instance->SetBypass(mask);
        }
    }
}
