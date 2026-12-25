#include "modes.h"

#include "cover.h"
#include "harness.h"
#include "pass-recorder.h"
#include "scenes.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace NeonScaleCheck
{
    /// neon-scale-check time <out.json> [--label NAME] [--size WxH] [--mode MODE]
    ///                       [--arcs N] [--segments M] [--set cover] [--scene A,B]
    ///                       [--scales 1,0.5] [--gpu] [--passes]
    ///     Timing only, at any frame size, plus each effect's initialisation
    ///     time. For before / after comparisons; see README.md. MODE is what
    ///     changes between the timed frames: still (the default), hue,
    ///     intensity, arc-wipe, segment-travel, lights (N arcs and M segments
    ///     changing length every frame, defaults 8 / 0) or resize. --set cover times the
    ///     cover scenes at their own frame sizes instead of the page's. --gpu
    ///     adds a timer query round each Render; --passes also each pass's
    ///     share.
    ///
    /// Timing only, at any frame size: every scene at every scale, plus how
    /// long each freshly initialised effect took to construct. The scenes'
    /// LAYOUT scales with the frame - rect position, size and corner radius by
    /// the frame's ratio to 1280 x 720 - while the neon's own px parameters
    /// (line width, glow radius, cutoffs) stay as they are, as a host's would
    /// on a bigger display. Interleave runs of the builds being compared and
    /// take the median per figure over the rounds they share; see README.md.
    ///
    /// --mode picks what changes between the timed frames (TimeMode). The
    /// default, still, is what every earlier figure measured; the animated
    /// modes are the frames a host draws while something moves, and the only
    /// ones that see the work the neon does on a changed frame alone.
    ///
    /// --set cover times the cover scenes (cover.h) instead, each at its own
    /// frame size and as its frame 0 configures it. --scene and --scales
    /// narrow either set. --gpu adds each config's GPU frame time (TimeGPU),
    /// --passes its passes' too. Every figure is also printed, one line per
    /// scene and scale.
    int Time(int argc, char **argv)
    {
        if (argc < 3)
        {
            std::fprintf(stderr,
                         "usage: neon-scale-check time <out.json> [--label NAME] [--size WxH] [--mode MODE] "
                         "[--arcs N] [--segments M] [--set cover] [--scene A,B] [--scales 1,0.5] [--gpu] "
                         "[--passes]\n");
            return 2;
        }
        const std::string out = argv[2];
        std::string label = "run";
        int width = FRAME_WIDTH;
        int height = FRAME_HEIGHT;
        TimeMode mode = TimeMode::STILL;
        LightCounts lights;
        bool cover = false;
        bool gpu = false;
        bool passes = false;
        std::vector<std::string> only;
        std::vector<float> scales;
        for (int i = 3; i < argc; ++i)
        {
            if (std::strcmp(argv[i], "--label") == 0 && i + 1 < argc)
            {
                label = argv[++i];
            }
            else if (std::strcmp(argv[i], "--mode") == 0 && i + 1 < argc)
            {
                if (!ParseTimeMode(argv[++i], mode))
                {
                    std::fprintf(stderr, "neon-scale-check: --mode wants still, hue, intensity, arc-wipe, "
                                         "segment-travel, lights, stops or resize\n");
                    return 2;
                }
            }
            else if (std::strcmp(argv[i], "--size") == 0 && i + 1 < argc)
            {
                if (std::sscanf(argv[++i], "%dx%d", &width, &height) != 2 || width <= 0 || height <= 0)
                {
                    std::fprintf(stderr, "neon-scale-check: --size wants WxH, e.g. 1920x1080\n");
                    return 2;
                }
            }
            else if (std::strcmp(argv[i], "--arcs") == 0 && i + 1 < argc)
            {
                lights.arcs = std::max(0, std::min(std::atoi(argv[++i]), 8));
            }
            else if (std::strcmp(argv[i], "--segments") == 0 && i + 1 < argc)
            {
                lights.segments = std::max(0, std::min(std::atoi(argv[++i]), 8));
            }
            else if (std::strcmp(argv[i], "--set") == 0 && i + 1 < argc)
            {
                cover = std::strcmp(argv[++i], "cover") == 0;
            }
            else if (std::strcmp(argv[i], "--scene") == 0 && i + 1 < argc)
            {
                only = SplitList(argv[++i]);
            }
            else if (std::strcmp(argv[i], "--scales") == 0 && i + 1 < argc)
            {
                for (const std::string &item : SplitList(argv[++i]))
                {
                    scales.push_back(float(std::atof(item.c_str())));
                }
            }
            else if (std::strcmp(argv[i], "--gpu") == 0)
            {
                gpu = true;
            }
            else if (std::strcmp(argv[i], "--passes") == 0)
            {
                gpu = true;
                passes = true;
            }
        }
        if (scales.empty())
        {
            if (cover)
            {
                scales.assign(std::begin(COVER_SCALES), std::end(COVER_SCALES));
            }
            else
            {
                scales.assign(SCALES, SCALES + SCALE_COUNT);
            }
        }
        const float kx = float(width) / float(FRAME_WIDTH);
        const float ky = float(height) / float(FRAME_HEIGHT);

        // Each scene to time, as a config at scale 1 and the frame it is drawn into.
        typedef struct Timed
        {
            std::string id;
            Config config;
            int width;
            int height;
        } Timed;
        std::vector<Timed> timed;
        if (cover)
        {
            for (const CoverScene &scene : COVER_SCENES)
            {
                if (Selected(only, scene.id))
                {
                    timed.push_back({scene.id, CoverFrameConfig(scene, 0, 1.0f), scene.width, scene.height});
                }
            }
        }
        else
        {
            for (const Scene &scene : SCENES)
            {
                if (!Selected(only, scene.id))
                {
                    continue;
                }
                Config c = SceneConfig(scene, 1.0f);
                c.shapes[0].geometry.position.x *= kx;
                c.shapes[0].geometry.position.y *= ky;
                c.shapes[0].geometry.width *= kx;
                c.shapes[0].geometry.height *= ky;
                c.shapes[0].geometry.cornerRadius *= std::min(kx, ky);
                timed.push_back({scene.id, c, width, height});
            }
        }

        const GLSession gl;
        if (passes)
        {
            NeonTools::PassRecorder::Install();
        }
        FILE *js = std::fopen(out.c_str(), "w");
        if (!js)
        {
            std::fprintf(stderr, "neon-scale-check: cannot write %s\n", out.c_str());
            return 2;
        }
        std::fprintf(js,
                     "{\"build\": \"%s\", \"gpu\": \"%s\", \"size\": [%d, %d], \"set\": \"%s\", \"mode\": \"%s\", "
                     "\"arcs\": %d, \"segments\": %d, \"scenarios\": {",
                     label.c_str(), RendererName().c_str(), width, height, cover ? "cover" : "page",
                     TimeModeName(mode), lights.arcs, lights.segments);
        std::printf("%s, %s, mode %s", RendererName().c_str(), cover ? "cover set" : "page set", TimeModeName(mode));
        if (mode == TimeMode::LIGHTS)
        {
            std::printf(" (%d arcs, %d segments)", lights.arcs, lights.segments);
        }
        std::printf("\n");
        std::vector<double> inits;
        std::vector<double> firsts;
        bool first = true;
        for (const Timed &t : timed)
        {
            std::fprintf(stderr, "%s\n", t.id.c_str());
            std::vector<double> ms;
            std::vector<GpuTiming> gpus;
            for (float scale : scales)
            {
                Config c = t.config;
                c.neon.resolutionScale = scale;
                double initMs = 0.0;
                double firstMs = 0.0;
                ms.push_back(TimeRender(c, t.width, t.height, &initMs, mode, lights, &firstMs));
                inits.push_back(initMs);
                firsts.push_back(firstMs);
                if (gpu)
                {
                    gpus.push_back(TimeGPU(c, t.width, t.height, mode, lights, passes));
                }
                std::printf("%-18s %-6s %8.4f ms", t.id.c_str(), ScaleTag(scale).c_str(), ms.back());
                if (gpu)
                {
                    std::printf("  gpu %8.4f ms", gpus.back().frameMs);
                    for (const auto &p : gpus.back().passes)
                    {
                        std::printf("  %s %.4f", p.first.c_str(), p.second);
                    }
                }
                std::printf("\n");
                std::fflush(stdout);
            }
            std::fprintf(js, "%s\n\"%s\": {\"ms\": {", first ? "" : ",", t.id.c_str());
            first = false;
            for (size_t s = 0; s < scales.size(); ++s)
            {
                std::fprintf(js, "%s\"%s\": %.4f", s ? ", " : "", ScaleTag(scales[s]).c_str(), ms[s]);
            }
            std::fprintf(js, "}");
            if (gpu)
            {
                std::fprintf(js, ", \"gpu\": {");
                for (size_t s = 0; s < scales.size(); ++s)
                {
                    std::fprintf(js, "%s\"%s\": %.4f", s ? ", " : "", ScaleTag(scales[s]).c_str(), gpus[s].frameMs);
                }
                std::fprintf(js, "}");
            }
            if (passes)
            {
                std::fprintf(js, ", \"passes\": {");
                for (size_t s = 0; s < scales.size(); ++s)
                {
                    std::fprintf(js, "%s\"%s\": {", s ? ", " : "", ScaleTag(scales[s]).c_str());
                    for (size_t p = 0; p < gpus[s].passes.size(); ++p)
                    {
                        std::fprintf(js, "%s\"%s\": %.4f", p ? ", " : "", gpus[s].passes[p].first.c_str(),
                                     gpus[s].passes[p].second);
                    }
                    std::fprintf(js, "}");
                }
                std::fprintf(js, "}");
            }
            std::fprintf(js, "}");
        }
        std::fprintf(js, "},\n\"initMs\": [");
        for (size_t i = 0; i < inits.size(); ++i)
        {
            std::fprintf(js, "%s%.3f", i ? ", " : "", inits[i]);
        }
        std::fprintf(js, "],\n\"firstFrameMs\": [");
        for (size_t i = 0; i < firsts.size(); ++i)
        {
            std::fprintf(js, "%s%.3f", i ? ", " : "", firsts[i]);
        }
        std::fprintf(js, "]}\n");
        std::fclose(js);
        if (passes)
        {
            NeonTools::PassRecorder::Release();
        }
        std::fprintf(stderr, "wrote %s\n", out.c_str());
        return 0;
    }
}
