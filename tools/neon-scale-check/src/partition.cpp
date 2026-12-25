#include "modes.h"
#include "config-shapes.h"

#include "harness.h"
#include "pass-recorder.h"

#include "renderer/neon/neon-tuning.h"

#include "gl/gl-header.h"
#include "gl/capture-util.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>

namespace NeonScaleCheck
{
    namespace
    {
        using NeonTools::DrawRecord;
        using NeonTools::PassKind;
        using NeonTools::PassRecorder;

        /// Frame sizes the configs are drawn at: the common ones, plus an odd
        /// size so no edge sits on a convenient pixel grid.
        const int FRAME_SIZES[][2] = {{640, 360}, {800, 600}, {1280, 720}, {1366, 768}, {1920, 1080}, {333, 517}};
        const int FRAME_SIZE_COUNT = sizeof(FRAME_SIZES) / sizeof(FRAME_SIZES[0]);

        /// How many failing configs are printed in full.
        const int REPORT_LIMIT = 5;

        /// Draws per pixel in the coverage target: each draw adds this to its
        /// channel, so an RGBA8 channel counts up to three draws exactly.
        const float COVERAGE_STEP = 0.25f;

        /// Uniform floats from mt19937's raw 32 bits, written out rather than
        /// through std::uniform_real_distribution, whose output differs between
        /// standard libraries. A seed then names the same configs on every
        /// platform, so a failure on one machine reproduces on another.
        class Random
        {
        public:
            explicit Random(uint32_t seed)
                : mEngine(seed)
            {
            }

            float Uniform(float lo, float hi)
            {
                return lo + (hi - lo) * static_cast<float>(mEngine() >> 8) * (1.0f / 16777216.0f);
            }

            uint32_t Pick(uint32_t count) { return mEngine() % count; }

        private:
            std::mt19937 mEngine;
        };

        /// One random config, and the frame it is drawn into.
        /// Everything that shapes the ring or the blit area varies: the rect's
        /// size, fractional position (off screen too), corner radius and
        /// winding, the line, the glow's reach, the glow side and both
        /// cutoffs, and the scale itself - except the configs @p forcedScale pins
        /// (> 0), which are the two scales a random draw in [0.05, 0.99] never
        /// hits: the default 0.5 and 1.0.
        Config RandomConfig(Random &generator, int &width, int &height, float forcedScale)
        {
            const int *size = FRAME_SIZES[generator.Pick(FRAME_SIZE_COUNT)];
            width = size[0];
            height = size[1];
            const float w = static_cast<float>(width);
            const float h = static_cast<float>(height);

            Config c;
            c.debug.showWireframe = false;
            c.neon.enable = true;
            c.neon.rects[0].hueRotationRate = 0.0f;
            c.neon.rects[0].colorTransitionDuration = 0.0f;
            c.shapes[0].geometry.width = generator.Uniform(8.0f, w * 1.1f);
            c.shapes[0].geometry.height = generator.Uniform(8.0f, h * 1.1f);
            c.shapes[0].geometry.position = glm::vec2(generator.Uniform(-0.3f * w, 0.9f * w), generator.Uniform(-0.3f * h, 0.9f * h));
            c.shapes[0].geometry.cornerRadius = generator.Uniform(0.0f, 0.6f * std::min(c.shapes[0].geometry.width, c.shapes[0].geometry.height));
            c.shapes[0].geometry.winding = generator.Pick(2) ? Winding::CLOCKWISE : Winding::COUNTER_CLOCKWISE;
            const float falloffs[] = {0.3f, 0.5f, 1.0f, 2.0f, 4.0f};
            c.neon.rects[0].lineWidth = generator.Uniform(0.0f, 20.0f);
            c.neon.rects[0].filamentFalloff = falloffs[generator.Pick(5)];
            c.neon.rects[0].glowRadius = generator.Uniform(0.0f, 40.0f);
            c.neon.rects[0].bloomStrength = generator.Uniform(0.0f, 1.5f);
            c.neon.rects[0].intensity = generator.Uniform(0.2f, 2.0f);
            c.shapes[0].glowSide = static_cast<GlowSide>(generator.Pick(3));
            c.shapes[0].glowSideSoftness = generator.Uniform(0.0f, 12.0f);
            c.neon.rects[0].insideCutoff = Cutoff{generator.Pick(3) == 0, generator.Uniform(0.0f, 80.0f), generator.Uniform(0.0f, 30.0f)};
            c.neon.rects[0].outsideCutoff = Cutoff{generator.Pick(3) == 0, generator.Uniform(0.0f, 80.0f), generator.Uniform(0.0f, 30.0f)};
            // Always drawn, so the stream (and every other field of every
            // config) is the one a given seed always named; a forced scale
            // then replaces it.
            const float randomScale = generator.Uniform(0.05f, 0.99f);
            c.neon.resolutionScale = forcedScale > 0.0f ? forcedScale : randomScale;
            return c;
        }

        typedef struct Coverage
        {
            long covered = 0; ///< Pixels drawn by the blit or the ring.
            long overlap = 0; ///< Pixels drawn more than once.
            long seamGap = 0; ///< Uncovered pixels with the ring on one side and the blit on the other.
        } Coverage;

        /// Replay @p blit and @p ring - their own vertex arrays and recorded
        /// uMVP, through neon.vert, so the same pixels as the real draws - into
        /// one target, additively, the blit counting in red and the ring in
        /// green, and count what lands where.
        ///
        /// A seam gap is only flagged BETWEEN the two: an uncovered pixel with
        /// ring within two pixels on one side and blit on the other. An
        /// uncovered strip with the ring on both sides is legitimate - the
        /// ring's hole, left undrawn where nothing past an inside cutoff can be
        /// lit - and counting it would fail correct frames.
        Coverage MeasureCoverage(const DrawRecord *blit, const DrawRecord *ring, int width, int height)
        {
            OffscreenCapture target;
            target.Begin(width, height);
            glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            glEnable(GL_BLEND);
            glBlendFunc(GL_ONE, GL_ONE);
            if (blit)
            {
                PassRecorder::Redraw(*blit, glm::vec4(COVERAGE_STEP, 0.0f, 0.0f, 0.0f), false);
            }
            if (ring)
            {
                PassRecorder::Redraw(*ring, glm::vec4(0.0f, COVERAGE_STEP, 0.0f, 0.0f), false);
            }
            CaptureUtil::Image image;
            target.Read(image);
            target.End();
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

            const int step = static_cast<int>(COVERAGE_STEP * 255.0f + 0.5f);
            auto draws = [&](int x, int y, int channel) {
                if (x < 0 || y < 0 || x >= width || y >= height)
                {
                    return 0;
                }
                return (image.pixels[(static_cast<size_t>(y) * width + x) * 4 + channel] + step / 2) / step;
            };
            auto seamAcross = [&](int x, int y, int dx, int dy) {
                for (int before = 1; before <= 2; ++before)
                {
                    for (int after = 1; before + after <= 3; ++after)
                    {
                        const int x0 = x - dx * before;
                        const int y0 = y - dy * before;
                        const int x1 = x + dx * after;
                        const int y1 = y + dy * after;
                        if ((draws(x0, y0, 1) && draws(x1, y1, 0)) || (draws(x0, y0, 0) && draws(x1, y1, 1)))
                        {
                            return true;
                        }
                    }
                }
                return false;
            };

            Coverage coverage;
            for (int y = 0; y < height; ++y)
            {
                for (int x = 0; x < width; ++x)
                {
                    const int count = draws(x, y, 0) + draws(x, y, 1);
                    if (count >= 1)
                    {
                        ++coverage.covered;
                    }
                    if (count >= 2)
                    {
                        ++coverage.overlap;
                    }
                    if (count == 0 && (seamAcross(x, y, 1, 0) || seamAcross(x, y, 0, 1)))
                    {
                        ++coverage.seamGap;
                    }
                }
            }
            return coverage;
        }

        // --- Several rects: the summed glow's predicate partition -------------
        // With two or more rects drawing, one blit and each rect's ring split
        // the frame by predicates in the shaders (neon-batch.glsl), not by
        // vertex arrays, so there is nothing to replay: the real draws count
        // themselves in the stencil buffer. No pixel may be drawn twice, and
        // every pixel some rect's own effect lights alone - through the
        // single-rect meshes, so the two share no predicate - must be drawn.
        // The converse is not required: a single ring discards past its cut,
        // where the summed one still writes the other rects' light (0 where
        // there is none), so those pixels are reported, not failed. A pixel a
        // single draws as nothing is not missing either: its band's outermost
        // column, snapped by the rasteriser and not by the shader's box test.

        /// Add, per pixel, the draws one frame of @p config made onto the
        /// caller's framebuffer to @p counts. Returns false if the frame's
        /// stencil attachment could not be made. With @p lit, mark in it the
        /// pixels the frame left lit (alpha above 0).
        bool CountDraws(EdgeLightingEffect &effect, const Config &config, int width, int height,
                        std::vector<uint8_t> &counts, std::vector<uint8_t> *lit = nullptr)
        {
            effect.SetConfig(config);
            effect.Update(0.0f);

            GLuint framebuffer = 0;
            GLuint buffers[2] = {0, 0};
            glGenFramebuffers(1, &framebuffer);
            glGenRenderbuffers(2, buffers);
            glBindRenderbuffer(GL_RENDERBUFFER, buffers[0]);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, width, height);
            glBindRenderbuffer(GL_RENDERBUFFER, buffers[1]);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width, height);
            glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, buffers[0]);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, buffers[1]);
            const bool complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
            if (complete)
            {
                glViewport(0, 0, width, height);
                glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
                glClearStencil(0);
                glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
                PassRecorder::SetStencilCount(true);
                PassRecorder::Begin();
                effect.Render(width, height);
                PassRecorder::End();
                PassRecorder::SetStencilCount(false);
                std::vector<uint8_t> drawn(size_t(width) * size_t(height), 0);
                glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
                glPixelStorei(GL_PACK_ALIGNMENT, 1);
                glReadPixels(0, 0, width, height, GL_STENCIL_INDEX, GL_UNSIGNED_BYTE, drawn.data());
                for (size_t i = 0; i < drawn.size(); ++i)
                {
                    counts[i] = static_cast<uint8_t>(counts[i] + drawn[i]);
                }
                if (lit)
                {
                    std::vector<uint8_t> rgba(drawn.size() * 4, 0);
                    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
                    for (size_t i = 0; i < drawn.size(); ++i)
                    {
                        (*lit)[i] = static_cast<uint8_t>((*lit)[i] | (rgba[i * 4 + 3] != 0));
                    }
                }
            }
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glDeleteRenderbuffers(2, buffers);
            glDeleteFramebuffers(1, &framebuffer);
            return complete;
        }

        /// Random configs of @p least .. @p most overlapping rects. Returns the
        /// number that failed, or -1 if nothing could be tested.
        ///
        /// Past four rects the later ones draw over the summed frame by
        /// design, each with its own rect's meshes. So the partition is of
        /// what is left after taking each later rect's own single-rect draws
        /// from the count: that must be the four's partition, 0 or 1 per pixel
        /// (below 0 a later rect did not draw where it draws alone), and 1 on
        /// every pixel one of the four lights alone.
        int PartitionRects(int configs, uint32_t seed, int least, int most)
        {
            const int SUMMED_RECTS = 4;
            EdgeLightingEffect multi;
            CreateEffect(multi);
            EdgeLightingEffect single;
            CreateEffect(single);
            Random generator(seed + 7919u);
            long covered = 0;
            long overlap = 0;
            long missing = 0;
            long extra = 0;
            int summed = 0;
            int failing = 0;
            for (int i = 0; i < configs; ++i)
            {
                int width = 0;
                int height = 0;
                const float forcedScale = (i % 10 == 0) ? 0.5f : ((i % 10 == 1) ? 1.0f : 0.0f);
                Config group = RandomConfig(generator, width, height, forcedScale);
                const int count = least + static_cast<int>(generator.Pick(uint32_t(most - least + 1)));
                std::vector<Config> alone{group};
                for (int k = 1; k < count; ++k)
                {
                    int w = 0;
                    int h = 0;
                    Config other = RandomConfig(generator, w, h, forcedScale);
                    other.neon.resolutionScale = group.neon.resolutionScale;
                    // Sized and placed by this config's own frame, about the
                    // first rect, so the rects cross.
                    RectGeometry &g = other.shapes[0].geometry;
                    const RectGeometry &first = group.shapes[0].geometry;
                    g.width = generator.Uniform(8.0f, static_cast<float>(width) * 0.8f);
                    g.height = generator.Uniform(8.0f, static_cast<float>(height) * 0.8f);
                    g.cornerRadius = std::min(g.cornerRadius, 0.6f * std::min(g.width, g.height));
                    g.position = first.position + glm::vec2(generator.Uniform(-0.7f, 0.7f) * g.width,
                                                            generator.Uniform(-0.7f, 0.7f) * g.height);
                    ToolShapes::AddRectOnShape(group, other.neon.rects[0], other.shapes[0]);
                    alone.push_back(other);
                }

                std::vector<uint8_t> together(size_t(width) * size_t(height), 0);
                std::vector<uint8_t> apart(together.size(), 0);
                std::vector<uint8_t> lit(together.size(), 0); ///< By one of the summed rects alone.
                std::vector<uint8_t> over(together.size(), 0); ///< The later rects' own draws.
                if (!CountDraws(multi, group, width, height, together))
                {
                    return -1;
                }
                summed += PassRecorder::Find(PassKind::PRESOLVE) != nullptr;
                for (size_t k = 0; k < alone.size(); ++k)
                {
                    const bool later = k >= size_t(SUMMED_RECTS);
                    std::vector<uint8_t> mine(together.size(), 0);
                    if (!CountDraws(single, alone[k], width, height, mine, later ? nullptr : &lit))
                    {
                        return -1;
                    }
                    for (size_t p = 0; p < mine.size(); ++p)
                    {
                        apart[p] = static_cast<uint8_t>(apart[p] + mine[p]);
                        over[p] = static_cast<uint8_t>(over[p] + (later ? mine[p] : 0));
                    }
                }
                long o = 0;
                long m = 0;
                long x = 0;
                for (size_t p = 0; p < together.size(); ++p)
                {
                    const int summedDraws = int(together[p]) - int(over[p]);
                    covered += together[p] > 0;
                    o += summedDraws > 1;
                    m += summedDraws < 0 || (summedDraws == 0 && lit[p] != 0);
                    x += together[p] > 0 && apart[p] == 0;
                }
                overlap += o;
                missing += m;
                extra += x;
                if (o || m)
                {
                    if (failing < REPORT_LIMIT)
                    {
                        std::printf("  rects config %d: %d x %d, %d rects, scale %.4f: %ld px drawn twice, %ld "
                                    "lit px missing, %ld extra\n",
                                    i, width, height, count, group.neon.resolutionScale, o, m, x);
                    }
                    ++failing;
                }
            }
            std::printf("%d multi-rect configs of %d..%d rects (%d summed frames), seed %u: %ld px covered, %ld px "
                        "drawn twice, %ld lit px missing, %ld px drawn that no rect draws alone\n",
                        configs, least, most, summed, seed, covered, overlap, missing, extra);
            // A frame that drew no resolve tested the single-rect meshes again.
            return summed > 0 && covered > 0 ? failing : -1;
        }

        void PrintConfig(int index, int width, int height, const Config &c, const Coverage &coverage)
        {
            std::printf("  config %d: %d x %d frame, overlap %ld px, seam gap %ld px\n", index, width, height,
                        coverage.overlap, coverage.seamGap);
            std::printf("    rect %.3f x %.3f at (%.3f, %.3f), cornerRadius %.3f, %s\n", c.shapes[0].geometry.width,
                        c.shapes[0].geometry.height, c.shapes[0].geometry.position.x, c.shapes[0].geometry.position.y, c.shapes[0].geometry.cornerRadius,
                        c.shapes[0].geometry.winding == Winding::CLOCKWISE ? "CLOCKWISE" : "COUNTER_CLOCKWISE");
            std::printf("    resolutionScale %.4f, lineWidth %.3f, filamentFalloff %.2f, glowRadius %.3f, "
                        "bloomStrength %.3f, intensity %.3f\n",
                        c.neon.resolutionScale, c.neon.rects[0].lineWidth, c.neon.rects[0].filamentFalloff, c.neon.rects[0].glowRadius,
                        c.neon.rects[0].bloomStrength, c.neon.rects[0].intensity);
            std::printf("    glowSide %d, glowSideSoftness %.3f, insideCutoff {%d, %.3f, %.3f}, "
                        "outsideCutoff {%d, %.3f, %.3f}\n",
                        static_cast<int>(c.shapes[0].glowSide), c.shapes[0].glowSideSoftness,
                        static_cast<int>(c.neon.rects[0].insideCutoff.enable), c.neon.rects[0].insideCutoff.size,
                        c.neon.rects[0].insideCutoff.softness, static_cast<int>(c.neon.rects[0].outsideCutoff.enable),
                        c.neon.rects[0].outsideCutoff.size, c.neon.rects[0].outsideCutoff.softness);
        }
    }

    /// `neon-scale-check partition [--configs N] [--seed S]`: below scale 1.0
    /// the blit (pass 2b) and the edge ring (pass 2c) must tile the frame -
    /// every pixel either one covers is covered by exactly one of them, since
    /// both blend premultiplied-over and a pixel drawn twice composites twice.
    /// This renders N random configs, replays both passes' own triangles
    /// through PassRecorder, and fails on any pixel covered twice or left
    /// uncovered between the two. Returns the process exit code.
    int Partition(int argc, char **argv)
    {
        int configs = 1000;
        uint32_t seed = 1;
        for (int i = 2; i < argc; ++i)
        {
            if (std::strcmp(argv[i], "--configs") == 0 && i + 1 < argc)
            {
                configs = std::max(1, std::atoi(argv[++i]));
            }
            else if (std::strcmp(argv[i], "--seed") == 0 && i + 1 < argc)
            {
                seed = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
            }
        }

        const GLSession gl;
        PassRecorder::Install();
        // Only the geometry matters here: no readback of what each draw wrote.
        PassRecorder::SetReadback(false);

        int failingRects = 0;
        long ringDrawn = 0;
        long covered = 0;
        long overlap = 0;
        long seamGap = 0;
        int failing = 0;
        int scalesAtHalf = 0;
        int scalesAtOne = 0;
        {
            EdgeLightingEffect effect;
            CreateEffect(effect);
            Random generator(seed);
            for (int i = 0; i < configs; ++i)
            {
                int width = 0;
                int height = 0;
                // One config in ten at exactly 0.5 (the default) and one at
                // exactly 1.0, which a draw in [0.05, 0.99] never hits.
                const float forcedScale = (i % 10 == 0) ? 0.5f : ((i % 10 == 1) ? 1.0f : 0.0f);
                const Config config = RandomConfig(generator, width, height, forcedScale);
                scalesAtHalf += (forcedScale == 0.5f);
                scalesAtOne += (forcedScale == 1.0f);
                effect.SetConfig(config);
                effect.Update(0.0f);

                OffscreenCapture frame;
                frame.Begin(width, height);
                glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
                glClear(GL_COLOR_BUFFER_BIT);
                PassRecorder::Begin();
                effect.Render(width, height);
                PassRecorder::End();
                frame.End();

                const DrawRecord *blit = PassRecorder::Find(PassKind::P2B);
                const DrawRecord *ring = PassRecorder::Find(PassKind::P2C);
                if (ring)
                {
                    ++ringDrawn;
                }
                if (!blit && !ring)
                {
                    continue;
                }
                const Coverage coverage = MeasureCoverage(blit, ring, width, height);
                covered += coverage.covered;
                overlap += coverage.overlap;
                seamGap += coverage.seamGap;
                if (coverage.overlap || coverage.seamGap)
                {
                    if (failing == 0)
                    {
                        std::printf("failing configs (seed %u):\n", seed);
                    }
                    if (failing < REPORT_LIMIT)
                    {
                        PrintConfig(i, width, height, config, coverage);
                    }
                    ++failing;
                }
            }
        }
        const int summedMost = std::min(4, int(MAX_NEON_RECTS));
        failingRects = PartitionRects(configs, seed, 2, summedMost);
        if (failingRects == 0 && MAX_NEON_RECTS > summedMost)
        {
            failingRects = PartitionRects(std::max(1, configs / 5), seed + 1, summedMost + 1, MAX_NEON_RECTS);
        }
        PassRecorder::Release();

        std::printf("%d configs (%d at scale 0.5, %d at 1.0), seed %u: ring drawn in %ld, %ld px covered, %ld px overlapping, %ld px of seam gap\n",
                    configs, scalesAtHalf, scalesAtOne, seed, ringDrawn, covered, overlap, seamGap);
        if (ringDrawn == 0)
        {
            // Nothing was tested. A library without the edge ring, or a renamed
            // shader uniform PassRecorder names the passes by; either way a
            // pass here would be a false one.
            std::printf("FAIL: the ring was never drawn, so nothing was tested. See tools/neon-scale-check/README.md.\n");
            return 1;
        }
        if (failing)
        {
            std::printf("FAIL: %d config(s) do not tile. Rerun with the same --seed and --configs to reproduce.\n",
                        failing);
            return 1;
        }
        if (failingRects != 0)
        {
            std::printf(failingRects < 0 ? "FAIL: the multi-rect partition was not tested.\n"
                                         : "FAIL: multi-rect configs do not tile.\n");
            return 1;
        }
        std::printf("PASS\n");
        return 0;
    }
}
