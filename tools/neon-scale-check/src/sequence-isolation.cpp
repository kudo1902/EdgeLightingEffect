#include "sequence-steps.h"

#include "config-shapes.h"
#include "harness.h"
#include "pass-recorder.h"
#include "scenes.h"

#include <algorithm>
#include <cstdio>
#include <vector>

namespace NeonScaleCheck
{
    namespace
    {
        /// The offscreen passes of one frame, by name: the passes a rect
        /// that moved nothing must not draw.
        int OffscreenDraws(const std::vector<NeonTools::DrawRecord> &draws)
        {
            int n = 0;
            for (const NeonTools::DrawRecord &d : draws)
            {
                switch (d.kind)
                {
                    case NeonTools::PassKind::P0:
                    case NeonTools::PassKind::P0B:
                    case NeonTools::PassKind::P0S:
                    case NeonTools::PassKind::P0F:
                    case NeonTools::PassKind::P1A:
                    case NeonTools::PassKind::P1B:
                    case NeonTools::PassKind::P1F:
                    case NeonTools::PassKind::P1C:
                    {
                        ++n;
                        break;
                    }
                    default:
                    {
                        break;
                    }
                }
            }
            return n;
        }

        int CountKind(const std::vector<NeonTools::DrawRecord> &draws, NeonTools::PassKind kind)
        {
            return int(std::count_if(draws.begin(), draws.end(),
                                     [kind](const NeonTools::DrawRecord &d) { return d.kind == kind; }));
        }

        bool Contains(const glm::ivec4 &outer, const glm::ivec4 &inner)
        {
            return inner.x >= outer.x && inner.y >= outer.y && inner.z <= outer.z && inner.w <= outer.w;
        }

        /// The window the sum drew the LAST rect's buffer in: the sum adds the
        /// windows in rect order, each under a viewport that is the window
        /// itself. Zero when no window was drawn.
        glm::ivec4 LastSummedWindow(const std::vector<NeonTools::DrawRecord> &draws)
        {
            glm::ivec4 window(0);
            for (const NeonTools::DrawRecord &d : draws)
            {
                if (d.kind == NeonTools::PassKind::PCOMBINE)
                {
                    window = glm::ivec4(d.viewport.x, d.viewport.y, d.viewport.x + d.viewport.z,
                                        d.viewport.y + d.viewport.w);
                }
            }
            return window;
        }
    }

    /// Per-rect isolation, asserted from the draws themselves: a still rect
    /// 0 under a moving rect 1 draws NONE of the offscreen passes (emission,
    /// coverage tables, gather, shading, field bakes) that a renderer holding
    /// rect 1 alone does not - the two effects' counts per frame must be
    /// equal, and the sum's resolve writes only inside rect 1's old and new
    /// windows: what rect 0 alone covers keeps its texels. A control frame,
    /// where rect 0 moves too, must draw more and resolve further, or
    /// neither check could see what it is there to see. Returns the
    /// failures.
    int RectIsolationCheck()
    {
        NeonTools::PassRecorder::Install();
        NeonTools::PassRecorder::SetReadback(false);
        auto rect = [](int scene, float x, float y, float w, float h)
        {
            Config c = BaseConfig();
            SCENES[scene].apply(c);
            c.shapes[0].geometry.position = glm::vec2(x, y);
            c.shapes[0].geometry.width = w;
            c.shapes[0].geometry.height = h;
            c.neon.resolutionScale = 0.5f;
            return c;
        };
        Config still = rect(9, 120.0f, 100.0f, 560.0f, 320.0f); // the arcs scene: tables, gather, all of it
        Config mover = rect(10, 420.0f, 260.0f, 520.0f, 300.0f); // the segments scene
        EdgeLightingEffect both;
        CreateEffect(both);
        EdgeLightingEffect alone;
        CreateEffect(alone);
        int failures = 0;
        int compared = 0;
        int control = 0;
        const int FRAMES = 20;
        const int FIRST_COMPARED = 8;
        const int CONTROL_FRAME = 16;
        glm::ivec4 previousWindow(0);
        for (int f = 0; f < FRAMES; ++f)
        {
            mover.shapes[0].geometry.position += glm::vec2(3.7f, 1.3f);
            SegmentBoost &seg = mover.neon.rects[0].segmentBoosts[0];
            seg.position = seg.position + 0.013f - std::floor(seg.position + 0.013f);
            Config first = still;
            if (f >= CONTROL_FRAME)
            {
                first.neon.rects[0].arcs[0].length = 0.2f + 0.01f * float(f);
            }
            Config multi = first;
            ToolShapes::AddRectOnShape(multi, mover.neon.rects[0], mover.shapes[0]);
            both.SetConfig(multi);
            both.Update(SEQUENCE_DT);
            alone.SetConfig(mover);
            alone.Update(SEQUENCE_DT);
            const std::vector<NeonTools::DrawRecord> draws = RecordDraws(both);
            const int a = OffscreenDraws(draws);
            const int b = OffscreenDraws(RecordDraws(alone));
            const glm::ivec4 window = LastSummedWindow(draws);
            const glm::ivec4 moved(glm::min(glm::ivec2(window), glm::ivec2(previousWindow)),
                                   glm::max(glm::ivec2(window.z, window.w),
                                            glm::ivec2(previousWindow.z, previousWindow.w)));
            previousWindow = window;
            if (f < FIRST_COMPARED)
            {
                continue;
            }
            int resolves = 0;
            int outside = 0;
            for (const NeonTools::DrawRecord &d : draws)
            {
                if (d.kind == NeonTools::PassKind::PRESOLVE)
                {
                    ++resolves;
                    outside += Contains(moved, d.clip) ? 0 : 1;
                }
            }
            if (resolves == 0 || (f < CONTROL_FRAME ? outside > 0 : outside == 0))
            {
                ++failures;
                std::printf("  isolation%s frame %d: %d resolve draw(s), %d reaching outside rect 1's windows "
                            "(%d %d %d %d)\n",
                            f < CONTROL_FRAME ? "" : " control", f, resolves, outside, moved.x, moved.y, moved.z,
                            moved.w);
            }
            if (f < CONTROL_FRAME)
            {
                ++compared;
                if (a != b || b == 0)
                {
                    ++failures;
                    std::printf("  isolation frame %d: %d offscreen draws with a still rect 0, %d for rect 1 alone%s\n",
                                f, a, b, b == 0 ? " (rect 1 drew nothing: the check sees nothing)" : "");
                }
            }
            else
            {
                ++control;
                if (a <= b)
                {
                    ++failures;
                    std::printf("  isolation control frame %d: rect 0 moved but drew %d offscreen passes against %d - the count cannot see it\n",
                                f, a, b);
                }
            }
        }
        NeonTools::PassRecorder::Release();
        std::printf("rect isolation: %d frame(s) with only rect 1 moving compared with rect 1 alone, "
                    "%d control frame(s) with rect 0 moving too; %d failure(s)\n",
                    compared, control, failures);
        return failures;
    }

    /// A still rect's crossing tiles are redrawn only for what it reads:
    /// rect 1 crosses rect 0 and holds still, so every tile is its own
    /// (rect 0, the lowest, has none) and animating rect 0's intensity and
    /// hue - which rect 1's light does not read - must draw no tile. Three
    /// rects too: rect 2 animating leaves rect 1's tiles alone. A control
    /// frame animating the tiled rect itself must draw tiles. Returns the
    /// failures.
    int TileIsolationCheck()
    {
        NeonTools::PassRecorder::Install();
        NeonTools::PassRecorder::SetReadback(false);
        auto rect = [](int scene, float x, float y, float w, float h)
        {
            Config c = BaseConfig();
            SCENES[scene].apply(c);
            c.shapes[0].geometry.position = glm::vec2(x, y);
            c.shapes[0].geometry.width = w;
            c.shapes[0].geometry.height = h;
            c.neon.resolutionScale = 0.5f;
            c.neon.rects[0].hueRotationRate = 0.0f;
            return c;
        };
        const Config first = rect(9, 120.0f, 100.0f, 560.0f, 320.0f);
        const Config second = rect(10, 420.0f, 260.0f, 520.0f, 300.0f);
        // Beside them: crosses neither, so its tiles are none.
        const Config apart = rect(9, 40.0f, 460.0f, 200.0f, 90.0f);
        int failures = 0;
        int compared = 0;
        int control = 0;
        const int FRAMES = 24;
        const int FIRST_COMPARED = 8;
        const int CONTROL_FRAME = 18;
        for (const bool three : {false, true})
        {
            EdgeLightingEffect effect;
            CreateEffect(effect);
            for (int f = 0; f < FRAMES; ++f)
            {
                Config multi = first;
                ToolShapes::AddRectOnShape(multi, second.neon.rects[0], second.shapes[0]);
                if (three)
                {
                    ToolShapes::AddRectOnShape(multi, apart.neon.rects[0], apart.shapes[0]);
                }
                // The animated rect: the one that is not the tiled rect 1.
                NeonRectConfig &animated = multi.neon.rects[three ? 2 : 0];
                animated.intensity *= 1.0f - 0.02f * float(f);
                animated.hueRotationRate = 0.25f;
                if (f >= CONTROL_FRAME)
                {
                    multi.neon.rects[1].intensity *= 1.0f - 0.02f * float(f);
                }
                effect.SetConfig(multi);
                effect.Update(SEQUENCE_DT);
                const std::vector<NeonTools::DrawRecord> draws = RecordDraws(effect);
                if (f < FIRST_COMPARED)
                {
                    continue;
                }
                const int tiles = CountKind(draws, NeonTools::PassKind::PTILE);
                const bool isControl = f >= CONTROL_FRAME;
                ++(isControl ? control : compared);
                if (isControl ? tiles == 0 : (tiles != 0 || CountKind(draws, NeonTools::PassKind::PRESOLVE) == 0))
                {
                    ++failures;
                    std::printf("  tiles%s, %d rects, frame %d: %d tile draw(s), %d resolve(s)\n",
                                isControl ? " control" : "", three ? 3 : 2, f, tiles,
                                CountKind(draws, NeonTools::PassKind::PRESOLVE));
                }
            }
        }
        NeonTools::PassRecorder::Release();
        std::printf("tile isolation: %d frame(s) animating a rect the tiled one does not read, %d control "
                    "frame(s) animating the tiled one; %d failure(s)\n",
                    compared, control, failures);
        return failures;
    }
}
