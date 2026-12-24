// NeonInstance::Render: the rect's composites on the caller's framebuffer -
// the opaque fill, then the blit and the edge ring (or the ring field's
// composite) - from what the offscreen stages in neon-instance-prepare.cpp
// left in mFrame.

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
        using namespace NeonGeometry;
        using namespace NeonDetail;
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
        // The offscreen phase for this frame, if nothing ran it - a host that
        // drives the renderer without EdgeLightingEffect, which runs every
        // layer's RenderOffscreen before any layer's Render.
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
            // --- Pass 2b / 2c: the blit and the edge ring. They cover
            // disjoint areas (SetupRingGeometry), so their order between
            // themselves does not matter for the result.
            //
            // ONE full-res transform, built here and handed to both. Their
            // partition holds only if the edges they share land on
            // bit-identical pixel positions, which takes the same vertex
            // floats (SetupRingGeometry), the same vertex stage (neon.vert's
            // invariant gl_Position) and the same uMVP. Two copies of one
            // expression gave the same bits too, until someone edited one
            // of them; a single matrix cannot drift. tools/neon-scale-check
            // `partition` tests the result.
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
}
