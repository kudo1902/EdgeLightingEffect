#include "renderer/neon/neon-passes.h"
#include "renderer/neon/neon-batch-cells.h"
#include "renderer/neon/neon-formats.h"
#include "renderer/neon/neon-rect-block.h"
#include "renderer/neon/neon-tuning.h"
#include "renderer/neon/mesh-upload.h"
#include "renderer/neon/neon-geometry.h"
#include "renderer/neon/neon-glow-cover-layout.h"
#include "util/geometry-utils.h"
#include "gl/gl-utils.h"
#include "util/log-util.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>

namespace EdgeLighting
{
    namespace
    {
        using namespace NeonGeometry;
        using namespace NeonDetail;
    }

    namespace NeonPasses
    {
        void FillBatchRect(const NeonRectState &inst, NeonBatchRect &out)
        {
            const InstanceConfig &config = inst.mCurrentConfig;
            const glm::ivec2 viewport = inst.mFrame.viewport;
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
            out.uvMap = glm::vec4(inst.mFrame.scaledUV.scale, inst.mFrame.scaledUV.offset);
            out.bandOuter = NeonBatchCells::Snap(box(inst.mBlitBounds.outer));
            out.bandHole = NeonBatchCells::Snap(box(inst.mBlitBounds.hole));
            out.ringOuter = NeonBatchCells::Snap(box(inst.mRingMesh.count > 0 ? inst.mRingBounds.outer : glm::vec2(0.0f)));
            out.ringHole = NeonBatchCells::Snap(box(inst.mRingBounds.hole));
        }

        void RenderFill(NeonRectState &inst, const FrameContext &ctx)
        {
            inst.mGL = ctx.glState;
            const InstanceConfig &config = inst.mCurrentConfig;
            if (config.neon.enable && config.neon.opaqueMode != OpaqueMode::NONE)
            {
                ApplyCompositeState(inst);
                RenderFillPass(inst, ctx, config);
            }
        }

        void RenderBatchRing(NeonRectState &inst, const FrameContext &ctx, int self)
        {
            inst.mGL = ctx.glState;
            if (inst.mBatchRingMesh.count == 0 || inst.mRingMesh.count == 0)
            {
                return;
            }
            const InstanceConfig &config = inst.mCurrentConfig;
            const glm::ivec2 viewport = ctx.viewportSize;
            const glm::vec2 centre(config.geometry.position.x + config.geometry.width * 0.5f,
                                   static_cast<float>(viewport.y) - config.geometry.position.y -
                                       config.geometry.height * 0.5f);
            const glm::mat4 mvp = glm::ortho(0.0f, static_cast<float>(viewport.x), 0.0f, static_cast<float>(viewport.y),
                                             -1.0f, 1.0f) *
                                  glm::translate(glm::mat4(1.0f), glm::vec3(centre, 0.0f));
            ApplyCompositeState(inst);
            if (inst.mFrame.ringField.use)
            {
                const RingFieldLayout &layout = inst.mRingField.layout;
                NeonUniforms::BatchRingField &u = inst.mPrograms.batchRingFieldUniforms;
                inst.mPrograms.batchRingField.Use();
                u.mvp.Set(mvp);
                u.viewportOrigin.Set(glm::vec2(ctx.viewportOrigin));
                inst.mRingField.buffer.BindTexture(7);
                u.field.Set(7);
                u.ringLo.Set(layout.origin);
                u.ringHole.Set(glm::vec4(layout.hole));
                u.ringRows.Set(glm::vec2(layout.rows));
                u.fieldGain.Set(inst.mFrame.ringField.gain);
                u.fieldSegments.Set(config.neon.segmentBoosts.empty() ? 0 : 1);
                BindGatherBuffer(inst, u.gather, inst.mFrame.gatherUVFull);
                u.self.Set(self);
                for (int k = 0; k < NEON_BATCH_RECTS; ++k)
                {
                    u.windows.window[k].Set(NeonDetail::BATCH_WINDOW_UNIT + k);
                }
                u.tileAtlas.Set(NeonDetail::BATCH_TILE_UNIT);
                inst.mBatchRingMesh.Draw();
                inst.mPrograms.batchRingField.Unuse();
                return;
            }
            BindLightBlocks(inst);
            NeonUniforms::BatchRing &u = inst.mPrograms.batchRingUniforms;
            inst.mPrograms.batchRing.Use();
            UploadNeonUniforms(inst, u.shade, inst.mRectBlocks.ring, mvp, 1.0f, inst.mFrame.huePhase,
                               inst.mRingLimits, false, config);
            u.shade.viewportOrigin.Set(glm::vec2(ctx.viewportOrigin));
            BindGatherBuffer(inst, u.shade.gather, inst.mFrame.gatherUVFull);
            u.self.Set(self);
            for (int k = 0; k < NEON_BATCH_RECTS; ++k)
            {
                u.windows.window[k].Set(NeonDetail::BATCH_WINDOW_UNIT + k);
            }
            u.tileAtlas.Set(NeonDetail::BATCH_TILE_UNIT);
            inst.mBatchRingMesh.Draw();
            inst.mPrograms.batchRing.Unuse();
        }

        bool RenderBatchTiles(NeonRectState &inst, const NeonBatchBlockData &block, int self)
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
            const InstanceConfig &config = inst.mCurrentConfig;
            const glm::ivec2 viewport = inst.mFrame.viewport;
            if (!UploadFrameVertices(inst, inst.mBatchTileMesh, viewport, vertices))
            {
                return false;
            }
            const glm::vec2 centre = inst.frameCentre(viewport);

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
                    inst.mBatchTileMesh.vertexArray.DrawArrays(GL_TRIANGLES, 6, 6 * i);
                }
            };

            if (inst.mFrame.ringField.use)
            {
                const RingFieldLayout &layout = inst.mRingField.layout;
                NeonUniforms::BatchTileField &u = inst.mPrograms.batchTileFieldUniforms;
                inst.mPrograms.batchTileField.Use();
                inst.mRingField.buffer.BindTexture(7);
                u.field.Set(7);
                u.ringLo.Set(layout.origin);
                u.ringHole.Set(glm::vec4(layout.hole));
                u.ringRows.Set(glm::vec2(layout.rows));
                u.fieldGain.Set(inst.mFrame.ringField.gain);
                u.fieldSegments.Set(config.neon.segmentBoosts.empty() ? 0 : 1);
                BindGatherBuffer(inst, u.gather, inst.mFrame.gatherUVFull);
                u.ceiling.Set(static_cast<float>(NEON_LINEAR_MAX));
                draw(u.mvp);
                inst.mPrograms.batchTileField.Unuse();
                return true;
            }
            BindLightBlocks(inst);
            NeonUniforms::BatchTile &u = inst.mPrograms.batchTileUniforms;
            inst.mPrograms.batchTile.Use();
            UploadNeonUniforms(inst, u.shade, inst.mRectBlocks.ring, glm::mat4(1.0f), 1.0f, inst.mFrame.huePhase,
                               inst.mRingLimits, false,
                               config);
            BindGatherBuffer(inst, u.shade.gather, inst.mFrame.gatherUVFull);
            u.ceiling.Set(static_cast<float>(NEON_LINEAR_MAX));
            draw(u.shade.mvp);
            inst.mPrograms.batchTile.Unuse();
            return true;
        }

        bool AreBatchTilesCurrent(NeonRectState &inst, const NeonBatchBlockData &block, int self,
                                  const Framebuffer &atlas)
        {
            return inst.mTileCache.Hit(inst.makeTileKey(block, self, atlas), inst.bypasses(NeonBypass::TILE_REUSE));
        }

        void CommitBatchTiles(NeonRectState &inst, const NeonBatchBlockData &block, int self, const Framebuffer &atlas)
        {
            inst.mTileCache.Commit(inst.makeTileKey(block, self, atlas), true);
        }

        void RenderBatchPlain(NeonRectState &inst, const FrameContext &ctx, const std::vector<float> &vertices,
                              const SharedBuffer &sum)
        {
            inst.mGL = ctx.glState;
            if (!UploadFrameVertices(inst, inst.mBatchPlainMesh, ctx.viewportSize, vertices))
            {
                return;
            }
            const InstanceConfig &config = inst.mCurrentConfig;
            const glm::vec2 centre = inst.frameCentre(ctx.viewportSize);
            ApplyCompositeState(inst);
            // This rect's own blit, mask and all, of the summed buffer.
            RenderBlitPass(inst, inst.frameMVP(ctx.viewportSize), centre, inst.mFrame.gridUV, ctx.viewportOrigin,
                           config, sum,
                           inst.mBatchPlainMesh);
        }

        void RenderBatchMixed(NeonRectState &inst, const FrameContext &ctx, const std::vector<float> &vertices)
        {
            inst.mGL = ctx.glState;
            if (!UploadFrameVertices(inst, inst.mBatchMixedMesh, ctx.viewportSize, vertices))
            {
                return;
            }
            ApplyCompositeState(inst);
            NeonUniforms::BatchBlit &u = inst.mPrograms.batchBlitUniforms;
            inst.mPrograms.batchBlit.Use();
            u.mvp.Set(inst.frameMVP(ctx.viewportSize));
            u.viewportOrigin.Set(glm::vec2(ctx.viewportOrigin));
            for (int k = 0; k < NEON_BATCH_RECTS; ++k)
            {
                u.windows.window[k].Set(NeonDetail::BATCH_WINDOW_UNIT + k);
            }
            inst.mBatchMixedMesh.Draw();
            inst.mPrograms.batchBlit.Unuse();
        }

        bool UploadFrameVertices(NeonRectState &inst, Mesh &mesh, const glm::ivec2 &viewport,
                                 const std::vector<float> &vertices)
        {
            const glm::vec2 centre = inst.frameCentre(viewport);
            inst.mScratchVertices.clear();
            for (size_t i = 0; i + 1 < vertices.size(); i += 2)
            {
                inst.mScratchVertices.push_back(vertices[i] - centre.x);
                inst.mScratchVertices.push_back(vertices[i + 1] - centre.y);
            }
            mesh.Upload(inst.mScratchVertices.data(), inst.mScratchVertices.size());
            return mesh.count > 0;
        }
    }
}
