#include "instances-recovery.h"

#include "instances-common.h"
#include "gl/capture-util.h"
#include "gl/framebuffer.h"
#include "renderer/frame-context.h"
#include "renderer/neon/neon-renderer.h"

#include <cstdio>
#include <functional>
#include <vector>

namespace NeonScaleCheck
{
    using namespace InstancesCommon;

    namespace
    {
        const float RECOVERY_SCALE = 0.5f;

        /// The renderer with a history may already draw from a baked field where
        /// the fresh one shades its first frame directly: a level apart. A rect
        /// of the wrong config is tens of levels off.
        const int FIELD_LEVELS = 1;

        /// Run @p draw over a cleared frame-sized target and read it back.
        RGBA Capture(const std::function<void(const FrameContext &)> &draw)
        {
            OffscreenCapture capture;
            capture.Begin(FRAME_WIDTH, FRAME_HEIGHT);
            glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            FrameContext ctx;
            ctx.targetFbo = Framebuffer::GetBoundId();
            ctx.viewportSize = glm::ivec2(FRAME_WIDTH, FRAME_HEIGHT);
            draw(ctx);
            CaptureUtil::Image image;
            capture.Read(image);
            capture.End();
            return image.pixels;
        }

        /// A host that drives a NeonRenderer itself and changes the config
        /// between RenderOffscreen and Render: the frame is the new config's,
        /// as a renderer that never held the old one draws it. The rects the
        /// change removed must not be drawn, or read at all.
        bool ConfigBetweenPhases(int from, int to)
        {
            const Config before = MultiConfig(BuildRects(from, 0, RECOVERY_SCALE));
            const Config after = MultiConfig(BuildRects(to, 1, RECOVERY_SCALE));

            NeonRenderer changed;
            changed.OnConfigChanged(before);
            NeonRenderer fresh;
            fresh.OnConfigChanged(after);
            if (!changed.Initialize() || !fresh.Initialize())
            {
                std::printf("  FAIL %d to %d rects: a renderer did not initialise\n", from, to);
                return false;
            }
            const RGBA got = Capture(
                [&](const FrameContext &ctx)
                {
                    changed.Update(ctx);
                    changed.RenderOffscreen(ctx);
                    changed.OnConfigChanged(after);
                    changed.Render(ctx);
                });
            const RGBA owed = Capture(
                [&](const FrameContext &ctx)
                {
                    fresh.Update(ctx);
                    fresh.RenderOffscreen(ctx);
                    fresh.Render(ctx);
                });
            long differing = 0;
            const int worst = FrameDifference(got, owed, differing);
            std::printf("%s config changed between the phases, %d to %d rects: max %d, %ld px\n",
                        worst <= FIELD_LEVELS ? "  ok  " : "  FAIL", from, to, worst, differing);
            std::fflush(stdout);
            return worst <= FIELD_LEVELS;
        }
    } // namespace

    int RecoveryCases()
    {
        int failed = 0;
        const int counts[][2] = {{6, 2}, {4, 1}, {2, 1}, {2, 4}, {3, 3}, {1, 2}};
        for (const auto &count : counts)
        {
            failed += ConfigBetweenPhases(count[0], count[1]) ? 0 : 1;
        }
        return failed;
    }
} // namespace NeonScaleCheck
