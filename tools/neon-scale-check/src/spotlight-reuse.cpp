#include "spotlight-reuse.h"

#include "harness.h"
#include "scenes.h"

#include "gl/gl-header.h"
#include "renderer/base-renderer.h"
#include "core/shared-buffer.h"
#include "util/capture-util.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace NeonScaleCheck
{
    namespace
    {
        const float DT = 1.0f / 60.0f;

        typedef struct SpotStep
        {
            Config config;
            glm::ivec2 viewport{1280, 720};
            std::string events;
        } SpotStep;

        /// Five lamps along the top, fanned, over a dark frame.
        Config SpotBaseConfig()
        {
            Config c = BaseConfig();
            c.neon.enable = false;
            c.spotlight.enable = true;
            c.spotlight.resolutionScale = 0.5f;
            c.spotlight.lamps.clear();
            for (int i = 0; i < 5; ++i)
            {
                SpotLight lamp;
                lamp.position = glm::vec2(200.0f + 220.0f * float(i), 40.0f);
                lamp.angle = 60.0f + 15.0f * float(i);
                lamp.tint = glm::vec3(1.0f - 0.15f * float(i), 0.8f, 0.5f + 0.12f * float(i));
                c.spotlight.lamps.push_back(lamp);
            }
            c.spotlight.clipArea.position = glm::vec2(300.0f, 150.0f);
            c.spotlight.clipArea.width = 600.0f;
            c.spotlight.clipArea.height = 400.0f;
            c.spotlight.clipArea.cornerRadius = 30.0f;
            return c;
        }

        std::vector<SpotStep> BuildScript()
        {
            std::vector<SpotStep> steps;
            SpotStep s;
            s.config = SpotBaseConfig();
            auto push = [&](const char *events, int count)
            {
                for (int i = 0; i < count; ++i)
                {
                    s.events = i == 0 ? events : "hold";
                    steps.push_back(s);
                }
            };
            const float SCALES[] = {1.0f, 0.5f, 0.25f, 0.125f};
            for (float scale : SCALES)
            {
                s.config.spotlight.resolutionScale = scale;
                push("scale", 3);
            }
            s.config.spotlight.resolutionScale = 0.5f;
            push("scale-0.5", 3);
            for (int i = 0; i < 4; ++i)
            {
                s.config.spotlight.lamps[1].position += glm::vec2(9.0f, 4.5f);
                push("lamp-move", 1);
            }
            push("still", 3);
            s.config.spotlight.lamps[2].intensity = 0.6f;
            push("intensity", 2);
            s.config.spotlight.lamps[3].tint = glm::vec3(0.3f, 0.9f, 1.0f);
            push("tint", 2);
            s.viewport = glm::ivec2(1023, 577);
            push("viewport", 3);
            s.viewport = glm::ivec2(1280, 720);
            push("viewport-back", 3);
            // A clipped lamp pins the scale to 1.0; unclipped it returns to 0.5.
            s.config.spotlight.lamps[0].clipped = true;
            push("clip-on", 3);
            s.config.spotlight.lamps[0].clipped = false;
            push("clip-off", 3);
            s.config.spotlight.enable = false;
            push("layer-off", 2);
            s.config.spotlight.enable = true;
            push("layer-on", 3);
            SpotLight extra;
            extra.position = glm::vec2(640.0f, 700.0f);
            extra.angle = 270.0f;
            s.config.spotlight.lamps.push_back(extra);
            push("lamp-added", 3);
            s.config.spotlight.resolutionScale = 0.25f;
            push("scale-0.25", 3);
            s.config.spotlight.resolutionScale = 1.0f;
            push("scale-1.0", 2);
            s.config.spotlight.resolutionScale = 0.5f;
            push("scale-0.5", 3);
            return steps;
        }

        uint64_t Fnv1a(const RGBA &pixels)
        {
            uint64_t h = 1469598103934665603ull;
            for (unsigned char b : pixels)
            {
                h ^= b;
                h *= 1099511628211ull;
            }
            return h;
        }
    }

    namespace
    {
        /// Minimum over 5 runs of the mean of 40 still frames - Update + Render
        /// + glFinish each - after 10 warm-up frames, spotlight alone, the
        /// five-lamp rig at @p scale. ms. Wall clock, one run: compare two
        /// numbers from the same run only.
        double TimeStill(int width, int height, float scale, int lamps)
        {
            EdgeLightingEffect effect;
            effect.Initialize();
            if (!effect.AddRenderer(RendererLayer::SPOTLIGHT))
            {
                std::exit(2);
            }
            Config config = SpotBaseConfig();
            config.spotlight.resolutionScale = scale;
            config.spotlight.lamps.resize(static_cast<size_t>(lamps));
            effect.SetConfig(config);
            effect.Update(0.0f);
            OffscreenCapture capture;
            capture.Begin(width, height);
            auto frame = [&]()
            {
                effect.Update(DT);
                effect.Render(width, height);
                glFinish();
            };
            for (int i = 0; i < 10; ++i)
            {
                frame();
            }
            double best = 1e30;
            for (int run = 0; run < 5; ++run)
            {
                const auto t0 = std::chrono::high_resolution_clock::now();
                for (int n = 0; n < 40; ++n)
                {
                    frame();
                }
                const auto t1 = std::chrono::high_resolution_clock::now();
                best = std::min(best, std::chrono::duration<double, std::milli>(t1 - t0).count() / 40.0);
            }
            capture.End();
            return best;
        }
    }


    namespace
    {
        // Bounds, in 8-bit levels, on the largest channel difference between two renders of
        // a rig. MEASURED 2026-12-20 on an Apple M2 Pro over the three rigs below:
        //   reduced scale against 1.0: 0.5 -> 4, 0.25 -> 7, 0.125 -> 13
        //   RGBA8 buffer against RGBA16F at the same scale: 3 (0.5 and 0.25)
        // Each bound is 2x the measurement, so a real change in a reduced path fails and
        // driver rounding does not. (CLAUDE.md's 11/255 for 0.5 -> 1.0 is a different,
        // brighter on-device scene.) Raising one needs a reason written beside it.
        constexpr int SCALE_BOUND_0_5 = 8;
        constexpr int SCALE_BOUND_0_25 = 14;
        constexpr int SCALE_BOUND_0_125 = 26;
        constexpr int EIGHT_BIT_BOUND = 6;

        int ScaleBound(float scale)
        {
            if (scale >= 0.5f)
            {
                return SCALE_BOUND_0_5;
            }
            return scale >= 0.25f ? SCALE_BOUND_0_25 : SCALE_BOUND_0_125;
        }

        struct RigCase
        {
            const char *name;
            Config config;
        };

        std::vector<RigCase> BuildRigs()
        {
            std::vector<RigCase> rigs;
            Config fan = SpotBaseConfig();
            rigs.push_back({"fan5", fan});
            Config one = SpotBaseConfig();
            one.spotlight.lamps.resize(1);
            rigs.push_back({"lamp1", one});
            Config many = SpotBaseConfig();
            for (int i = 0; i < 3; ++i)
            {
                SpotLight lamp;
                lamp.position = glm::vec2(150.0f + 300.0f * float(i), 700.0f);
                lamp.angle = 250.0f + 20.0f * float(i);
                many.spotlight.lamps.push_back(lamp);
            }
            rigs.push_back({"lamp8", many});
            return rigs;
        }

        /// A fresh effect, the spotlight alone, three frames at 1280x720; the last one.
        RGBA RenderRig(Config config, float scale)
        {
            config.spotlight.resolutionScale = scale;
            EdgeLightingEffect effect;
            effect.Initialize();
            if (!effect.AddRenderer(RendererLayer::SPOTLIGHT))
            {
                std::fprintf(stderr, "neon-scale-check: the spotlight failed to initialise\n");
                std::exit(2);
            }
            effect.SetConfig(config);
            RGBA frame;
            for (int i = 0; i < 3; ++i)
            {
                effect.Update(DT);
                frame = RenderOnce(effect, 1280, 720);
            }
            return frame;
        }

        int LitPixels(const RGBA &frame)
        {
            int lit = 0;
            for (size_t i = 0; i + 3 < frame.size(); i += 4)
            {
                if (frame[i] != 0 || frame[i + 1] != 0 || frame[i + 2] != 0)
                {
                    ++lit;
                }
            }
            return lit;
        }

        int MaxChannelDiff(const RGBA &a, const RGBA &b)
        {
            int worst = 0;
            const size_t n = std::min(a.size(), b.size());
            for (size_t i = 0; i < n; ++i)
            {
                worst = std::max(worst, std::abs(int(a[i]) - int(b[i])));
            }
            return worst;
        }

        /// What a comparison counted: it failed if it did not compare, drew nothing, or differs.
        bool Judge(const char *what, const RGBA &a, const RGBA &b, int bound)
        {
            const int litA = LitPixels(a);
            const int litB = LitPixels(b);
            const bool compared = !a.empty() && a.size() == b.size();
            const int diff = compared ? MaxChannelDiff(a, b) : -1;
            const bool ok = compared && litA > 0 && litB > 0 && diff <= bound;
            std::printf("  %-34s lit %7d / %7d  max diff %3d (bound %d)  %s\n", what, litA, litB, diff, bound,
                        ok ? "ok" : "FAIL");
            return ok;
        }

        /// The self-comparing checks. @p runIs8bit: the run was started with --force-8bit, so
        /// the format filter is put back to that between cases.
        bool RunChecks(bool runIs8bit)
        {
            bool ok = true;
            const std::vector<RigCase> rigs = BuildRigs();
            auto setRefuser = [](bool on)
            {
                SharedBuffer::SetFormatRefuser(on ? [](GLint f) { return f == GL_RGBA16F; } : nullptr);
            };
            std::printf("\nchecks (levels of 255, 1280x720, spotlight alone):\n");
            for (const RigCase &rig : rigs)
            {
                setRefuser(runIs8bit);
                const RGBA full = RenderRig(rig.config, 1.0f);
                for (float scale : {0.5f, 0.25f, 0.125f})
                {
                    char what[96];
                    std::snprintf(what, sizeof(what), "%s scale %.3f vs 1.0", rig.name, scale);
                    ok = Judge(what, RenderRig(rig.config, scale), full, ScaleBound(scale)) && ok;
                }
            }
            // The clip pin: an enabled clipped lamp holds the scale at 1.0.
            {
                setRefuser(runIs8bit);
                Config clipped = SpotBaseConfig();
                clipped.spotlight.lamps[0].clipped = true;
                const RGBA pinned = RenderRig(clipped, 0.5f);
                const RGBA full = RenderRig(clipped, 1.0f);
                ok = Judge("clipped lamp, 0.5 requested vs 1.0", pinned, full, 0) && ok;
                // The clip must matter, or the pin would hold trivially.
                const RGBA unclipped = RenderRig(SpotBaseConfig(), 1.0f);
                if (MaxChannelDiff(full, unclipped) == 0)
                {
                    std::printf("  clip changes nothing in this rig: the pin check is vacuous  FAIL\n");
                    ok = false;
                }
            }
            // The 8-bit path against half float, same scale (the dither moves to the blit).
            for (const RigCase &rig : rigs)
            {
                for (float scale : {0.5f, 0.25f})
                {
                    setRefuser(false);
                    const RGBA half = RenderRig(rig.config, scale);
                    setRefuser(true);
                    const RGBA eight = RenderRig(rig.config, scale);
                    char what[96];
                    std::snprintf(what, sizeof(what), "%s %.2f RGBA8 vs RGBA16F", rig.name, scale);
                    ok = Judge(what, eight, half, EIGHT_BIT_BOUND) && ok;
                }
            }
            setRefuser(runIs8bit);
            return ok;
        }
    }

    int SpotlightReuseCheck(int argc, char **argv)
    {
        bool digest = false;
        bool time = false;
        bool force8bit = false;
        std::string dumpDir;
        for (int i = 2; i < argc; ++i)
        {
            if (std::strcmp(argv[i], "--digest") == 0)
            {
                digest = true;
            }
            else if (std::strcmp(argv[i], "--time") == 0)
            {
                time = true;
            }
            else if (std::strcmp(argv[i], "--force-8bit") == 0)
            {
                force8bit = true;
            }
            else if (std::strcmp(argv[i], "--dump") == 0 && i + 1 < argc)
            {
                dumpDir = argv[++i];
            }
        }

        const GLSession gl;
        if (force8bit)
        {
            // The 8-bit fallback, which the flare and the spotlight dither
            // into: refuse half float so the format walk lands on RGBA8.
            SharedBuffer::SetFormatRefuser([](GLint internalFormat) { return internalFormat == GL_RGBA16F; });
        }
        std::printf("%s\n", RendererName().c_str());

        const std::vector<SpotStep> script = BuildScript();
        EdgeLightingEffect effect;
        effect.Initialize();
        if (!effect.AddRenderer(RendererLayer::SPOTLIGHT))
        {
            std::fprintf(stderr, "neon-scale-check: the spotlight failed to initialise\n");
            return 2;
        }
        for (size_t f = 0; f < script.size(); ++f)
        {
            const SpotStep &step = script[f];
            effect.SetConfig(step.config);
            effect.Update(DT);
            const RGBA frame = RenderOnce(effect, step.viewport.x, step.viewport.y);
            std::printf("  frame %3zu %4dx%-4d %-14s", f, step.viewport.x, step.viewport.y, step.events.c_str());
            if (digest)
            {
                std::printf(" %016llx", static_cast<unsigned long long>(Fnv1a(frame)));
            }
            std::printf("\n");
            if (!dumpDir.empty())
            {
                char name[256];
                std::snprintf(name, sizeof(name), "%s/spot_f%03zu.png", dumpDir.c_str(), f);
                WritePNG4(name, frame, step.viewport.x, step.viewport.y);
            }
        }
        std::printf("%zu frames\n", script.size());
        if (time)
        {
            const int SIZES[][2] = {{1920, 1080}, {3840, 2160}};
            std::printf("\nstill frames, spotlight alone, ms (min of 5 x mean of 40, glFinish per frame):\n");
            std::printf("%-10s %6s %6s %10s\n", "size", "scale", "lamps", "ms");
            for (const auto &size : SIZES)
            {
                for (float scale : {1.0f, 0.5f, 0.25f})
                {
                    for (int lamps : {1, 5})
                    {
                        std::printf("%4dx%-5d %6.3f %6d %10.3f\n", size[0], size[1], scale, lamps,
                                    TimeStill(size[0], size[1], scale, lamps));
                    }
                }
            }
        }
        if (digest)
        {
            std::printf("PASS\n");
            return 0;
        }
        const bool ok = RunChecks(force8bit);
        std::printf("%s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 1;
    }
}
