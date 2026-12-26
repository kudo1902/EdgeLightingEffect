#include "renderer/neon/neon-renderer.h"
#include "renderer/neon/neon-passes.h"
#include "renderer/neon/neon-batch-cells.h"
#include "renderer/neon/neon-batch-tiles.h"
#include "renderer/neon/neon-geometry-regions.h"
#include "gl/gl-state-scope.h"
#include "gl/framebuffer.h"
#include "util/log-util.h"
#include <algorithm>
#include <vector>

// The summed frame on the caller's target: the batch block, the crossing tiles and
// the one blit and rings that composite the summed rects
// (docs/design/neon-batch-plan.md).
namespace EdgeLighting
{
    void NeonRenderer::renderSummed(const FrameContext &ctx)
    {
        // Every fill first, in rect order, then the glow over all of them; the mask
        // (neon-batch.glsl) takes a front fill off the light of the rects behind
        // it.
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

    bool NeonRenderer::prepareSum(const glm::ivec2 &viewport)
    {
        if (mDrawingRects < 2)
        {
            mSumRefusedFor = glm::ivec3(0);
            return false;
        }
        // Built on the first frame that sums; a failure is recorded by
        // NeonPrograms and not tried again.
        if (!mPrograms.EnsureCombineProgram() || !mPrograms.EnsureBatchPrograms())
        {
            return false;
        }
        // Linear light needs half float. A rect whose buffer fell back to 8 bits
        // keeps that format until the context is replaced or the rect is gone.
        const NeonInstance *first = nullptr;
        int slot = 0;
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            if (!instance->WillDraw() || slot == NEON_BATCH_RECTS)
            {
                continue;
            }
            first = first ? first : instance.get();
            ++slot;
            if (!instance->GetScaledBuffer()->HoldsSubLevels())
            {
                logNotAdded("a rect's buffer fell back to 8 bits");
                mSum->Release();
                return false;
            }
        }
        if (!first)
        {
            return false;
        }
        const float scale = std::clamp(first->GetResolutionScale(), NeonGeometry::MIN_RESOLUTION_SCALE, 1.0f);
        const glm::ivec2 grid(NeonGeometry::GetScaledExtent(viewport.x, scale),
                              NeonGeometry::GetScaledExtent(viewport.y, scale));
        const glm::ivec3 wanted(grid, mDrawingRects);
        if (mSumRefusedFor == wanted)
        {
            return false;
        }
        mCombinedLive = true;
        if (!mSum->Reserve(grid) || !mCombined->Reserve(grid))
        {
            mSumRefusedFor = wanted;
            mSum->Release();
            logNotAdded("the sum of the rects' glows could not be allocated");
            return false;
        }
        mSumRefusedFor = glm::ivec3(0);
        return true;
    }

    void NeonRenderer::logNotAdded(const char *why)
    {
        if (!mLoggedNotAdded)
        {
            LOG_W("NeonRenderer: %s - the rects' glows are composited over each other rather than added.", why);
        }
        mLoggedNotAdded = true;
    }
}
