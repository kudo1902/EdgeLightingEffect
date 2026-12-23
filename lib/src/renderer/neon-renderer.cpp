#include "renderer/neon-renderer.h"
#include "renderer/neon-passes.h"
#include "renderer/neon-instance-retry.h"
#include "renderer/neon-batch-cells.h"
#include "renderer/neon-batch-tiles.h"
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

    void NeonRenderer::renderSummed(const FrameContext &ctx)
    {
        // Every fill first, in rect order, then the glow over all of them: a
        // fill that used to land on a rect behind it is taken off that rect's
        // light by the mask (neon-batch.glsl) instead.
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            // A rect drawn over the sum brings its own fill with it (Render).
            if (!isOverRect(instance.get()))
            {
                NeonPasses::RenderFill(*instance, ctx);
            }
        }
        if (mFrameMode != FrameMode::SUMMED)
        {
            return;
        }

        const NeonBatchBlockData &block = mBatch;
        const int count = static_cast<int>(mSummed.size());
        mBatchBlock.SetData(&block, sizeof(block));
        mBatchBlock.BindBase(NeonDetail::BATCH_BLOCK_BINDING);
        // A unit with no rect behind it still gets a complete texture, which
        // Apple's driver asks of a sampler whether or not it is read.
        for (int k = 0; k < NEON_BATCH_RECTS; ++k)
        {
            mSummed[static_cast<size_t>(k < count ? k : 0)]->GetScaledBuffer()->BindTexture(
                static_cast<GLuint>(NeonDetail::BATCH_WINDOW_UNIT + k));
        }

        // Sampled only inside a tile, so any complete texture will do without.
        if (mTileAtlas.IsValid())
        {
            mTileAtlas.BindTexture(NeonDetail::BATCH_TILE_UNIT);
        }
        else
        {
            mSummed[0]->GetScaledBuffer()->BindTexture(NeonDetail::BATCH_TILE_UNIT);
        }

        // The blit, then every ring: they split the pixels between them.
        const glm::vec2 viewport(ctx.viewportSize);
        glm::vec4 windows[NEON_BATCH_RECTS];
        for (int i = 0; i < count; ++i)
        {
            // The rect's window in frame px, from its uv map, grown past the
            // reach of the shared buffer's bilinear fetch.
            const NeonBatchRect &r = block.rects[i];
            const glm::vec2 centre(r.centerHalf.x, r.centerHalf.y);
            const glm::vec2 perUV = 1.0f / glm::vec2(r.uvMap.x, r.uvMap.y);
            const glm::vec2 offset(r.uvMap.z, r.uvMap.w);
            const float grow = 2.0f / mSummed[static_cast<size_t>(i)]->GetResolutionScale();
            windows[i] = glm::vec4(centre - offset * perUV - grow, centre + (1.0f - offset) * perUV + grow);
        }
        const NeonBatchCells::Plan plan = NeonBatchCells::Build(block, windows, viewport);
        for (int i = 0; i < count; ++i)
        {
            NeonPasses::RenderBatchPlain(*mSummed[static_cast<size_t>(i)], ctx, plan.plain[i], *mCombined);
        }
        NeonPasses::RenderBatchMixed(*mSummed[0], ctx, plan.mixed);
        for (int i = 0; i < count; ++i)
        {
            NeonPasses::RenderBatchRing(*mSummed[static_cast<size_t>(i)], ctx, i);
        }
    }

    void NeonRenderer::prepareBatch(const FrameContext &ctx)
    {
        mBatch = NeonBatchBlockData{};
        const int count = static_cast<int>(mSummed.size());
        mBatch.info.x = static_cast<float>(count);
        for (int i = 0; i < count; ++i)
        {
            NeonPasses::FillBatchRect(*mSummed[static_cast<size_t>(i)], mBatch.rects[i]);
        }
        if ((mBypass & static_cast<uint32_t>(NeonBypass::CROSSING_TILES)) != 0)
        {
            invalidateTiles();
            return;
        }
        const int tiles = NeonBatchTiles::Build(mBatch, glm::vec2(ctx.viewportSize));
        if (tiles == 0)
        {
            invalidateTiles();
            return;
        }
        const glm::ivec2 need = NeonBatchTiles::Pack(mBatch, tiles);
        const glm::ivec2 size =
            NeonBatchTiles::AtlasSize(glm::ivec2(mTileAtlas.GetWidth(), mTileAtlas.GetHeight()), need);
        if (!mTileAtlas.Resize(size.x, size.y, GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, GL_NEAREST))
        {
            // Resize has logged why. No tiles: the windows answer for all.
            for (NeonBatchRect &rect : mBatch.rects)
            {
                rect.tiles = glm::vec4(0.0f);
            }
            invalidateTiles();
            return;
        }
        // The atlas persists, so only the rects whose tiles moved or changed
        // draw. A rect with no tile this frame - or out of the sum - forgets
        // its own: the others may be packed over them.
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            if (std::find(mSummed.begin(), mSummed.end(), instance.get()) == mSummed.end())
            {
                instance->InvalidateBatchTiles();
            }
        }
        bool stale[NEON_BATCH_RECTS] = {};
        int tiled = 0;
        int redrawn = 0;
        for (int i = 0; i < count; ++i)
        {
            NeonInstance &instance = *mSummed[static_cast<size_t>(i)];
            if (mBatch.rects[i].tiles.y == 0.0f)
            {
                instance.InvalidateBatchTiles();
                continue;
            }
            ++tiled;
            stale[i] = !NeonPasses::AreBatchTilesCurrent(instance, mBatch, i, mTileAtlas);
            redrawn += stale[i] ? 1 : 0;
        }
        if (redrawn == 0)
        {
            return;
        }
        mTileAtlas.Bind();
        ctx.glState->Apply(PipelineState::Opaque());
        // Whole when every tile is redrawn: nothing reads outside a tile, but
        // an unclear target is a load on a tiler. With tiles to keep, none:
        // each draw covers its tile exactly.
        if (redrawn == tiled)
        {
            mTileAtlas.ClearBuffer();
        }
        for (int i = 0; i < count; ++i)
        {
            NeonInstance &instance = *mSummed[static_cast<size_t>(i)];
            if (!stale[i])
            {
                continue;
            }
            if (NeonPasses::RenderBatchTiles(instance, mBatch, i))
            {
                NeonPasses::CommitBatchTiles(instance, mBatch, i, mTileAtlas);
            }
            else
            {
                instance.InvalidateBatchTiles();
            }
        }
        RestoreTarget(ctx);
    }

    void NeonRenderer::invalidateTiles()
    {
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            instance->InvalidateBatchTiles();
        }
    }

    void NeonRenderer::refuseSum(const char *why)
    {
        if (!mSumRefused)
        {
            LOG_W("NeonRenderer: %s - the rects' glows are composited over each other rather than added.", why);
        }
        mSumRefused = true;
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
              buffer == mCombined || buffer == mWithOver ? "the combined buffer of the rects drawing"
                                                         : "one rect's own reduced buffer");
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

        // Linear buffers are never shared as they are: they are summed and
        // tone-mapped into the combined buffer, one rect or several. The
        // rects past the summed ones are tone-mapped already and go over it.
        mFrameMode = FrameMode::OVER;
        mSummed.clear();
        std::vector<NeonInstance *> summed;
        std::vector<NeonInstance *> over;
        size_t linear = 0;
        for (NeonInstance *instance : ready)
        {
            linear += instance->IsFrameLinear() ? 1 : 0;
            (isOverRect(instance) ? over : summed).push_back(instance);
        }
        if (linear > 0)
        {
            if (linear == summed.size() && renderResolvePass(ctx, summed))
            {
                mFrameMode = FrameMode::SUMMED;
                mSummed = summed;
                if (over.empty())
                {
                    registerShared(mCombined);
                    releaseWithOver();
                }
                else
                {
                    registerShared(mWithOver);
                    renderWithOverPass(ctx, over);
                }
                return;
            }
            registerShared(mCombined);
            releaseWithOver();
            refuseSum(linear == summed.size() ? "the sum of the rects' glows could not be allocated"
                                              : "a rect's buffer fell back to 8 bits");
            mCombined->MarkNotReady();
            mCombineCache.Invalidate();
            mFrameMode = FrameMode::NO_GLOW;
            return;
        }

        // A rect's buffer that is only a window of the viewport grid (step 4:
        // the instances' own buffers once several rects draw) is not the
        // shared buffer's contract, so it goes through the combine even
        // alone - the case where its neighbour failed to draw this frame.
        if (ready.size() >= 2 || (ready.size() == 1 && !ready.front()->GetScaledBuffer()->IsGridWide()))
        {
            registerShared(mCombined);
            releaseWithOver();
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
            mSum->Release();
            mTileAtlas.Release();
            mCombineCache.Invalidate();
            mSummedImage.valid = false;
            mCombinedLive = false;
        }
        registerShared(ready.empty() ? mInstances.front()->GetScaledBuffer() : ready.front()->GetScaledBuffer());
        releaseWithOver();
    }

    bool NeonRenderer::isOverRect(const NeonInstance *instance) const
    {
        return std::find(mOverRects.begin(), mOverRects.end(), instance) != mOverRects.end();
    }

    void NeonRenderer::releaseWithOver()
    {
        if (mWithOverLive)
        {
            mWithOver->Release();
            mWithOverCache.Invalidate();
            mWithOverLive = false;
        }
    }

    void NeonRenderer::renderWithOverPass(const FrameContext &ctx, const std::vector<NeonInstance *> &over)
    {
        const glm::ivec2 viewport = ctx.viewportSize;
        // Keyed as the combine is: the sum's image and each later rect's
        // buffer are all it reads.
        PassKey key;
        key.Add(mCombined->GetId());
        key.Add(mCombined->GetVersion());
        for (NeonInstance *instance : over)
        {
            const SharedBuffer *buffer = instance->GetScaledBuffer().get();
            key.Add(buffer->GetId());
            key.Add(buffer->GetVersion());
        }
        key.Add(viewport);
        if (mWithOver->IsReady() &&
            mWithOverCache.Hit(key, (mBypass & static_cast<uint32_t>(NeonBypass::COMBINE)) != 0))
        {
            return;
        }
        mWithOverCache.Invalidate();
        mWithOverLive = true;

        // The box of every window: the sum's image is 0 outside its rects'.
        const glm::ivec2 texels = mCombined->GetGrid();
        glm::ivec4 bounds = over.front()->GetScaledBuffer()->GetWriteWindow();
        const auto grow = [&bounds](const glm::ivec4 &w)
        {
            bounds = glm::ivec4(std::min(bounds.x, w.x), std::min(bounds.y, w.y), std::max(bounds.z, w.z),
                                std::max(bounds.w, w.w));
        };
        for (NeonInstance *instance : over)
        {
            grow(instance->GetScaledBuffer()->GetWriteWindow());
        }
        for (const SummedWindow &summed : mSummedImage.windows)
        {
            grow(summed.window);
        }
        if ((mBypass & static_cast<uint32_t>(NeonBypass::CLEAR)) != 0)
        {
            mWithOver->ForgetContents();
        }
        if (!mWithOver->BeginWrite(*ctx.glState, texels, bounds))
        {
            mWithOver->MarkNotReady();
            RestoreTarget(ctx);
            return;
        }
        mPrograms.combine.Use();
        mPrograms.combineUniforms.mvp.Set(glm::mat4(1.0f));
        mPrograms.combineUniforms.source.Set(0);
        ctx.glState->Apply(PipelineState::Opaque());
        drawWindow(*mCombined, bounds);
        ctx.glState->Apply(PipelineState::PremultipliedOver());
        for (NeonInstance *instance : over)
        {
            const std::shared_ptr<SharedBuffer> &buffer = instance->GetScaledBuffer();
            drawWindow(*buffer, buffer->GetWriteWindow());
        }
        mPrograms.combine.Unuse();
        RestoreTarget(ctx);

        mWithOver->MarkReady(viewport);
        mWithOverCache.Commit(key, true);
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
        drawWindows(ready);
        RestoreTarget(ctx);

        mCombined->MarkReady(viewport);
        mCombineCache.Commit(key, true);
        return true;
    }

    void NeonRenderer::drawWindows(const std::vector<NeonInstance *> &ready, const glm::ivec4 *clip)
    {
        mPrograms.combine.Use();
        mPrograms.combineUniforms.mvp.Set(glm::mat4(1.0f));
        mPrograms.combineUniforms.source.Set(0);
        for (NeonInstance *instance : ready)
        {
            const std::shared_ptr<SharedBuffer> &buffer = instance->GetScaledBuffer();
            glm::ivec4 w = buffer->GetWriteWindow();
            if (clip)
            {
                w = glm::ivec4(glm::max(glm::ivec2(w), glm::ivec2(*clip)),
                               glm::min(glm::ivec2(w.z, w.w), glm::ivec2(clip->z, clip->w)));
            }
            drawWindow(*buffer, w);
        }
        mPrograms.combine.Unuse();
    }

    void NeonRenderer::drawWindow(SharedBuffer &source, const glm::ivec4 &w)
    {
        if (w.z <= w.x || w.w <= w.y)
        {
            return;
        }
        // The NDC quad fills the viewport, and gl_FragCoord is in the bound
        // buffer's texel coordinates, which are the grid's, so only this
        // window is copied, each texel from the one at its grid position less
        // the source's origin.
        source.BindTexture(0);
        mPrograms.combineUniforms.sourceOrigin.Set(glm::vec2(source.GetOrigin()));
        glViewport(w.x, w.y, w.z - w.x, w.w - w.y);
        mPrograms.fullscreenVertexArray.DrawArrays(GL_TRIANGLES, 6);
    }

    bool NeonRenderer::renderResolvePass(const FrameContext &ctx, const std::vector<NeonInstance *> &ready)
    {
        const glm::ivec2 viewport = ctx.viewportSize;
        // Keyed as the over-compositing combine is, marked apart from it: what
        // the buffer holds is a pure function of the windows.
        PassKey key;
        for (NeonInstance *instance : ready)
        {
            const SharedBuffer *buffer = instance->GetScaledBuffer().get();
            key.Add(buffer->GetId());
            key.Add(buffer->GetVersion());
        }
        key.Add(viewport);
        key.Add(1); // summed
        if (mCombined->IsReady() &&
            mCombineCache.Hit(key, (mBypass & static_cast<uint32_t>(NeonBypass::COMBINE)) != 0))
        {
            return true;
        }
        mCombineCache.Invalidate();
        mCombinedLive = true;

        const glm::ivec2 texels = ready.front()->GetScaledBuffer()->GetGrid();
        glm::ivec4 bounds = ready.front()->GetScaledBuffer()->GetWriteWindow();
        for (NeonInstance *instance : ready)
        {
            const glm::ivec4 w = instance->GetScaledBuffer()->GetWriteWindow();
            bounds = glm::ivec4(std::min(bounds.x, w.x), std::min(bounds.y, w.y), std::max(bounds.z, w.z),
                                std::max(bounds.w, w.w));
        }
        mSummedNow.clear();
        for (NeonInstance *instance : ready)
        {
            const SharedBuffer *buffer = instance->GetScaledBuffer().get();
            mSummedNow.push_back({buffer->GetId(), buffer->GetVersion(), buffer->GetWriteWindow()});
        }
        // Only where a rect's part changed, when the sum and the image of the
        // last resolve are still there to keep. The other bits redraw this
        // pass for their own reasons, and each means all of it.
        const uint32_t whole = static_cast<uint32_t>(NeonBypass::RESOLVE_WINDOWS) |
                               static_cast<uint32_t>(NeonBypass::COMBINE) | static_cast<uint32_t>(NeonBypass::CLEAR);
        if ((mBypass & whole) == 0 && mSummedImage.valid && mSummedImage.viewport == viewport &&
            mSummedImage.grid == texels && mCombined->IsReady() && mSum->GetVersion() == mSummedImage.sumVersion &&
            mCombined->GetVersion() == mSummedImage.combinedVersion && updateSummed(ctx, ready, bounds))
        {
            mCombineCache.Commit(key, true);
            return true;
        }
        mSummedImage.valid = false;
        if ((mBypass & static_cast<uint32_t>(NeonBypass::CLEAR)) != 0)
        {
            mSum->ForgetContents();
            mCombined->ForgetContents();
        }
        // The sum: each window added, texel for texel. Blending half float is
        // the one thing asked of the driver here that nothing else asks.
        if (!mSum->BeginWrite(*ctx.glState, texels, bounds))
        {
            RestoreTarget(ctx);
            return false;
        }
        ctx.glState->Apply(PipelineState::Opaque().WithBlend(GL_ONE, GL_ONE, GL_ONE, GL_ONE));
        drawWindows(ready);

        // Then the one tone map, unblended.
        if (!mCombined->BeginWrite(*ctx.glState, texels, bounds))
        {
            RestoreTarget(ctx);
            return false;
        }
        mPrograms.resolve.Use();
        mPrograms.resolveUniforms.mvp.Set(glm::mat4(1.0f));
        mSum->BindTexture(0);
        mPrograms.resolveUniforms.sum.Set(0);
        if (bounds.z > bounds.x && bounds.w > bounds.y)
        {
            glViewport(bounds.x, bounds.y, bounds.z - bounds.x, bounds.w - bounds.y);
            mPrograms.fullscreenVertexArray.DrawArrays(GL_TRIANGLES, 6);
        }
        mPrograms.resolve.Unuse();
        RestoreTarget(ctx);

        mCombined->MarkReady(viewport);
        mCombineCache.Commit(key, true);
        mSummedImage.valid = true;
        mSummedImage.viewport = viewport;
        mSummedImage.grid = texels;
        mSummedImage.sumVersion = mSum->GetVersion();
        mSummedImage.combinedVersion = mCombined->GetVersion();
        mSummedImage.windows = mSummedNow;
        return true;
    }

    void NeonRenderer::findDirtyBoxes()
    {
        mDirtyBoxes.clear();
        const auto empty = [](const glm::ivec4 &b) { return b.z <= b.x || b.w <= b.y; };
        const auto join = [&](const glm::ivec4 &a, const glm::ivec4 &b)
        {
            if (empty(a))
            {
                return b;
            }
            if (empty(b))
            {
                return a;
            }
            return glm::ivec4(glm::min(glm::ivec2(a), glm::ivec2(b)),
                              glm::max(glm::ivec2(a.z, a.w), glm::ivec2(b.z, b.w)));
        };
        const auto find = [](const std::vector<SummedWindow> &in, uint64_t id) -> const SummedWindow *
        {
            for (const SummedWindow &w : in)
            {
                if (w.id == id)
                {
                    return &w;
                }
            }
            return nullptr;
        };
        const auto push = [&](const glm::ivec4 &box)
        {
            if (!empty(box))
            {
                mDirtyBoxes.push_back(box);
            }
        };
        for (const SummedWindow &now : mSummedNow)
        {
            const SummedWindow *before = find(mSummedImage.windows, now.id);
            if (!before)
            {
                push(now.window);
            }
            else if (before->version != now.version)
            {
                push(join(before->window, now.window));
            }
        }
        for (const SummedWindow &before : mSummedImage.windows)
        {
            if (!find(mSummedNow, before.id))
            {
                push(before.window);
            }
        }
        // Boxes that share a texel become their bounding box, so none is
        // resolved twice.
        for (size_t a = 0; a < mDirtyBoxes.size(); ++a)
        {
            for (size_t b = a + 1; b < mDirtyBoxes.size(); ++b)
            {
                const glm::ivec4 &p = mDirtyBoxes[a];
                const glm::ivec4 &q = mDirtyBoxes[b];
                if (p.x < q.z && q.x < p.z && p.y < q.w && q.y < p.w)
                {
                    mDirtyBoxes[a] = join(p, q);
                    mDirtyBoxes.erase(mDirtyBoxes.begin() + static_cast<std::ptrdiff_t>(b));
                    a = static_cast<size_t>(-1);
                    break;
                }
            }
        }
    }

    bool NeonRenderer::updateSummed(const FrameContext &ctx, const std::vector<NeonInstance *> &ready,
                                    const glm::ivec4 &bounds)
    {
        findDirtyBoxes();
        // Nothing to redraw: neither buffer is written, so neither version
        // moves, and no reader of the shared buffer sees a new one.
        if (!mDirtyBoxes.empty())
        {
            if (!mSum->BeginUpdate(*ctx.glState, mSummedImage.grid, bounds))
            {
                return false;
            }
            // As the whole resolve: every rect's window added, here only
            // inside the box, in the same order, over a cleared box.
            for (const glm::ivec4 &box : mDirtyBoxes)
            {
                mSum->ClearTexels(*ctx.glState, box);
                ctx.glState->Apply(PipelineState::Opaque().WithBlend(GL_ONE, GL_ONE, GL_ONE, GL_ONE));
                drawWindows(ready, &box);
                ctx.glState->Apply(PipelineState::Opaque());
            }
            if (!mCombined->BeginUpdate(*ctx.glState, mSummedImage.grid, bounds))
            {
                RestoreTarget(ctx);
                return false;
            }
            mPrograms.resolve.Use();
            mPrograms.resolveUniforms.mvp.Set(glm::mat4(1.0f));
            mSum->BindTexture(0);
            mPrograms.resolveUniforms.sum.Set(0);
            for (const glm::ivec4 &box : mDirtyBoxes)
            {
                // Outside the bounds the texels are the clear's 0, as after a
                // whole resolve.
                mCombined->ClearTexels(*ctx.glState, box);
                const glm::ivec2 lo = glm::max(glm::ivec2(box), glm::ivec2(bounds));
                const glm::ivec2 hi = glm::min(glm::ivec2(box.z, box.w), glm::ivec2(bounds.z, bounds.w));
                if (hi.x > lo.x && hi.y > lo.y)
                {
                    glViewport(lo.x, lo.y, hi.x - lo.x, hi.y - lo.y);
                    mPrograms.fullscreenVertexArray.DrawArrays(GL_TRIANGLES, 6);
                }
            }
            mPrograms.resolve.Unuse();
            RestoreTarget(ctx);
        }
        mCombined->MarkReady(mSummedImage.viewport);
        mSummedImage.sumVersion = mSum->GetVersion();
        mSummedImage.combinedVersion = mCombined->GetVersion();
        mSummedImage.windows = mSummedNow;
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
