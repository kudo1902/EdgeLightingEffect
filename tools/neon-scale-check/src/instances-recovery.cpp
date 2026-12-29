#include "instances-recovery.h"

#include "instances-common.h"
#include "buffer/shared-buffer.h"
#include "gl/capture-util.h"
#include "gl/framebuffer.h"
#include "renderer/frame-context.h"
#include "renderer/neon/neon-renderer.h"

#include <cstdio>
#include <functional>
#include <memory>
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
        /// How many RGBA16F allocations the refuser below still refuses; -1 for
        /// every one.
        int gRefusals = 0;

        bool RefuseHalfFloat(GLint internalFormat)
        {
            if (internalFormat != GL_RGBA16F || gRefusals == 0)
            {
                return false;
            }
            gRefusals -= gRefusals > 0 ? 1 : 0;
            return true;
        }

        /// The several-rects frame of one viewport, two ways: the glows added (an
        /// effect that never saw a refusal) and composited over each other (each
        /// rect's own effect drawn in turn).
        typedef struct Expected
        {
            RGBA added;
            RGBA over;
        } Expected;

        Expected ExpectedFrames(const std::vector<RectSpec> &rects, const glm::ivec2 &size)
        {
            Expected e;
            EdgeLightingEffect sum;
            CreateWithBypass(sum, 0);
            sum.SetConfig(MultiConfig(rects));
            sum.Update(DT);
            e.added = RenderInTurn({&sum}, size.x, size.y);
            std::vector<std::unique_ptr<EdgeLightingEffect>> singles;
            std::vector<EdgeLightingEffect *> inTurn;
            for (size_t i = 0; i < rects.size(); ++i)
            {
                singles.emplace_back(new EdgeLightingEffect());
                CreateWithBypass(*singles.back(), 0);
                singles.back()->SetConfig(SingleConfig(rects, i));
                singles.back()->Update(DT);
                inTurn.push_back(singles.back().get());
            }
            e.over = RenderInTurn(inTurn, size.x, size.y);
            return e;
        }

        /// One frame of @p effect at @p size, judged against @p owed.
        bool ExpectFrame(EdgeLightingEffect &effect, const glm::ivec2 &size, const RGBA &owed, const char *what)
        {
            effect.Update(DT);
            long differing = 0;
            const int worst = FrameDifference(RenderInTurn({&effect}, size.x, size.y), owed, differing);
            const bool ok = worst <= FIELD_LEVELS;
            std::printf("%s %s: max %d, %ld px\n", ok ? "  ok  " : "  FAIL", what, worst, differing);
            std::fflush(stdout);
            return ok;
        }

        /// The sum's buffer is refused once, for a moment (out of memory): that
        /// very frame composites the glows over each other, whole, and they add
        /// again as soon as the size or the number of rects changes.
        int SumRefusedOnce()
        {
            const glm::ivec2 size(FRAME_WIDTH, FRAME_HEIGHT);
            const glm::ivec2 smaller(FRAME_WIDTH - 160, FRAME_HEIGHT - 80);
            const std::vector<RectSpec> two = BuildRects(2, 1, RECOVERY_SCALE);
            const std::vector<RectSpec> three = BuildRects(3, 1, RECOVERY_SCALE);
            const Expected at = ExpectedFrames(two, size);
            const Expected resized = ExpectedFrames(two, smaller);
            const Expected more = ExpectedFrames(three, size);
            long differing = 0;
            int failed = 0;
            if (FrameDifference(at.added, at.over, differing) <= FIELD_LEVELS)
            {
                std::printf("  FAIL the added and the over-composited frame are the same: the cases below prove nothing\n");
                ++failed;
            }

            EdgeLightingEffect effect;
            CreateWithBypass(effect, 0);
            effect.SetConfig(MultiConfig(two));
            SharedBuffer::SetFormatRefuser(RefuseHalfFloat);
            gRefusals = 1;
            failed += ExpectFrame(effect, size, at.over, "the sum refused: composited over, in the same frame") ? 0 : 1;
            failed += gRefusals == 0 ? 0 : 1;
            failed += ExpectFrame(effect, size, at.over, "nothing changed: not tried again") ? 0 : 1;
            failed += ExpectFrame(effect, smaller, resized.added, "a new viewport size: they add") ? 0 : 1;

            gRefusals = 1;
            failed += ExpectFrame(effect, size, at.over, "refused again at the first size") ? 0 : 1;
            effect.SetConfig(MultiConfig(three));
            failed += ExpectFrame(effect, size, more.added, "a third rect: they add") ? 0 : 1;
            SharedBuffer::SetFormatRefuser(nullptr);
            return failed;
        }

        /// A driver with no half float at all: composited over from the first
        /// frame, with no frame in between that lacks the glow.
        int NoHalfFloat()
        {
            const glm::ivec2 size(FRAME_WIDTH, FRAME_HEIGHT);
            const std::vector<RectSpec> two = BuildRects(2, 1, RECOVERY_SCALE);
            SharedBuffer::SetFormatRefuser(RefuseHalfFloat);
            gRefusals = -1;
            int failed = 0;
            {
                const Expected at = ExpectedFrames(two, size);
                EdgeLightingEffect effect;
                CreateWithBypass(effect, 0);
                effect.SetConfig(MultiConfig(two));
                failed += ExpectFrame(effect, size, at.over, "no half float: the first frame") ? 0 : 1;
                failed += ExpectFrame(effect, size, at.over, "no half float: the second") ? 0 : 1;
            }
            SharedBuffer::SetFormatRefuser(nullptr);
            gRefusals = 0;
            return failed;
        }

        /// A static rect added after a while with no rect at all is the one a
        /// fresh effect draws: the empty group must not have turned its hue.
        int StaticRectAfterEmptyGroup()
        {
            const int emptyFrames = 60;
            const glm::ivec2 size(FRAME_WIDTH, FRAME_HEIGHT);
            std::vector<RectSpec> one = BuildRects(1, 0, RECOVERY_SCALE);
            one[0].neon.hueRotationRate = 0.0f;
            const Config config = MultiConfig(one);
            Config empty = config;
            empty.neon.rects.clear();

            EdgeLightingEffect fresh;
            CreateWithBypass(fresh, 0);
            fresh.SetConfig(config);
            fresh.Update(DT);
            const RGBA owed = RenderInTurn({&fresh}, size.x, size.y);

            EdgeLightingEffect effect;
            CreateWithBypass(effect, 0);
            effect.SetConfig(config);
            int failed = ExpectFrame(effect, size, owed, "a static rect, before") ? 0 : 1;
            effect.SetConfig(empty);
            for (int f = 0; f < emptyFrames; ++f)
            {
                effect.Update(DT);
                RenderInTurn({&effect}, size.x, size.y);
            }
            effect.SetConfig(config);
            failed += ExpectFrame(effect, size, owed, "the same static rect, after 60 frames with no rect") ? 0 : 1;
            return failed;
        }
    } // namespace

    int RecoveryCases()
    {
        int failed = SumRefusedOnce() + NoHalfFloat() + StaticRectAfterEmptyGroup();
        const int counts[][2] = {{6, 2}, {4, 1}, {2, 1}, {2, 4}, {3, 3}, {1, 2}};
        for (const auto &count : counts)
        {
            failed += ConfigBetweenPhases(count[0], count[1]) ? 0 : 1;
        }
        return failed;
    }
} // namespace NeonScaleCheck
