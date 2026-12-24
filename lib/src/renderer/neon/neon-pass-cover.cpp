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
        void RenderGlowCoverPass(NeonRectState &inst, const FrameContext &ctx, const InstanceConfig &config)
        {
            // Hand back the framebuffer and viewport from @p ctx, and keep a
            // host scissor off the table's texels - both for the reasons
            // DrawEmissionSlice gives. Each group below applies its own colour
            // mask, so the host's is neither read nor put back.
            inst.mGL->Apply(PipelineState::Opaque());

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
            const GlowCoverLayout &layout = inst.mGlowCover.layout;
            const glm::vec2 split = GetGlowCoverSplit(config, layout);
            inst.mGlowCover.split = split;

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
                    inst.mPrograms.fullscreenVertexArray.DrawArrays(GL_TRIANGLES, 6);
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
                        glm::translate(glm::mat4(1.0f), glm::vec3((x0 + x1) / width - 1.0f,
                                       (y0 + y1) / height - 1.0f, 0.0f)) *
                        glm::scale(glm::mat4(1.0f), glm::vec3((x1 - x0) / width, (y1 - y0) / height, 1.0f));
                    mvpUniform.Set(rect);
                    inst.mPrograms.fullscreenVertexArray.DrawArrays(GL_TRIANGLES, 6);
                }
            };

            // --- P0b: the main table. Binds the FBO and sets the viewport to the
            // table; no clear, the quads cover every texel they mean to write.
            inst.mGlowCover.buffer.Bind();
            inst.mPrograms.glowCover.Use();
            inst.mPrograms.glowCoverUniforms.headFeather.Set(static_cast<float>(HEAD_FEATHER_PX) / perimeter);
            inst.mPrograms.glowCoverUniforms.tailFeather.Set(static_cast<float>(TAIL_FEATHER_PX) / perimeter);
            inst.mPrograms.glowCoverUniforms.haloWidth.Set(haloWidth / perimeter);
            inst.mPrograms.glowCoverUniforms.bloomWidth.Set(bloomWidth / perimeter);
            inst.mPrograms.glowCoverUniforms.straightSize.Set(straights / perimeter);
            inst.mPrograms.glowCoverUniforms.radius.Set(radius / perimeter);
            inst.mPrograms.glowCoverUniforms.winding.Set(static_cast<int>(config.geometry.winding));
            inst.mPrograms.glowCoverUniforms.glowCoverSplit.Set(split);
            inst.mPrograms.glowCoverUniforms.glowCoverLayout.Set(layout.AsUniform());
            inst.mPrograms.glowCoverUniforms.bakeTarget.Set(0);

            // Per light type: a piece only the arcs dirtied integrates the arcs and
            // writes .r / .g alone, a piece only the segments dirtied .b / .a alone
            // - the channels left alone already hold what a full bake would write,
            // since each kind's depend on that kind and the geometry only. The
            // colour mask is the host's state, so it is put back. With a segment
            // table, the segments are not baked here at all: passes 0s and 0f
            // below write .b / .a.
            const uint32_t arcs = inst.mGlowCover.dirtyArcPieces;
            const uint32_t segments = inst.mGlowCover.dirtySegmentPieces;
            const bool viaSegmentTable = !inst.mGlowCover.segDirect;
            // The table changes iff some piece is dirty: the direct groups cover
            // arcs | segments, the arcs-only group arcs, and the segment table and
            // its fill (P0s, P0f) run for non-zero segments alone. Marked before
            // the first draw; two zero masks draw nothing and must not move it.
            if ((arcs | segments) != 0)
            {
                inst.mGlowCover.produced.MarkDrawn();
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
                inst.mPrograms.glowCoverUniforms.bakeArcs.Set(group.arcs ? 1 : 0);
                inst.mPrograms.glowCoverUniforms.bakeSegments.Set(group.segments ? 1 : 0);
                inst.mGL->Apply(PipelineState::Opaque().WithMask(group.arcs, group.arcs, group.segments,
                                group.segments));
                drawPieces(inst.mPrograms.glowCoverUniforms.mvp, group.pieces, layout, split);
            }

            if (viaSegmentTable && segments != 0)
            {
                // --- P0s: the dirty segment pieces into the segment table, at its
                // own layout and split - the same program and integrals, the
                // segments' two channels on .r / .g (uBakeTarget 1).
                const GlowCoverLayout &segLayout = inst.mGlowCover.segLayout;
                const glm::vec2 segSplit = GetGlowCoverSplit(config, segLayout);
                inst.mGlowCover.segSplit = segSplit;
                inst.mGlowCover.segBuffer.Bind();
                inst.mPrograms.glowCoverUniforms.glowCoverSplit.Set(segSplit);
                inst.mPrograms.glowCoverUniforms.glowCoverLayout.Set(segLayout.AsUniform());
                inst.mPrograms.glowCoverUniforms.bakeTarget.Set(1);
                inst.mPrograms.glowCoverUniforms.bakeArcs.Set(0);
                inst.mPrograms.glowCoverUniforms.bakeSegments.Set(1);
                inst.mGL->Apply(PipelineState::Opaque());
                drawPieces(inst.mPrograms.glowCoverUniforms.mvp, segments, segLayout, segSplit);
                inst.mPrograms.glowCover.Unuse();

                // --- P0f: the same pieces of the main table, .b / .a only, copied
                // from the segment table through both layouts.
                inst.mGlowCover.buffer.Bind();
                inst.mPrograms.glowCoverFill.Use();
                inst.mGlowCover.segBuffer.BindTexture(0);
                inst.mPrograms.glowCoverFillUniforms.segCover.Set(0);
                inst.mPrograms.glowCoverFillUniforms.glowCoverLayout.Set(layout.AsUniform());
                inst.mPrograms.glowCoverFillUniforms.glowCoverSplit.Set(split);
                inst.mPrograms.glowCoverFillUniforms.segCoverLayout.Set(segLayout.AsUniform());
                inst.mPrograms.glowCoverFillUniforms.segCoverSplit.Set(segSplit);
                inst.mPrograms.glowCoverFillUniforms.haloWidth.Set(haloWidth / perimeter);
                inst.mPrograms.glowCoverFillUniforms.straightSize.Set(straights / perimeter);
                inst.mPrograms.glowCoverFillUniforms.radius.Set(radius / perimeter);
                inst.mGL->Apply(PipelineState::Opaque().WithMask(false, false, true, true));
                drawPieces(inst.mPrograms.glowCoverFillUniforms.mvp, segments, layout, split);
                inst.mPrograms.glowCoverFill.Unuse();
            }
            else
            {
                inst.mPrograms.glowCover.Unuse();
            }

            // Stays although RenderOffscreen restores after its passes: a pass
            // that returns early on a failure never reaches that one.
            RestoreTarget(ctx);
            inst.mGlowCover.dirtyArcPieces = 0;
            inst.mGlowCover.dirtySegmentPieces = 0;
        }
    }
}
