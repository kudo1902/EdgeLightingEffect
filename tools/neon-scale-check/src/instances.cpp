#include "instances.h"

#include "harness.h"
#include "scenes.h"

#include "core/shared-buffer-registry.h"
#include "core/shared-buffer.h"
#include "renderer/base-renderer.h"
#include "renderer/neon-renderer.h"
#include "util/capture-util.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace NeonScaleCheck
{
    namespace
    {
        const float DT = 1.0f / 60.0f;

        /// Frames per timed run of --time: frames are 0.04-0.6 ms here, so many are needed
        /// before a mean is steadier than the difference it is looking for.
        const int TIMED_FRAMES = 300;

        /// What moves between the frames of a case.
        typedef enum class Motion
        {
            STILL,
            HUE,
            INTENSITY,
        } Motion;

        const char *MotionName(Motion m)
        {
            return m == Motion::STILL ? "still" : (m == Motion::HUE ? "hue" : "intensity");
        }

        /// One rect of a case: its geometry and per-rect config (kept apart so
        /// the cases read as before; Group() folds them into a NeonRectConfig)
        /// and the layer scale it was built with (the group takes rects[0]'s).
        typedef struct RectSpec
        {
            RectGeometry geometry;
            NeonRectConfig neon;
            float scale = 0.5f;
        } RectSpec;

        NeonRectConfig AsRect(const RectSpec &spec)
        {
            NeonRectConfig r = spec.neon;
            r.geometry = spec.geometry;
            return r;
        }

        /// One case's rects, back to front, as the frame's own config: one
        /// group, the layer's scale being rects[0]'s.
        Config MultiConfig(const std::vector<RectSpec> &rects)
        {
            Config c = BaseConfig();
            c.neon.resolutionScale = rects[0].scale;
            c.neon.rects.clear();
            for (const RectSpec &spec : rects)
            {
                c.neon.rects.push_back(AsRect(spec));
            }
            return c;
        }

        /// Rect @p k alone, as the renderer draws it inside the stack: the
        /// layer's scale (the group's), and the opaque ALL only on the
        /// backmost enabled rect (D8).
        Config SingleConfig(const std::vector<RectSpec> &rects, size_t k)
        {
            size_t firstEnabled = rects.size();
            for (size_t i = 0; i < rects.size(); ++i)
            {
                if (rects[i].neon.enable)
                {
                    firstEnabled = i;
                    break;
                }
            }
            Config c = BaseConfig();
            c.neon.resolutionScale = rects[0].scale;
            c.neon.rects[0] = AsRect(rects[k]);
            if (k != firstEnabled && c.neon.rects[0].opaqueMode == OpaqueMode::ALL)
            {
                c.neon.rects[0].opaqueMode = OpaqueMode::NONE;
            }
            return c;
        }

        /// The frame the rects of a case are in at @p frame: the hue rates and
        /// intensity pulses of the motion, and the on / off schedule.
        std::vector<RectSpec> RectsAt(const std::vector<RectSpec> &base, Motion motion, int frame, int variant,
                                      bool schedule = true)
        {
            std::vector<RectSpec> rects = base;
            static const float HUE_RATES[] = {0.5f, -0.3f, 0.2f, 0.7f};
            for (size_t i = 0; i < rects.size(); ++i)
            {
                NeonRectConfig &n = rects[i].neon;
                if (motion == Motion::HUE)
                {
                    n.hueRotationRate = HUE_RATES[i];
                }
                else if (motion == Motion::INTENSITY)
                {
                    n.intensity = base[i].neon.intensity * (1.0f + 0.1f * std::sin(0.7f * float(frame) + float(i)));
                }
            }
            // Rect 1 off for frames 8-11; with the third variant of three,
            // rect 0 off for 12-13 too (the next rect becomes the back one).
            if (!schedule)
            {
                return rects;
            }
            if (rects.size() > 1 && frame >= 8 && frame < 12)
            {
                rects[1].neon.enable = false;
            }
            if (variant % 3 == 2 && frame >= 12 && frame < 14)
            {
                rects[0].neon.enable = false;
            }
            return rects;
        }

        /// The z-ordered stack of one variant: @p count overlapping rects, each
        /// from another scene of the page, spread so each overlaps the next.
        std::vector<RectSpec> BuildRects(int count, int variant, float scale)
        {
            const int sceneCount = int(sizeof(SCENES) / sizeof(SCENES[0]));
            std::vector<RectSpec> rects;
            for (int i = 0; i < count; ++i)
            {
                Config c = BaseConfig();
                SCENES[(variant * 5 + i * 7) % sceneCount].apply(c);
                RectGeometry &g = c.neon.rects[0].geometry;
                g.width = 420.0f + 70.0f * float((i + variant) % 4);
                g.height = 240.0f + 50.0f * float((i * 2 + variant) % 3);
                g.position = glm::vec2(80.0f + 190.0f * float(i), 60.0f + 120.0f * float((i + variant) % 3));
                g.cornerRadius = (i + variant) % 4 == 0 ? 0.0f : 18.0f + 9.0f * float(i);
                NeonRectConfig &n = c.neon.rects[0];
                // One-sided glow, cutoffs and arcs on the second and third.
                if (i == 1 && variant % 2 == 0)
                {
                    n.glowSide = GlowSide::OUTSIDE;
                    n.outsideCutoff = Cutoff{true, 18.0f, 4.0f};
                }
                if (i == 2)
                {
                    n.insideCutoff = Cutoff{variant % 2 == 1, 10.0f, 3.0f};
                    Arc a;
                    a.start = 0.1f * float(variant);
                    a.length = 0.35f;
                    n.arcs = {a};
                }
                if (i == 3)
                {
                    SegmentBoost s;
                    s.position = 0.3f;
                    s.length = 0.1f;
                    s.boost = 1.5f;
                    n.segmentBoosts = {s};
                }
                // Fills: ALL on the back rect of every third variant, a card on
                // the rest, none elsewhere. ALL elsewhere is the demotion
                // case, below.
                if (i == 0 && variant % 3 == 0)
                {
                    n.opaqueMode = OpaqueMode::ALL;
                    n.opaqueColor = glm::vec4(0.04f, 0.05f, 0.09f, 1.0f);
                }
                else if (i == 1 && variant % 3 == 1)
                {
                    n.opaqueMode = OpaqueMode::INSIDE;
                    n.opaqueColor = glm::vec4(0.12f, 0.1f, 0.16f, 1.0f);
                }
                else if (i == 2 && variant % 3 == 2)
                {
                    n.opaqueMode = OpaqueMode::BOTH;
                    n.opaqueColor = glm::vec4(0.1f, 0.14f, 0.1f, 0.8f);
                }
                else if (i == 1 && variant % 3 == 2)
                {
                    // Demoted: ALL on a rect that is not the back one.
                    n.opaqueMode = OpaqueMode::ALL;
                    n.opaqueColor = glm::vec4(0.3f, 0.0f, 0.0f, 1.0f);
                }
                else
                {
                    n.opaqueMode = OpaqueMode::NONE;
                }
                RectSpec spec;
                spec.geometry = c.neon.rects[0].geometry;
                spec.neon = c.neon.rects[0];
                spec.scale = scale;
                rects.push_back(spec);
            }
            return rects;
        }

        /// An effect with the neon only, its skips set to @p bypass.
        void CreateWithBypass(EdgeLightingEffect &effect, uint32_t bypass)
        {
            CreateEffect(effect);
            for (const std::shared_ptr<BaseRenderer> &r : effect.GetRenderers())
            {
                if (const std::shared_ptr<NeonRenderer> neon = std::dynamic_pointer_cast<NeonRenderer>(r))
                {
                    neon->SetBypass(bypass);
                }
            }
        }

        /// Render @p effects in turn onto one target cleared to transparent
        /// black, as a host drawing several effects into one frame would.
        RGBA RenderInTurn(const std::vector<EdgeLightingEffect *> &effects, int width, int height)
        {
            OffscreenCapture capture;
            capture.Begin(width, height);
            glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            for (EdgeLightingEffect *effect : effects)
            {
                effect->Render(width, height);
            }
            CaptureUtil::Image image;
            capture.Read(image);
            capture.End();
            return image.pixels;
        }


        /// Mean frame time of @p count rects as one effect (@p together) or as
        /// @p count effects drawn in turn - the minimum over 5 runs of TIMED_FRAMES frames
        /// after 5 warm-up frames, glFinish to glFinish, with the motion's
        /// SetConfig + Update inside the timed region as `time` does. @p cpuMs
        /// receives the mean time the frames' calls took to RETURN, before
        /// glFinish: the library's CPU path.
        double TimeFrames(int count, float scale, Motion motion, bool together, double &cpuMs)
        {
            const std::vector<RectSpec> base = BuildRects(count, 0, scale);
            double best = 1e30;
            double bestCpu = 1e30;
            for (int run = 0; run < 5; ++run)
            {
                EdgeLightingEffect multi;
                std::vector<std::unique_ptr<EdgeLightingEffect>> singles;
                if (together)
                {
                    CreateWithBypass(multi, 0);
                }
                else
                {
                    for (int i = 0; i < count; ++i)
                    {
                        singles.emplace_back(new EdgeLightingEffect());
                        CreateWithBypass(*singles.back(), 0);
                    }
                }
                OffscreenCapture capture;
                capture.Begin(FRAME_WIDTH, FRAME_HEIGHT);
                int frame = 0;
                double cpu = 0.0;
                auto draw = [&]()
                {
                    const std::vector<RectSpec> rects = RectsAt(base, motion, frame, 0, false);
                    const auto t0 = std::chrono::high_resolution_clock::now();
                    if (together)
                    {
                        multi.SetConfig(MultiConfig(rects));
                        multi.Update(DT);
                        multi.Render(FRAME_WIDTH, FRAME_HEIGHT);
                    }
                    else
                    {
                        for (size_t i = 0; i < singles.size(); ++i)
                        {
                            singles[i]->SetConfig(SingleConfig(rects, i));
                            singles[i]->Update(DT);
                            singles[i]->Render(FRAME_WIDTH, FRAME_HEIGHT);
                        }
                    }
                    cpu += std::chrono::duration<double, std::milli>(std::chrono::high_resolution_clock::now() - t0).count();
                    ++frame;
                };
                for (int i = 0; i < 5; ++i)
                {
                    draw();
                }
                glFinish();
                cpu = 0.0;
                const auto start = std::chrono::high_resolution_clock::now();
                for (int i = 0; i < TIMED_FRAMES; ++i)
                {
                    draw();
                }
                glFinish();
                const double ms =
                    std::chrono::duration<double, std::milli>(std::chrono::high_resolution_clock::now() - start).count() /
                    double(TIMED_FRAMES);
                capture.End();
                best = std::min(best, ms);
                bestCpu = std::min(bestCpu, cpu / double(TIMED_FRAMES));
            }
            cpuMs = bestCpu;
            return best;
        }

        /// The `--time` table: one effect holding N rects against N effects
        /// holding one each, drawn in turn. Hue and intensity run every rect's
        /// motion; every frame is a SetConfig on a changed config.
        void TimeTable()
        {
            std::printf("\nframe time, ms (min of 5 runs of 300 frames; cpu = the calls' own time before glFinish)\n");
            std::printf("%-5s %-9s %-6s %9s %9s %7s %9s %9s\n", "rects", "motion", "scale", "together", "in turn", "ratio",
                        "cpu tog.", "cpu turn");
            static const float SCALES_TIMED[] = {0.5f, 1.0f};
            for (float scale : SCALES_TIMED)
            {
                for (Motion motion : {Motion::STILL, Motion::HUE, Motion::INTENSITY})
                {
                    for (int count = 1; count <= 4; ++count)
                    {
                        double cpuTogether = 0.0;
                        double cpuTurn = 0.0;
                        const double together = TimeFrames(count, scale, motion, true, cpuTogether);
                        const double turn = TimeFrames(count, scale, motion, false, cpuTurn);
                        std::printf("%-5d %-9s %-6.2f %9.3f %9.3f %7.3f %9.3f %9.3f\n", count, MotionName(motion), scale,
                                    together, turn, together / turn, cpuTogether, cpuTurn);
                        std::fflush(stdout);
                    }
                }
            }
        }


        /// Per-pixel noise of the dark tail: the variance of a channel about its own
        /// 9x9 box mean, over pixels whose 9x9 box mean is in [@p lo, @p hi] levels.
        /// A smooth gradient dithered by +/- half a level has a floor of about 1/12
        /// of a level squared; two layers that each add the SAME noise pattern
        /// (the output dither is a function of the pixel only) can raise it further.
        double TailNoise(const RGBA &img, int channel, double lo, double hi, long &pixels)
        {
            const int R = 4;
            double sum = 0.0;
            pixels = 0;
            for (int y = R; y < FRAME_HEIGHT - R; y += 2)
            {
                for (int x = R; x < FRAME_WIDTH - R; x += 2)
                {
                    double mean = 0.0;
                    for (int dy = -R; dy <= R; ++dy)
                    {
                        for (int dx = -R; dx <= R; ++dx)
                        {
                            mean += img[(size_t(y + dy) * FRAME_WIDTH + size_t(x + dx)) * 4 + size_t(channel)];
                        }
                    }
                    mean /= double((2 * R + 1) * (2 * R + 1));
                    if (mean < lo || mean > hi)
                    {
                        continue;
                    }
                    const double d = double(img[(size_t(y) * FRAME_WIDTH + size_t(x)) * 4 + size_t(channel)]) - mean;
                    sum += d * d;
                    ++pixels;
                }
            }
            return pixels ? sum / double(pixels) : 0.0;
        }

        /// `--dither`: plan section 8's question. Two coincident rects against
        /// one, and against the same two as separate rects drawn apart, on the
        /// glow's dark tail.
        void DitherProbe()
        {
            std::printf("\ndither in overlaps: noise variance of the dark tail about a 9x9 mean (levels^2)\n");
            for (int scene : {3, 0, 11})
            {
                Config one = BaseConfig();
                SCENES[scene].apply(one);
                one.neon.resolutionScale = 0.5f;
                Config two = one;
                two.neon.rects.push_back(one.neon.rects[0]);
                // The same light from ONE rect at twice the intensity - the noise a
                // single layer's dither gives the same tail value.
                Config twice = one;
                twice.neon.rects[0].intensity *= 2.0f;
                EdgeLightingEffect a;
                EdgeLightingEffect b;
                EdgeLightingEffect c;
                CreateEffect(a);
                CreateEffect(b);
                CreateEffect(c);
                a.SetConfig(one);
                a.Update(DT);
                b.SetConfig(two);
                b.Update(DT);
                c.SetConfig(twice);
                c.Update(DT);
                RenderInTurn({&a}, FRAME_WIDTH, FRAME_HEIGHT);
                const RGBA ia = RenderInTurn({&a}, FRAME_WIDTH, FRAME_HEIGHT);
                RenderInTurn({&b}, FRAME_WIDTH, FRAME_HEIGHT);
                const RGBA ib = RenderInTurn({&b}, FRAME_WIDTH, FRAME_HEIGHT);
                RenderInTurn({&c}, FRAME_WIDTH, FRAME_HEIGHT);
                const RGBA ic = RenderInTurn({&c}, FRAME_WIDTH, FRAME_HEIGHT);
                for (int channel = 0; channel < 3; ++channel)
                {
                    long pa = 0;
                    long pb = 0;
                    long pc = 0;
                    // Pixels where the doubled tail sits at 2-6 levels.
                    const double va = TailNoise(ia, channel, 1.0, 3.0, pa);
                    const double vb = TailNoise(ib, channel, 2.0, 6.0, pb);
                    const double vc = TailNoise(ic, channel, 2.0, 6.0, pc);
                    if (pa > 2000 && pb > 2000 && pc > 2000)
                    {
                        std::printf("  %-10s ch %d: one rect %.3f (%ld px), two coincident rects %.3f (%ld px), "
                                    "one rect at 2x intensity %.3f (%ld px)\n",
                                    SCENES[scene].id, channel, va, pa, vb, pb, vc, pc);
                    }
                }
            }
        }

        /// The neon's shared buffer as a reader's Render is handed it, read back as
        /// floats (RGBA, bottom row first). Draws nothing; one per effect.
        class BufferTap : public BaseRenderer
        {
        public:
            bool Initialize() override { return true; }
            void Update(float, double, const Config &) override {}
            void OnConfigChanged(const Config &) override {}
            RendererLayer GetLayer() const override { return RendererLayer::CUSTOM; }
            void Render(int, int, double, const Config &) override
            {
                const std::shared_ptr<const SharedBuffer> buffer = GetSharedBufferRegistry()->Find(SharedBufferId::NEON);
                ready = buffer && buffer->IsReady();
                texels = ready ? buffer->GetTexels() : glm::ivec2(0);
                data.clear();
                if (!ready)
                {
                    return;
                }
                data.assign(size_t(texels.x) * size_t(texels.y) * 4, 0.0f);
                GLint previous = 0;
                glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previous);
                GLuint fbo = 0;
                glGenFramebuffers(1, &fbo);
                glBindFramebuffer(GL_FRAMEBUFFER, fbo);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, buffer->GetTextureId(), 0);
                if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE)
                {
                    glPixelStorei(GL_PACK_ALIGNMENT, 1);
                    glReadPixels(0, 0, texels.x, texels.y, GL_RGBA, GL_FLOAT, data.data());
                }
                glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(previous));
                glDeleteFramebuffers(1, &fbo);
            }

            bool ready = false;
            glm::ivec2 texels{0};
            std::vector<float> data;
        };

        /// The shared buffer the rects' own single-rect effects would give,
        /// combined on the CPU as the combine pass does: back to front,
        /// premultiplied over, in double. A rect that is not drawing adds
        /// nothing. Empty (and @p any false) when no rect drew.
        std::vector<double> CombineOnCpu(const std::vector<BufferTap *> &taps, bool &any)
        {
            std::vector<double> out;
            any = false;
            for (const BufferTap *tap : taps)
            {
                if (!tap->ready)
                {
                    continue;
                }
                if (!any)
                {
                    out.assign(tap->data.size(), 0.0);
                    any = true;
                }
                for (size_t i = 0; i + 3 < tap->data.size() && i + 3 < out.size(); i += 4)
                {
                    const double a = double(tap->data[i + 3]);
                    for (size_t k = 0; k < 4; ++k)
                    {
                        out[i + k] = double(tap->data[i + k]) + out[i + k] * (1.0 - a);
                    }
                }
            }
            return out;
        }

        /// How far @p tap's buffer is from @p reference, as the worst ratio of
        /// the error to the tolerance (half-float rounding of a few blend
        /// operations: 4e-3 relative plus 1e-5 absolute); > 1 fails. -1 when
        /// readiness or size disagree.
        double BufferError(const BufferTap &tap, const std::vector<double> &reference, bool referenceReady)
        {
            if (tap.ready != referenceReady)
            {
                return -1.0;
            }
            if (!tap.ready)
            {
                return 0.0;
            }
            if (tap.data.size() != reference.size())
            {
                return -1.0;
            }
            double worst = 0.0;
            for (size_t i = 0; i < reference.size(); ++i)
            {
                const double err = std::fabs(double(tap.data[i]) - reference[i]);
                worst = std::max(worst, err / (4e-3 * std::fabs(reference[i]) + 1e-5));
            }
            return worst;
        }

        int Differences(const RGBA &a, const RGBA &b, long &differing)
        {
            int worst = 0;
            differing = 0;
            if (a.size() != b.size())
            {
                differing = -1;
                return 255;
            }
            for (size_t i = 0; i < a.size(); i += 4)
            {
                int d = 0;
                for (size_t k = 0; k < 4; ++k)
                {
                    d = std::max(d, std::abs(int(a[i + k]) - int(b[i + k])));
                }
                worst = std::max(worst, d);
                differing += d != 0;
            }
            return worst;
        }
    }

    int InstancesCheck(int argc, char **argv)
    {
        int variants = 6;
        int frames = 16;
        std::string dumpDir;
        uint32_t bypass = 0;
        bool timed = false;
        bool dither = false;
        for (int i = 2; i < argc; ++i)
        {
            if (std::strcmp(argv[i], "--variants") == 0 && i + 1 < argc)
            {
                variants = std::max(1, std::atoi(argv[++i]));
            }
            else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc)
            {
                frames = std::max(1, std::atoi(argv[++i]));
            }
            else if (std::strcmp(argv[i], "--dither") == 0)
            {
                dither = true;
            }
            else if (std::strcmp(argv[i], "--time") == 0)
            {
                timed = true;
            }
            else if (std::strcmp(argv[i], "--bypass") == 0 && i + 1 < argc)
            {
                bypass = uint32_t(std::strtoul(argv[++i], nullptr, 0));
            }
            else if (std::strcmp(argv[i], "--dump") == 0 && i + 1 < argc)
            {
                dumpDir = argv[++i];
            }
        }

        const GLSession gl;
        std::printf("%s\n", RendererName().c_str());

        static const float CASE_SCALES[] = {1.0f, 0.5f};
        static const Motion MOTIONS[] = {Motion::STILL, Motion::HUE, Motion::INTENSITY};
        int cases = 0;
        int failedCases = 0;
        long framesChecked = 0;
        long litFrames = 0;
        long buffersChecked = 0;
        long badBuffers = 0;
        double worstBufferError = 0.0;
        for (int count = 2; count <= 4; ++count)
        {
            for (float scale : CASE_SCALES)
            {
                for (Motion motion : MOTIONS)
                {
                    for (int variant = 0; variant < variants; ++variant)
                    {
                        ++cases;
                        const std::vector<RectSpec> base = BuildRects(count, variant, scale);
                        EdgeLightingEffect multi;
                        CreateWithBypass(multi, bypass);
                        std::vector<std::unique_ptr<EdgeLightingEffect>> singles;
                        for (int i = 0; i < count; ++i)
                        {
                            singles.emplace_back(new EdgeLightingEffect());
                            CreateWithBypass(*singles.back(), bypass);
                        }
                        std::vector<EdgeLightingEffect *> singlePtrs;
                        for (const std::unique_ptr<EdgeLightingEffect> &s : singles)
                        {
                            singlePtrs.push_back(s.get());
                        }
                        // A reader of the shared buffer on every effect: the
                        // multi-rect one must hold what the singles' buffers
                        // combine to.
                        const std::shared_ptr<BufferTap> multiTap = std::make_shared<BufferTap>();
                        multi.AddRenderer(multiTap);
                        std::vector<std::shared_ptr<BufferTap>> singleTaps;
                        for (const std::unique_ptr<EdgeLightingEffect> &s : singles)
                        {
                            singleTaps.push_back(std::make_shared<BufferTap>());
                            s->AddRenderer(singleTaps.back());
                        }

                        int worst = 0;
                        int badFrames = 0;
                        for (int f = 0; f < frames; ++f)
                        {
                            const std::vector<RectSpec> rects = RectsAt(base, motion, f, variant);
                            multi.SetConfig(MultiConfig(rects));
                            multi.Update(DT);
                            for (size_t i = 0; i < singles.size(); ++i)
                            {
                                singles[i]->SetConfig(SingleConfig(rects, i));
                                singles[i]->Update(DT);
                            }
                            const RGBA a = RenderInTurn({&multi}, FRAME_WIDTH, FRAME_HEIGHT);
                            const RGBA b = RenderInTurn(singlePtrs, FRAME_WIDTH, FRAME_HEIGHT);
                            long differing = 0;
                            const int diff = Differences(a, b, differing);
                            ++framesChecked;
                            for (size_t i = 3; i < a.size(); i += 4)
                            {
                                if (a[i] != 0)
                                {
                                    ++litFrames;
                                    break;
                                }
                            }
                            worst = std::max(worst, diff);

                            // The shared buffer against the singles' combined.
                            std::vector<BufferTap *> tapPtrs;
                            for (const std::shared_ptr<BufferTap> &t : singleTaps)
                            {
                                tapPtrs.push_back(t.get());
                            }
                            bool anyReady = false;
                            const std::vector<double> expected = CombineOnCpu(tapPtrs, anyReady);
                            const double bufferError = BufferError(*multiTap, expected, anyReady);
                            ++buffersChecked;
                            worstBufferError = std::max(worstBufferError, bufferError);
                            if (bufferError < 0.0 || bufferError > 1.0)
                            {
                                ++badBuffers;
                                ++badFrames;
                                if (badBuffers <= 5)
                                {
                                    std::printf("  BUFFER %d rects scale %.2f %s variant %d frame %d: %s (error %.2f of the tolerance)\n",
                                                count, scale, MotionName(motion), variant, f,
                                                bufferError < 0.0 ? "readiness or size differs" : "texels differ",
                                                bufferError);
                                }
                            }
                            if (diff != 0)
                            {
                                ++badFrames;
                                if (badFrames <= 3)
                                {
                                    std::printf("  DIFF %d rects scale %.2f %s variant %d frame %d: max %d, %ld px\n",
                                                count, scale, MotionName(motion), variant, f, diff, differing);
                                    if (!dumpDir.empty())
                                    {
                                        char name[256];
                                        std::snprintf(name, sizeof(name), "%s/inst_n%d_s%.2f_%s_v%d_f%02d_", dumpDir.c_str(),
                                                      count, scale, MotionName(motion), variant, f);
                                        WritePNG4(std::string(name) + "multi.png", a, FRAME_WIDTH, FRAME_HEIGHT);
                                        WritePNG4(std::string(name) + "single.png", b, FRAME_WIDTH, FRAME_HEIGHT);
                                    }
                                }
                            }
                        }
                        if (badFrames)
                        {
                            ++failedCases;
                        }
                        std::printf("%d rects scale %.2f %-9s variant %d: %s (worst %d)\n", count, scale,
                                    MotionName(motion), variant, badFrames ? "FAIL" : "ok", worst);
                        std::fflush(stdout);
                    }
                }
            }
        }
        std::printf("\n%d case(s), %ld frame(s) compared, %ld with light\n", cases, framesChecked, litFrames);
        std::printf("shared buffer: %ld frame(s) against the single-rect buffers combined on the CPU, worst error "
                    "%.3f of the half-float tolerance, %ld outside it\n",
                    buffersChecked, worstBufferError, badBuffers);
        if (dither)
        {
            DitherProbe();
        }
        if (timed)
        {
            TimeTable();
        }
        if (failedCases)
        {
            std::printf("FAIL: %d case(s) differ from the rects drawn separately.\n", failedCases);
            return 1;
        }
        std::printf("PASS\n");
        return 0;
    }
}
