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

// What the registry holds as the neon's shared buffer: the one drawing rect's
// own buffer, the over-composited combine, the summed resolve with its
// dirty windows (C5), and the sum with later rects over it (C6). Split
// from neon-renderer.cpp by role.
namespace EdgeLighting
{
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
}
