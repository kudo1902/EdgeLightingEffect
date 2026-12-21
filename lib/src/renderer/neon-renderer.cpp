#include "renderer/neon-renderer.h"
#include "renderer/neon-instance-retry.h"
#include "gl/gl-state-scope.h"
#include "gl/framebuffer.h"
#include "util/gl-utils.h"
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
    }

    NeonRenderer::~NeonRenderer()
    {
        // The slot back first: a reader holding the buffer then finds it a
        // released, not-ready shell (each instance releases its GL buffer in
        // its own destructor, while the context is still current).
        releaseSlot();
        mCombined->Release();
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
        if (!NeonInstance::AllocateEmissionAtlas(mEmissionAtlas))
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
                NeonInstance::BeginEmissionStage(*ctx.glState, mPrograms, mEmissionAtlas);
                emissionBegun = true;
            }
            instance->DrawEmissionSlice();
        }
        if (emissionBegun)
        {
            NeonInstance::EndEmissionStage(ctx, mPrograms);
        }
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            instance->RenderCoverStage(ctx);
        }
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            instance->RenderGatherStage(ctx);
        }
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            instance->RenderShadeStage(ctx);
        }
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            instance->FinishOffscreen(ctx);
        }
        updateSharedBuffer(ctx);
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
        // Back to front: instance 0 first, each over what is already there.
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            instance->Render(ctx);
        }
    }

    void NeonRenderer::registerShared(const std::shared_ptr<SharedBuffer> &buffer)
    {
        if (!mScaledShared || buffer == mRegistered || !mClaimRegistry)
        {
            return;
        }
        // Unregister first: the registry refuses a second buffer in a held slot.
        mClaimRegistry->Unregister(SharedBufferId::NEON, mRegistered.get());
        mRegistered = buffer;
        mScaledShared = mClaimRegistry->Register(SharedBufferId::NEON, mRegistered);
        LOG_I("NeonRenderer: the shared neon buffer is now %s.",
              buffer == mCombined ? "the combined buffer of the rects drawing" : "one rect's own reduced buffer");
    }

    void NeonRenderer::updateSharedBuffer(const FrameContext &ctx)
    {
        // The rects that drew an image this frame, back to front. "Ready" is
        // each buffer's own account: a disabled rect releases its buffer, the
        // layer off, opaqueOnly or a failed pass mark it not ready.
        std::vector<NeonInstance *> ready;
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            if (instance->GetScaledBuffer()->IsReady())
            {
                ready.push_back(instance.get());
            }
        }

        // A rect's buffer that is only a window of the viewport grid (step 4:
        // the instances' own buffers once several rects draw) is not the
        // shared buffer's contract, so it goes through the combine even
        // alone - the case where its neighbour failed to draw this frame.
        if (ready.size() >= 2 || (ready.size() == 1 && !ready.front()->GetScaledBuffer()->IsGridWide()))
        {
            registerShared(mCombined);
            if (!renderCombinePass(ctx, ready))
            {
                mCombined->MarkNotReady();
                mCombineCache.Invalidate();
            }
            return;
        }

        // One rect, or none: no combine. The one rect's own buffer is the
        // shared buffer, byte for byte what it was before several rects
        // existed; with none the placeholder (instance 0's, not ready) stays
        // registered. The combined buffer's memory goes back.
        if (mCombinedLive)
        {
            mCombined->Release();
            mCombineCache.Invalidate();
            mCombinedLive = false;
        }
        registerShared(ready.empty() ? mInstances.front()->GetScaledBuffer() : ready.front()->GetScaledBuffer());
    }

    bool NeonRenderer::renderCombinePass(const FrameContext &ctx, const std::vector<NeonInstance *> &ready)
    {
        const glm::ivec2 viewport = ctx.viewportSize;
        // The skip: what the combined buffer holds is a pure function of the
        // buffers it was drawn from, and each says whether it changed
        // (SharedBuffer::GetVersion moves on every write and on none else).
        PassKey key;
        for (NeonInstance *instance : ready)
        {
            const SharedBuffer *buffer = instance->GetScaledBuffer().get();
            key.Add(buffer->GetId());
            key.Add(buffer->GetVersion());
        }
        key.Add(viewport);
        if (mCombined->IsReady() &&
            mCombineCache.Hit(key, (mBypass & static_cast<uint32_t>(NeonBypass::COMBINE)) != 0))
        {
            return true;
        }
        mCombineCache.Invalidate();
        mCombinedLive = true;
        if (!mPrograms.EnsureCombineProgram())
        {
            return false;
        }

        // Every instance shades on the same viewport grid, so one texel size
        // fits all; the bounding box of the write windows is the one window
        // the combined buffer's clear has to cover.
        const glm::ivec2 texels = ready.front()->GetScaledBuffer()->GetGrid();
        glm::ivec4 bounds = ready.front()->GetScaledBuffer()->GetWriteWindow();
        for (NeonInstance *instance : ready)
        {
            const glm::ivec4 w = instance->GetScaledBuffer()->GetWriteWindow();
            bounds = glm::ivec4(std::min(bounds.x, w.x), std::min(bounds.y, w.y), std::max(bounds.z, w.z),
                                std::max(bounds.w, w.w));
        }

        // Hand the framebuffer and viewport back from the context. BeginWrite
        // applies PipelineState::Opaque, which has the scissor off: the host's
        // clip means nothing on a viewport-sized buffer of ours.
        if ((mBypass & static_cast<uint32_t>(NeonBypass::CLEAR)) != 0)
        {
            mCombined->ForgetContents();
        }
        if (!mCombined->BeginWrite(*ctx.glState, texels, bounds))
        {
            RestoreTarget(ctx);
            return false;
        }

        // The frame's own blend: premultiplied over, back to front.
        ctx.glState->Apply(PipelineState::PremultipliedOver());
        mPrograms.combine.Use();
        mPrograms.combineUniforms.mvp.Set(glm::mat4(1.0f));
        mPrograms.combineUniforms.source.Set(0);
        for (NeonInstance *instance : ready)
        {
            const std::shared_ptr<SharedBuffer> &buffer = instance->GetScaledBuffer();
            const glm::ivec4 w = buffer->GetWriteWindow();
            if (w.z <= w.x || w.w <= w.y)
            {
                continue;
            }
            // The NDC quad fills the viewport, and gl_FragCoord is in the
            // combined buffer's texel coordinates, which are the grid's, so
            // only this window is copied, each texel from the one at its grid
            // position less the source's origin.
            buffer->BindTexture(0);
            mPrograms.combineUniforms.sourceOrigin.Set(glm::vec2(buffer->GetOrigin()));
            glViewport(w.x, w.y, w.z - w.x, w.w - w.y);
            mPrograms.fullscreenVertexArray.DrawArrays(GL_TRIANGLES, 6);
        }
        mPrograms.combine.Unuse();
        RestoreTarget(ctx);

        mCombined->MarkReady(viewport);
        mCombineCache.Commit(key, true);
        return true;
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
