#include "notch.h"
#include "instances-common.h"

#include "renderer/neon-tuning.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace NeonScaleCheck
{
    using namespace InstancesCommon;

    namespace
    {
        const float NOTCH_SCALE = 0.5f;

        /// A texel counts as lit by a rect where that rect's buffer has an alpha above one level.
        const double LIT_ALPHA = 1.0 / 255.0;

        /// The stricter "both glows are there" threshold of the second table row.
        const double STRONG_ALPHA = 0.1;

        /// The inverse's ceiling for the peak channel before the tone map's own
        /// m = max(c)^(1/GAMMA): a half-float texel that rounded up to 1.0 has no
        /// finite emission; it is clamped here and counted.
        const double INVERSE_M_MAX = 0.9999;

        /// What the reference is held to against the library: a half-float step is 2^-11
        /// relative; the sum goes through two such reads (one per rect), the library's
        /// 2x render through one write, and the inverse and the tone map cancel their
        /// amplification (the tone map's 1/(1-m) against the inverse's (1-m2)/(1-m)),
        /// so 4 steps cover the rounding. The absolute floor, a quarter of an 8-bit level,
        /// is NOT rounding: the library's emission is not exactly linear in the
        /// intensity - 2x intensity differs from twice the emission by a small additive
        /// term in the dark tail (measured: 0.10-0.17 levels at the worst texel of the
        /// three scenes used here, always on texels under ~40 levels, and mostly the
        /// same sign), so a render at 2x intensity can only confirm the reference to
        /// that. The tone map and its inverse are checked exactly, by a round trip.
        const double VALIDATE_REL = 4.0 * 0.00048828125;
        const double VALIDATE_ABS = 0.25 / 255.0;

        /// The shared buffer against `over`: the instances check's own bound.
        const double SANITY_MAX_RATIO = 1.0;

        typedef std::array<double, 3> Rgb;

        /// neonToneMap (neon-grade.glsl), in double: Reinhard on the peak channel,
        /// scaling the others by the same ratio, then the gamma.
        Rgb ToneMap(const Rgb &e)
        {
            const double peak = std::max(e[0], std::max(e[1], e[2]));
            const double mapped = peak / (peak + double(TONE_MAP_SHOULDER));
            const double k = mapped / std::max(peak, 1e-6);
            Rgb out;
            for (int c = 0; c < 3; ++c)
            {
                out[size_t(c)] = std::pow(std::max(e[size_t(c)] * k, 0.0), double(GAMMA_EXPONENT));
            }
            return out;
        }

        /// The inverse of ToneMap for a texel c: m = max(c)^(1/GAMMA), peak = 0.6 m / (1 - m),
        /// E = c^(1/GAMMA) * (peak + 0.6). @p clamped is set when m had to be held below 1.
        Rgb InverseToneMap(const Rgb &c, bool &clamped)
        {
            Rgb lin;
            double m = 0.0;
            for (int i = 0; i < 3; ++i)
            {
                lin[size_t(i)] = std::pow(std::max(c[size_t(i)], 0.0), 1.0 / double(GAMMA_EXPONENT));
                m = std::max(m, lin[size_t(i)]);
            }
            if (m <= 0.0)
            {
                return Rgb{0.0, 0.0, 0.0};
            }
            if (m > INVERSE_M_MAX)
            {
                const double s = INVERSE_M_MAX / m;
                for (double &v : lin)
                {
                    v *= s;
                }
                m = INVERSE_M_MAX;
                clamped = true;
            }
            const double peak = double(TONE_MAP_SHOULDER) * m / (1.0 - m);
            Rgb e;
            for (int i = 0; i < 3; ++i)
            {
                e[size_t(i)] = lin[size_t(i)] * (peak + double(TONE_MAP_SHOULDER));
            }
            return e;
        }

        /// The ideal buffer of @p taps: per texel, ToneMap(sum of the inverses), alpha = its peak channel.
        /// RGBA doubles, bottom row first like the taps. @p clampedTexels counts texels that needed the clamp.
        std::vector<double> IdealOf(const std::vector<BufferTap *> &taps, long &clampedTexels)
        {
            const size_t floats = taps.empty() ? 0 : taps[0]->data.size();
            std::vector<double> out(floats, 0.0);
            for (size_t i = 0; i + 3 < floats; i += 4)
            {
                Rgb sum{0.0, 0.0, 0.0};
                bool clamped = false;
                for (const BufferTap *tap : taps)
                {
                    const Rgb c{double(tap->data[i]), double(tap->data[i + 1]), double(tap->data[i + 2])};
                    const Rgb e = InverseToneMap(c, clamped);
                    for (size_t k = 0; k < 3; ++k)
                    {
                        sum[k] += e[k];
                    }
                }
                clampedTexels += clamped ? 1 : 0;
                const Rgb t = ToneMap(sum);
                out[i] = t[0];
                out[i + 1] = t[1];
                out[i + 2] = t[2];
                out[i + 3] = std::min(std::max(t[0], std::max(t[1], t[2])), 1.0);
            }
            return out;
        }

        /// screen = 1 - prod(1 - A_i), per channel, alpha included.
        std::vector<double> ScreenOf(const std::vector<BufferTap *> &taps)
        {
            const size_t floats = taps.empty() ? 0 : taps[0]->data.size();
            std::vector<double> out(floats, 0.0);
            for (size_t i = 0; i < floats; ++i)
            {
                double rest = 1.0;
                for (const BufferTap *tap : taps)
                {
                    rest *= 1.0 - double(tap->data[i]);
                }
                out[i] = 1.0 - rest;
            }
            return out;
        }

        // --- The scenes ----------------------------------------------------------

        /// A rect of a notch scene: no fill, the default rainbow unless set, full arc.
        RectSpec MakeRect(float width, float height, float x, float y, float cornerRadius, float glowRadius)
        {
            Config c = BaseConfig();
            ToolShapes::Sh(c, 0).geometry.width = width;
            ToolShapes::Sh(c, 0).geometry.height = height;
            ToolShapes::Sh(c, 0).geometry.position = glm::vec2(x, y);
            ToolShapes::Sh(c, 0).geometry.cornerRadius = cornerRadius;
            NeonRectConfig &n = c.neon.rects[0];
            n.glowRadius = glowRadius;
            n.opaqueMode = OpaqueMode::NONE;
            n.hueRotationRate = 0.0f;
            RectSpec spec;
            spec.geometry = ToolShapes::Sh(c, 0).geometry;
            spec.glowSide = ToolShapes::Sh(c, 0).glowSide;
            spec.glowSideSoftness = ToolShapes::Sh(c, 0).glowSideSoftness;
            spec.neon = n;
            spec.scale = NOTCH_SCALE;
            return spec;
        }

        /// A plus: a wide short rect and a tall narrow one, their lines crossing
        /// four times and their glows overlapping over a large area.
        std::vector<RectSpec> Plus(float glowRadius)
        {
            return {MakeRect(900.0f, 160.0f, 190.0f, 280.0f, 20.0f, glowRadius),
                    MakeRect(160.0f, 560.0f, 560.0f, 80.0f, 20.0f, glowRadius)};
        }

        typedef struct NotchScene
        {
            const char *id;
            std::vector<RectSpec> rects;
            int samples;       ///< Frames sampled (the rotating scene's own count is --frames).
            double stepSeconds; ///< Clock time between samples.
        } NotchScene;

        std::vector<NotchScene> BuildScenes(int rotatingFrames)
        {
            const float GLOW = 20.0f;
            std::vector<NotchScene> scenes;

            std::vector<RectSpec> same = Plus(GLOW);
            for (RectSpec &r : same)
            {
                r.neon.colorStops = {Stop(0.0f, 0.2f, 0.6f, 1.0f)};
            }
            scenes.push_back({"same-hue", same, 1, 0.0});

            std::vector<RectSpec> rg = Plus(GLOW);
            rg[0].neon.colorStops = {Stop(0.0f, 1.0f, 0.0f, 0.0f)};
            rg[1].neon.colorStops = {Stop(0.0f, 0.0f, 1.0f, 0.0f)};
            scenes.push_back({"red-green", rg, 1, 0.0});

            // One turn of the faster rect (0.5 turn/s) is 2 s.
            std::vector<RectSpec> rainbow = Plus(GLOW);
            rainbow[0].neon.hueRotationRate = 0.5f;
            rainbow[1].neon.hueRotationRate = -0.3f;
            scenes.push_back({"rainbow", rainbow, rotatingFrames, 2.0 / double(rotatingFrames)});

            // The band: a one-sided glow with an outside cutoff on the first rect.
            std::vector<RectSpec> band = Plus(GLOW);
            band[0].glowSide = GlowSide::OUTSIDE;
            band[0].neon.outsideCutoff = Cutoff{true, 18.0f, 4.0f};
            band[0].neon.colorStops = {Stop(0.0f, 1.0f, 0.5f, 0.1f)};
            band[1].neon.colorStops = {Stop(0.0f, 0.1f, 0.8f, 1.0f)};
            scenes.push_back({"band", band, 1, 0.0});
            return scenes;
        }

        // --- Statistics ----------------------------------------------------------

        /// 99th percentile of @p v (destroys the order).
        double Percentile99(std::vector<double> &v)
        {
            if (v.empty())
            {
                return 0.0;
            }
            const size_t k = std::min(v.size() - 1, size_t(std::ceil(0.99 * double(v.size()))) - 1);
            std::nth_element(v.begin(), v.begin() + std::ptrdiff_t(k), v.end());
            return v[k];
        }

        typedef struct NotchStats
        {
            long texels = 0; ///< Texels two or more rects light.
            double overMax = 0.0;
            double overP99 = 0.0;
            double screenMax = 0.0;
            double screenP99 = 0.0;
            std::array<double, 4> overChannelMax{0.0, 0.0, 0.0, 0.0}; ///< r g b a, levels.
            double shortfall = 0.0;                                  ///< Largest ideal - over, rgb, levels.
            int shortX = 0;
            int shortY = 0;                                          ///< Top-left origin, buffer texels.
            int shortChannel = 0;
            double shortOver = 0.0;
            double shortIdeal = 0.0;
            long clamped = 0;
        } NotchStats;

        /// @p threshold: the alpha every rect's buffer must exceed for a texel to count.
        NotchStats Compare(const std::vector<BufferTap *> &taps, const std::vector<double> &over,
                           const std::vector<double> &screen, const std::vector<double> &ideal, int w, int h,
                           double threshold)
        {
            NotchStats s;
            std::vector<double> dOver;
            std::vector<double> dScreen;
            for (size_t i = 0; i + 3 < ideal.size(); i += 4)
            {
                int lit = 0;
                for (const BufferTap *tap : taps)
                {
                    lit += double(tap->data[i + 3]) > threshold ? 1 : 0;
                }
                if (lit < 2)
                {
                    continue;
                }
                ++s.texels;
                double o = 0.0;
                double sc = 0.0;
                for (size_t c = 0; c < 4; ++c)
                {
                    const double eo = std::fabs(over[i + c] - ideal[i + c]) * 255.0;
                    const double es = std::fabs(screen[i + c] - ideal[i + c]) * 255.0;
                    s.overChannelMax[c] = std::max(s.overChannelMax[c], eo);
                    if (c < 3)
                    {
                        o = std::max(o, eo);
                        sc = std::max(sc, es);
                    }
                    if (c < 3)
                    {
                        const double lack = (ideal[i + c] - over[i + c]) * 255.0;
                        if (lack > s.shortfall)
                        {
                            s.shortfall = lack;
                            const size_t texel = i / 4;
                            s.shortX = int(texel % size_t(w));
                            s.shortY = h - 1 - int(texel / size_t(w));
                            s.shortChannel = int(c);
                            s.shortOver = over[i + c];
                            s.shortIdeal = ideal[i + c];
                        }
                    }
                }
                dOver.push_back(o);
                dScreen.push_back(sc);
                s.overMax = std::max(s.overMax, o);
                s.screenMax = std::max(s.screenMax, sc);
            }
            s.overP99 = Percentile99(dOver);
            s.screenP99 = Percentile99(dScreen);
            return s;
        }

        // --- Dumps ---------------------------------------------------------------

        /// RGB of @p v (RGBA doubles, bottom row first) as a top-row-first 8-bit image, times @p gain.
        RGB ToImage(const std::vector<double> &v, int w, int h, double gain, bool difference, const std::vector<double> *other)
        {
            RGB img(size_t(w) * size_t(h) * 3);
            for (int y = 0; y < h; ++y)
            {
                for (int x = 0; x < w; ++x)
                {
                    const size_t src = (size_t(h - 1 - y) * size_t(w) + size_t(x)) * 4;
                    for (size_t c = 0; c < 3; ++c)
                    {
                        double value = v[src + c];
                        if (difference)
                        {
                            value = std::fabs(v[src + c] - (*other)[src + c]);
                        }
                        value = std::min(std::max(value * gain, 0.0), 1.0);
                        img[(size_t(y) * size_t(w) + size_t(x)) * 3 + c] = (unsigned char)(std::lround(value * 255.0));
                    }
                }
            }
            return img;
        }

        void Dump(const std::string &dir, const std::string &name, const std::vector<double> &over,
                  const std::vector<double> &screen, const std::vector<double> &ideal, int w, int h)
        {
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
            const std::string base = dir + "/" + name + "_";
            WritePNG(base + "over.png", ToImage(over, w, h, 1.0, false, nullptr), w, h);
            WritePNG(base + "ideal.png", ToImage(ideal, w, h, 1.0, false, nullptr), w, h);
            WritePNG(base + "screen.png", ToImage(screen, w, h, 1.0, false, nullptr), w, h);
            WritePNG(base + "diff.png", ToImage(over, w, h, 8.0, true, &ideal), w, h);
        }

        // --- The reference's own gate ----------------------------------------------

        /// One effect with one rect, a tap on its shared buffer, drawn to settle.
        typedef struct SingleRig
        {
            EdgeLightingEffect effect;
            std::shared_ptr<BufferTap> tap = std::make_shared<BufferTap>();
        } SingleRig;

        void DrawRig(SingleRig &rig, const Config &config, float dt)
        {
            rig.effect.SetConfig(config);
            rig.effect.Update(dt);
            RenderInTurn({&rig.effect}, FRAME_WIDTH, FRAME_HEIGHT);
            RenderInTurn({&rig.effect}, FRAME_WIDTH, FRAME_HEIGHT);
        }

        void InitRig(SingleRig &rig)
        {
            CreateEffect(rig.effect);
            rig.effect.AddRenderer(rig.tap);
        }

        /// Two coincident identical rects through the reference against one rect at
        /// twice the intensity, rendered by the library. Returns false on failure.
        bool ValidateReference()
        {
            std::printf("reference validation: two coincident rects summed through the inverse and the tone map\n"
                        "against one rect at 2x intensity (bound %.3g relative + %.3g absolute per channel)\n",
                        VALIDATE_REL, VALIDATE_ABS);
            bool ok = true;
            // The inverse against the tone map, exactly: c -> E -> c on a grid of texels.
            double roundTrip = 0.0;
            for (int r = 0; r <= 20; ++r)
            {
                for (int g = 0; g <= 20; ++g)
                {
                    for (int b = 0; b <= 20; ++b)
                    {
                        const Rgb c{0.97 * double(r) / 20.0, 0.97 * double(g) / 20.0, 0.97 * double(b) / 20.0};
                        bool clamped = false;
                        const Rgb back = ToneMap(InverseToneMap(c, clamped));
                        for (size_t k = 0; k < 3; ++k)
                        {
                            roundTrip = std::max(roundTrip, std::fabs(back[k] - c[k]));
                        }
                    }
                }
            }
            const bool roundOk = roundTrip < 1e-9;
            std::printf("  round trip ToneMap(Inverse(c)) over a 21^3 grid: worst %.3g %s\n", roundTrip,
                        roundOk ? "ok" : "FAIL");
            ok = ok && roundOk;
            for (int scene : {0, 3, 11})
            {
                Config one = BaseConfig();
                SCENES[scene].apply(one);
                one.neon.resolutionScale = NOTCH_SCALE;
                // No bloom: the glow's reach is glowRadius * (1 + bloomStrength * intensity), and the
                // pedestals and end fade follow it, so with a bloom 2x intensity is NOT 2x the
                // emission (measured: up to 3.3 levels off on `overdrive`). Without one every
                // term is linear in the intensity.
                one.neon.rects[0].bloomStrength = 0.0f;
                Config twice = one;
                twice.neon.rects[0].intensity *= 2.0f;
                SingleRig a;
                SingleRig b;
                SingleRig c;
                InitRig(a);
                InitRig(b);
                InitRig(c);
                DrawRig(a, one, DT);
                DrawRig(b, one, DT);
                DrawRig(c, twice, DT);
                if (!a.tap->ready || !b.tap->ready || !c.tap->ready || a.tap->data.size() != c.tap->data.size())
                {
                    std::printf("  %-12s FAIL: a shared buffer was not ready\n", SCENES[scene].id);
                    ok = false;
                    continue;
                }
                long clamped = 0;
                const std::vector<double> ideal = IdealOf({a.tap.get(), b.tap.get()}, clamped);
                double worstRatio = 0.0;
                double worstLevels = 0.0;
                long lit = 0;
                for (size_t i = 0; i < ideal.size(); ++i)
                {
                    const double ref = double(c.tap->data[i]);
                    const double err = std::fabs(ideal[i] - ref);
                    worstRatio = std::max(worstRatio, err / (VALIDATE_REL * std::fabs(ref) + VALIDATE_ABS));
                    worstLevels = std::max(worstLevels, err * 255.0);
                    lit += (i % 4 == 3 && ref > LIT_ALPHA) ? 1 : 0;
                }
                const bool pass = worstRatio <= 1.0 && lit > 1000;
                std::printf("  %-12s %s: %ld lit texels, worst error %.3f of the bound (%.4f levels), %ld texels clamped by the inverse\n",
                            SCENES[scene].id, pass ? "ok" : "FAIL", lit, worstRatio, worstLevels, clamped);
                ok = ok && pass;
            }
            return ok;
        }
    }

    int NotchCheck(int argc, char **argv)
    {
        std::string dumpDir;
        int frames = 4;
        for (int i = 2; i < argc; ++i)
        {
            if (std::strcmp(argv[i], "--dump") == 0 && i + 1 < argc)
            {
                dumpDir = argv[++i];
            }
            else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc)
            {
                frames = std::max(1, std::atoi(argv[++i]));
            }
        }

        const GLSession gl;
        std::printf("%s\n", RendererName().c_str());

        bool ok = ValidateReference();
        if (!ok)
        {
            std::printf("FAIL: the reference does not reproduce the library's 2x intensity; the notch numbers below "
                        "would not mean anything, so none are printed.\n");
            return 1;
        }

        std::printf("\nnotch: |over - ideal| and |screen - ideal| in 8-bit levels over the texels two rects light "
                    "(each alpha > 1/255), in the shared buffer (no cut, no cutoffs)\n");
        std::printf("%-9s %-5s %-5s %8s | %7s %7s | %7s %7s | %-24s | %s\n", "scene", "frame", "alpha>", "texels", "over.max", "over.p99",
                    "scr.max", "scr.p99", "over below ideal: levels", "over-ideal max per channel r g b a");
        bool sane = true;
        for (const NotchScene &scene : BuildScenes(frames))
        {
            EdgeLightingEffect multi;
            CreateEffect(multi);
            const std::shared_ptr<BufferTap> multiTap = std::make_shared<BufferTap>();
            multi.AddRenderer(multiTap);
            std::vector<std::unique_ptr<SingleRig>> rigs;
            for (size_t i = 0; i < scene.rects.size(); ++i)
            {
                rigs.emplace_back(new SingleRig());
                InitRig(*rigs.back());
            }
            for (int f = 0; f < scene.samples; ++f)
            {
                const float dt = f == 0 ? 0.0f : float(scene.stepSeconds);
                multi.SetConfig(MultiConfig(scene.rects));
                multi.Update(dt);
                for (size_t i = 0; i < rigs.size(); ++i)
                {
                    rigs[i]->effect.SetConfig(SingleConfig(scene.rects, i));
                    rigs[i]->effect.Update(dt);
                }
                RenderInTurn({&multi}, FRAME_WIDTH, FRAME_HEIGHT);
                RenderInTurn({&multi}, FRAME_WIDTH, FRAME_HEIGHT);
                std::vector<BufferTap *> taps;
                for (const std::unique_ptr<SingleRig> &r : rigs)
                {
                    RenderInTurn({&r->effect}, FRAME_WIDTH, FRAME_HEIGHT);
                    RenderInTurn({&r->effect}, FRAME_WIDTH, FRAME_HEIGHT);
                    taps.push_back(r->tap.get());
                }
                bool ready = multiTap->ready;
                for (const BufferTap *t : taps)
                {
                    ready = ready && t->ready && t->data.size() == multiTap->data.size();
                }
                if (!ready)
                {
                    std::printf("%-9s %-5d FAIL: a shared buffer was not ready\n", scene.id, f);
                    sane = false;
                    continue;
                }
                bool any = false;
                const std::vector<double> over = CombineOnCpu(taps, any);
                const double bufferError = BufferError(*multiTap, over, any);
                if (bufferError < 0.0 || bufferError > SANITY_MAX_RATIO)
                {
                    std::printf("%-9s %-5d FAIL: the multi-rect shared buffer differs from `over` (%.2f of the tolerance)\n",
                                scene.id, f, bufferError);
                    sane = false;
                }
                long clamped = 0;
                const std::vector<double> ideal = IdealOf(taps, clamped);
                const std::vector<double> screen = ScreenOf(taps);
                const int w = multiTap->texels.x;
                const int h = multiTap->texels.y;
                static const char *CHANNELS = "rgba";
                // Every texel two rects reach at all (alpha above one level), then only where both
                // glows are strong (alpha above 0.1, 26 levels): the first is mostly dark tail.
                for (const double threshold : {LIT_ALPHA, STRONG_ALPHA})
                {
                    const NotchStats s = Compare(taps, over, screen, ideal, w, h, threshold);
                    std::printf("%-9s %-5d %-5s %8ld | %8.2f %8.2f | %7.2f %7.2f | %6.2f at (%d,%d) %c %.4f<%.4f | %.2f %.2f %.2f %.2f%s\n",
                                scene.id, f, threshold == LIT_ALPHA ? "1/255" : "0.1", s.texels, s.overMax, s.overP99,
                                s.screenMax, s.screenP99, s.shortfall, s.shortX, s.shortY, CHANNELS[s.shortChannel],
                                s.shortOver, s.shortIdeal, s.overChannelMax[0], s.overChannelMax[1], s.overChannelMax[2],
                                s.overChannelMax[3], clamped ? " (inverse clamped)" : "");
                }
                std::fflush(stdout);
                if (!dumpDir.empty())
                {
                    char name[64];
                    std::snprintf(name, sizeof(name), "%s_f%02d", scene.id, f);
                    Dump(dumpDir, name, over, screen, ideal, w, h);
                }
            }
        }
        if (!dumpDir.empty())
        {
            std::printf("\nPNGs (buffer texels, rgb as stored over black, row 0 at the top; diff = |over - ideal| x 8) in %s\n",
                        dumpDir.c_str());
        }
        if (!sane)
        {
            std::printf("FAIL: the multi-rect shared buffer did not match the combine.\n");
            return 1;
        }
        std::printf("PASS (the reference validates; the numbers above are evidence, not judged)\n");
        return 0;
    }
}
