#include "modes.h"

#include "harness.h"

#include <dirent.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace NeonScaleCheck
{
    namespace
    {
        /// The first line of @p dir/gpu.txt, or "unknown".
        std::string ReadGpu(const std::string &dir)
        {
            std::ifstream in(dir + "/gpu.txt");
            std::string line;
            return std::getline(in, line) ? line : std::string("unknown");
        }
    }

    /// neon-scale-check diff <dirA> <dirB> [--max N] [--within1 PCT]
    ///     Per PNG present in both: the largest RGB and alpha difference, p99.9,
    ///     and the share of lit pixels off by 1, 2, 3-4, 5-8 and more levels.
    ///     Exits non-zero when any file's max exceeds N (default 2) or fewer than
    ///     PCT percent (default 99.9) of its lit pixels are within 1 level -
    ///     docs/design/neon-glow-cover-resolution-plan.md section 5's criterion.
    ///
    /// `diff <dirA> <dirB>`: the measure docs/design/neon-glow-cover-resolution-plan.md
    /// section 5 judges a step that may move pixels by. RGB and alpha are
    /// reported apart (a layer's coverage alpha can move where its colour on
    /// black cannot); the distribution is over LIT pixels, any RGB channel
    /// at 1 or more in either image.
    int Diff(int argc, char **argv)
    {
        if (argc < 4)
        {
            std::fprintf(stderr, "usage: neon-scale-check diff <dirA> <dirB> [--max N] [--within1 PCT]\n");
            return 2;
        }
        const std::string a = argv[2];
        const std::string b = argv[3];
        int maxAllowed = 2;
        double within1Required = 99.9;
        for (int i = 4; i < argc; ++i)
        {
            if (std::strcmp(argv[i], "--max") == 0 && i + 1 < argc)
            {
                maxAllowed = std::atoi(argv[++i]);
            }
            else if (std::strcmp(argv[i], "--within1") == 0 && i + 1 < argc)
            {
                within1Required = std::atof(argv[++i]);
            }
        }
        // The PNGs of a directory, sorted; a directory that cannot be opened
        // says so, and is an empty list (which the run then fails on).
        auto listPngs = [](const std::string &dir) {
            std::vector<std::string> found;
            if (DIR *d = opendir(dir.c_str()))
            {
                while (dirent *e = readdir(d))
                {
                    const std::string n = e->d_name;
                    if (n.size() > 4 && n.substr(n.size() - 4) == ".png")
                    {
                        found.push_back(n);
                    }
                }
                closedir(d);
            }
            else
            {
                std::printf("cannot open directory %s\n", dir.c_str());
            }
            std::sort(found.begin(), found.end());
            return found;
        };
        const std::vector<std::string> names = listPngs(a);
        const std::vector<std::string> namesB = listPngs(b);
        const std::string gpuA = ReadGpu(a);
        const std::string gpuB = ReadGpu(b);
        std::printf("A: %s (%s)\nB: %s (%s)\n", a.c_str(), gpuA.c_str(), b.c_str(), gpuB.c_str());
        if (gpuA != gpuB)
        {
            std::printf("WARNING: rendered on different GPUs - a GPU switch alone moves pixels by a level.\n");
        }
        std::printf("%-34s %4s %5s %6s %9s %8s %8s %8s %8s %8s\n", "file", "max", "alpha", "p99.9", "lit px", "1",
                    "2", "3-4", "5-8", ">8");
        int failures = 0;
        int compared = 0;
        int worstMax = 0;
        int worstAlpha = 0;
        double worstWithin1 = 100.0;
        long changed = 0;
        for (const std::string &n : names)
        {
            RGBA pa;
            RGBA pb;
            int wa = 0, ha = 0, wb = 0, hb = 0;
            if (!LoadPNG4(a + "/" + n, pa, wa, ha))
            {
                // A baseline that cannot be read is not a pass: skipping it
                // let a truncated reference image through (I128).
                std::printf("%-34s cannot be loaded from A (corrupt or truncated)\n", n.c_str());
                ++failures;
                continue;
            }
            if (!LoadPNG4(b + "/" + n, pb, wb, hb) || wa != wb || ha != hb)
            {
                std::printf("%-34s missing in B or a different size\n", n.c_str());
                ++failures;
                continue;
            }
            ++compared;
            long hist[256] = {0};
            long lit = 0;
            int maxRgb = 0;
            int maxAlpha = 0;
            for (size_t i = 0; i < pa.size(); i += 4)
            {
                maxAlpha = std::max(maxAlpha, std::abs(int(pa[i + 3]) - int(pb[i + 3])));
                const int la = std::max(pa[i], std::max(pa[i + 1], pa[i + 2]));
                const int lb = std::max(pb[i], std::max(pb[i + 1], pb[i + 2]));
                int d = 0;
                for (int k = 0; k < 3; ++k)
                {
                    d = std::max(d, std::abs(int(pa[i + k]) - int(pb[i + k])));
                }
                maxRgb = std::max(maxRgb, d);
                changed += (d > 0);
                if (la == 0 && lb == 0)
                {
                    continue;
                }
                ++lit;
                ++hist[d];
            }
            long acc = 0;
            int p999 = 0;
            for (int d = 255; d >= 0; --d)
            {
                acc += hist[d];
                if (acc > lit / 1000)
                {
                    p999 = d;
                    break;
                }
            }
            auto pct = [&](int lo, int hi) {
                long sum = 0;
                for (int d = lo; d <= hi; ++d)
                {
                    sum += hist[d];
                }
                return lit ? 100.0 * double(sum) / double(lit) : 0.0;
            };
            const double within1 = pct(0, 1);
            const bool bad = maxRgb > maxAllowed || within1 < within1Required;
            failures += bad;
            worstMax = std::max(worstMax, maxRgb);
            worstAlpha = std::max(worstAlpha, maxAlpha);
            worstWithin1 = std::min(worstWithin1, within1);
            std::printf("%-34s %4d %5d %6d %9ld %7.3f%% %7.3f%% %7.3f%% %7.3f%% %7.3f%%%s\n", n.c_str(), maxRgb,
                        maxAlpha, p999, lit, pct(1, 1), pct(2, 2), pct(3, 4), pct(5, 8), pct(9, 255),
                        bad ? " !" : "");
        }
        for (const std::string &n : namesB)
        {
            if (!std::binary_search(names.begin(), names.end(), n))
            {
                std::printf("%-34s only in B (no baseline in A)\n", n.c_str());
                ++failures;
            }
        }
        std::printf("%d file(s): worst max %d (alpha %d), worst share within 1 level %.3f%%, %ld pixel(s) differ\n",
                    compared, worstMax, worstAlpha, worstWithin1, changed);
        if (compared == 0)
        {
            std::printf("FAIL: nothing compared\n");
            return 1;
        }
        if (failures)
        {
            std::printf("FAIL: %d file(s) outside max %d / %.2f%% within 1 (marked !), unreadable in A, or only in B\n",
                        failures, maxAllowed, within1Required);
            return 1;
        }
        std::printf("PASS (max %d, %.2f%% within 1)\n", maxAllowed, within1Required);
        return 0;
    }
}
