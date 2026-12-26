#include "modes.h"
#include "instances-common.h"
#include "instances-recovery.h"
#include "summed-reference.h"
#include "renderer/neon/neon-rect-types.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace NeonScaleCheck
{
    using namespace InstancesCommon;

    namespace
    {
        /// `--grid N`: the largest count of the grid layout (0: the case layout of the comparison).
        int gGridCount = 0;

        /// `--one-rect`: in the timing table only rect 1 runs the motion and the
        /// others hold, which is what the per-rect skips and the windowed
        /// resolve are for.
        bool gOneRect = false;

        /// The rects of a timing or memory case of @p count rects.
        std::vector<RectSpec> CaseRects(int count, float scale)
        {
            return gGridCount > 0 ? BuildGridRects(count, scale) : BuildRects(count, 0, scale);
        }

        // --- The texture memory probe (--memory) -------------------------------
        // Hooks the GL loader's texture entry points to keep, per live texture,
        // its size and format, so the neon's texture memory can be read off for a
        // case without a driver query (a driver keeps its own copies and rounds
        // sizes; this is the sum of width * height * bytes per texel the library
        // asked for). The names come from the library's own "Framebuffer[NAME]
        // sized to" log lines, which carry the texture id.
        typedef struct TexInfo
        {
            int width = 0;
            int height = 0;
            GLint format = 0;
        } TexInfo;

        std::map<GLuint, TexInfo> gLiveTextures;
        GLuint gBoundTexture = 0;
        void(APIENTRYP gRealBindTexture)(GLenum, GLuint) = nullptr;
        void(APIENTRYP gRealTexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *) = nullptr;
        void(APIENTRYP gRealDeleteTextures)(GLsizei, const GLuint *) = nullptr;

        void APIENTRY HookBindTexture(GLenum target, GLuint id)
        {
            if (target == GL_TEXTURE_2D)
            {
                gBoundTexture = id;
            }
            gRealBindTexture(target, id);
        }

        void APIENTRY HookTexImage2D(GLenum target, GLint level, GLint internalFormat, GLsizei w, GLsizei h, GLint border,
                                     GLenum format, GLenum type, const void *data)
        {
            if (target == GL_TEXTURE_2D && level == 0 && gBoundTexture != 0)
            {
                TexInfo info;
                info.width = w;
                info.height = h;
                info.format = internalFormat;
                gLiveTextures[gBoundTexture] = info;
            }
            gRealTexImage2D(target, level, internalFormat, w, h, border, format, type, data);
        }

        void APIENTRY HookDeleteTextures(GLsizei n, const GLuint *ids)
        {
            for (GLsizei i = 0; i < n; ++i)
            {
                gLiveTextures.erase(ids[i]);
            }
            gRealDeleteTextures(n, ids);
        }

        int BytesPerTexel(GLint format)
        {
            switch (format)
            {
            case GL_RGBA32F:
                return 16;
            case GL_RGBA16F:
                return 8;
            case GL_RG16F:
            case GL_RGBA8:
            case GL_RGB10_A2:
                return 4;
            case GL_R16F:
            case GL_RG8:
                return 2;
            case GL_R8:
                return 1;
            default:
                return 4;
            }
        }

        /// One case's live textures, as "MEMTEX id WxH format-enum bytes" lines (join them to
        /// the "Framebuffer[NAME] sized to" log lines on the id for names) and a total.
        double MemoryCase(int count, int width, int height, float scale, Motion motion)
        {
            if (gRealBindTexture == nullptr)
            {
                gRealBindTexture = glad_glBindTexture;
                gRealTexImage2D = glad_glTexImage2D;
                gRealDeleteTextures = glad_glDeleteTextures;
                glad_glBindTexture = HookBindTexture;
                glad_glTexImage2D = HookTexImage2D;
                glad_glDeleteTextures = HookDeleteTextures;
            }
            OffscreenCapture capture;
            capture.Begin(width, height);
            gLiveTextures.clear();
            double totalMiB = 0.0;
            {
                // The rects are laid out for the 1280 x 720 frame; scale them with the viewport.
                std::vector<RectSpec> base = CaseRects(count, scale);
                const float k = float(width) / float(FRAME_WIDTH);
                for (RectSpec &spec : base)
                {
                    spec.geometry.width *= k;
                    spec.geometry.height *= k;
                    spec.geometry.position *= k;
                }
                EdgeLightingEffect effect;
                CreateWithBypass(effect, 0);
                for (int f = 0; f < 8; ++f)
                {
                    const std::vector<RectSpec> rects = RectsAt(base, motion, f, 0, false);
                    effect.SetConfig(MultiConfig(rects));
                    effect.Update(DT);
                    effect.Render(width, height);
                }
                glFinish();
                double total = 0.0;
                for (const std::pair<const GLuint, TexInfo> &t : gLiveTextures)
                {
                    const double bytes = double(t.second.width) * double(t.second.height) * BytesPerTexel(t.second.format);
                    total += bytes;
                    std::printf("MEMTEX %u %dx%d 0x%x %.0f\n", t.first, t.second.width, t.second.height, t.second.format,
                                bytes);
                }
                std::printf("MEMCASE rects=%d size=%dx%d scale=%.2f motion=%s textures=%zu total_MB=%.3f\n", count, width,
                            height, scale, MotionName(motion), gLiveTextures.size(), total / (1024.0 * 1024.0));
                std::fflush(stdout);
                totalMiB = total / (1024.0 * 1024.0);
            }
            capture.End();
            return totalMiB;
        }

        /// Mean frame time of @p count rects as one effect (@p together) or as
        /// @p count effects drawn in turn - the minimum over 5 runs of TIMED_FRAMES frames
        /// after 5 warm-up frames, glFinish to glFinish, with the motion's
        /// SetConfig + Update inside the timed region as `time` does. @p cpuMs
        /// receives the mean time the frames' calls took to RETURN, before
        /// glFinish: the library's CPU path.
        double TimeFrames(int count, float scale, Motion motion, bool together, double &cpuMs)
        {
            const std::vector<RectSpec> base = CaseRects(count, scale);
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
                    std::vector<RectSpec> rects = RectsAt(base, motion, frame, 0, false);
                    for (size_t i = 0; gOneRect && i < rects.size(); ++i)
                    {
                        if (i != 1)
                        {
                            rects[i] = base[i];
                        }
                    }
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
        void TimeTable(int maxCount, const std::vector<float> &scales)
        {
            std::printf("\nframe time, ms (min of 5 runs of 300 frames; cpu = the calls' own time before glFinish)\n");
            std::printf("%-5s %-9s %-6s %9s %9s %7s %9s %9s\n", "rects", "motion", "scale", "together", "in turn", "ratio",
                        "cpu tog.", "cpu turn");
            for (float scale : scales)
            {
                for (Motion motion : {Motion::STILL, Motion::HUE, Motion::INTENSITY})
                {
                    if (gOneRect && motion == Motion::STILL)
                    {
                        continue;
                    }
                    for (int count = gOneRect ? 2 : 1; count <= maxCount; ++count)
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
                ToolShapes::AddRectOnShape(two, one.neon.rects[0], one.shapes[0]);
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


        // --- Each rect's own reduced buffer ----------------------------------
        // The frame comparison cannot be exact while two or more rects draw:
        // each instance then keeps only a window of the reduced grid, and the
        // blit reads that smaller texture through another uv map, which the
        // GPU's bilinear fetch rounds differently in the last bits - one 8-bit
        // level on a few pixels (step 4 of the multi-rect plan). Everything
        // BEFORE the blit must still be exact, and this is where that is
        // checked: each rect's reduced buffer, as its last pass 1b or 1c left
        // it, texel for texel against its single-rect effect's, through the
        // window's origin - and every texel of the single's outside the window
        // must be 0, or the window clipped the glow.
        //
        // Bit for bit but for two steps of the buffer's own format: the
        // window's viewport is the grid's shifted by the origin, and the
        // GPU's interpolation of vPos is not shift invariant in the last float
        // bits. Snapping the origin to 32 texels hides that from pass 1b, but
        // pass 1c (the field composite) still moved 16-3260 texels of 6 of
        // 9360 buffers by exactly two half-float steps (about 0.1%, at most
        // 0.001: a quarter of an 8-bit level), all of them the fourth rect
        // while the intensity moves. The gather and the field it reads match
        // bit for bit, and with the origin forced to 0 every buffer does.
        // Such a buffer is counted and printed, not failed; three steps fail.

        /// One rect's reduced buffer as its last pass 1b / 1c wrote it, and
        /// where it sits on the viewport's reduced grid.
        typedef struct RectBuffer
        {
            bool valid = false;
            NeonTools::PassKind kind = NeonTools::PassKind::OTHER; ///< P1B or P1C: which pass wrote it last.
            int frame = -1;                                        ///< The frame it was written on.
            glm::ivec2 origin{0};
            NeonTools::Attachment texels;
            bool linear = false; ///< Holds the emission before the tone map (several rects drawing).
        } RectBuffer;

        /// neonToneMap and the grade's alpha of a linear texel: what pass 1b
        /// writes for the same rect drawn alone.
        glm::vec4 Graded(const glm::vec4 &linear)
        {
            const SummedReference::Rgb t = SummedReference::ToneMap(SummedReference::Rgb{linear.r, linear.g, linear.b});
            const float alpha = float(std::min(std::max(t[0], std::max(t[1], t[2])), 1.0));
            return glm::vec4(float(t[0]), float(t[1]), float(t[2]), alpha);
        }

        /// Keep, per rect of @p rects, the buffer of the last pass 1b / 1c in
        /// @p draws that drew it. The rect is told apart by its uRectSize,
        /// which pass 1b takes scaled and which differs between a case's rects
        /// by tens of px; a draw that matches none sets @p unmatched. A
        /// disabled rect's entry is dropped: it draws nothing to compare.
        void TrackRectBuffers(const std::vector<NeonTools::DrawRecord> &draws, const std::vector<RectSpec> &rects,
                              float scale, int frame, bool linear, std::vector<RectBuffer> &buffers, bool &unmatched)
        {
            buffers.resize(rects.size());
            for (const NeonTools::DrawRecord &d : draws)
            {
                if ((d.kind != NeonTools::PassKind::P1B && d.kind != NeonTools::PassKind::P1C) || d.written.empty())
                {
                    continue;
                }
                size_t match = rects.size();
                for (size_t k = 0; k < rects.size(); ++k)
                {
                    if (std::fabs(d.rectSize.x - rects[k].geometry.width * scale) < 0.5f &&
                        std::fabs(d.rectSize.y - rects[k].geometry.height * scale) < 0.5f)
                    {
                        match = k;
                        break;
                    }
                }
                if (match == rects.size())
                {
                    unmatched = true;
                    continue;
                }
                RectBuffer &b = buffers[match];
                b.valid = true;
                b.kind = d.kind;
                b.frame = frame;
                b.origin = -glm::ivec2(d.viewport.x, d.viewport.y);
                b.texels = d.written[0];
                b.linear = linear;
            }
            for (size_t k = 0; k < rects.size(); ++k)
            {
                if (!rects[k].neon.enable)
                {
                    buffers[k].valid = false;
                }
            }
        }

        /// How many steps of its format a rect's buffer may differ by (see above).
        const int RECT_BUFFER_STEPS = 2;

        /// One step of @p format at @p value: a half float's ulp in @p value's
        /// binade (subnormals' below 2^-14), 1/255 for an 8-bit format.
        float FormatStep(GLint format, float value)
        {
            if (format != GL_RGBA16F && format != GL_RGBA32F)
            {
                return 1.0f / 255.0f;
            }
            const float v = std::fabs(value);
            return v < 6.103515625e-05f ? 5.960464477539063e-08f : std::exp2(std::floor(std::log2(v)) - 10.0f);
        }

        /// What a linear texel tone-mapped on the CPU may differ by from the
        /// single's tone-mapped one: each went through its own half-float
        /// rounding (2^-11 relative), the single's after the tone map and the
        /// linear's before it; the absolute floor covers the subnormals.
        const float GRADED_RELATIVE = 2e-3f;
        const float GRADED_ABSOLUTE = 1e-5f;

        /// Texels of @p multi (a window of the grid at its origin, or the whole
        /// grid) that differ from @p single (the whole grid) at the same grid
        /// position, plus @p single's lit texels outside the window. Bitwise:
        /// both are reads of the same format, so equal means equal.
        /// @p worst is the largest difference, and @p steps the largest in
        /// steps of the format (see FormatStep), rounded up. A linear
        /// @p multi is graded first and counted only past GRADED_RELATIVE /
        /// GRADED_ABSOLUTE: the singles hold the tone-mapped value, so it is
        /// equal to within the two roundings, never bitwise.
        long RectBufferDifferences(const RectBuffer &multi, const RectBuffer &single, float &worst, int &steps)
        {
            worst = 0.0f;
            steps = 0;
            const NeonTools::Attachment &m = multi.texels;
            const NeonTools::Attachment &s = single.texels;
            if (single.origin != glm::ivec2(0) || multi.origin.x < 0 || multi.origin.y < 0 ||
                multi.origin.x + m.width > s.width || multi.origin.y + m.height > s.height)
            {
                return -1;
            }
            long differing = 0;
            for (int y = 0; y < s.height; ++y)
            {
                for (int x = 0; x < s.width; ++x)
                {
                    const int mx = x - multi.origin.x;
                    const int my = y - multi.origin.y;
                    const bool inside = mx >= 0 && my >= 0 && mx < m.width && my < m.height;
                    const glm::vec4 expected = s.At(x, y);
                    const glm::vec4 raw = inside ? m.At(mx, my) : glm::vec4(0.0f);
                    const glm::vec4 got = multi.linear && !single.linear ? Graded(raw) : raw;
                    bool same = got == expected;
                    if (multi.linear && !single.linear)
                    {
                        same = true;
                        for (int c = 0; c < 4; ++c)
                        {
                            same = same && std::fabs(got[c] - expected[c]) <=
                                               GRADED_RELATIVE * std::fabs(expected[c]) + GRADED_ABSOLUTE;
                        }
                    }
                    if (!same)
                    {
                        ++differing;
                        for (int c = 0; c < 4; ++c)
                        {
                            const float d = std::fabs(got[c] - expected[c]);
                            worst = std::max(worst, d);
                            const float step =
                                FormatStep(s.internalFormat, std::max(std::fabs(got[c]), std::fabs(expected[c])));
                            steps = std::max(steps, int(std::ceil(d / step - 1e-3f)));
                        }
                    }
                }
            }
            return differing;
        }

        /// The shared buffer several rects give: tonemap(sum E_i) over the
        /// @p grid, the E_i being each drawing rect's own linear window.
        /// RGBA doubles, bottom row first like a BufferProbe.
        std::vector<double> SumOnCpu(const std::vector<RectBuffer> &buffers, glm::ivec2 grid)
        {
            std::vector<glm::vec3> sum(size_t(grid.x) * size_t(grid.y), glm::vec3(0.0f));
            for (const RectBuffer &b : buffers)
            {
                if (!b.valid)
                {
                    continue;
                }
                for (int y = 0; y < b.texels.height; ++y)
                {
                    for (int x = 0; x < b.texels.width; ++x)
                    {
                        const glm::ivec2 p = b.origin + glm::ivec2(x, y);
                        if (p.x >= 0 && p.y >= 0 && p.x < grid.x && p.y < grid.y)
                        {
                            sum[size_t(p.y) * size_t(grid.x) + size_t(p.x)] += glm::vec3(b.texels.At(x, y));
                        }
                    }
                }
            }
            std::vector<double> out(sum.size() * 4, 0.0);
            for (size_t i = 0; i < sum.size(); ++i)
            {
                const glm::vec4 t = Graded(glm::vec4(sum[i], 0.0f));
                for (int c = 0; c < 4; ++c)
                {
                    out[i * 4 + size_t(c)] = double(t[c]);
                }
            }
            return out;
        }

        // --- More than four rects --------------------------------------------
        // Past NEON_BATCH_RECTS drawing rects the frame is the first four's
        // summed frame with each later rect drawn over it as a rect alone
        // draws: so the reference is one effect holding the first four (the
        // later rects off, indices kept) with a single-rect effect per later
        // rect drawn over it. Not bit exact: a later rect's blit reads a
        // window of the reduced grid where the single reads the whole grid,
        // which the bilinear fetch rounds differently, a level at a time.
        const int MANY_LEVELS = 1;
        const int SUMMED_RECTS = 4;

        /// Each rect composited over the shared buffer rounds it to half float
        /// once more, which the CPU's sum in double does not: this much more
        /// relative tolerance per such rect, on BufferError's 4e-3.
        const double MANY_ROUNDING_PER_RECT = 5e-4;

        /// Frames and shared buffers of 5, 8 and 16 overlapping rects against
        /// that reference. Returns the failed cases.
        int ManyRectCases(int frames, uint32_t bypass)
        {
            static const float SCALES_MANY[] = {0.5f, 0.35f};
            static const Motion MOTIONS_MANY[] = {Motion::STILL, Motion::HUE, Motion::INTENSITY, Motion::MOVE};
            int cases = 0;
            int failed = 0;
            long compared = 0;
            long overFrames = 0;
            long offPixels = 0;
            int worstLevel = 0;
            double worstBuffer = 0.0;
            for (const int count : {5, 8, 16})
            {
                if (count > MAX_NEON_RECTS)
                {
                    continue;
                }
                for (float scale : SCALES_MANY)
                {
                    for (Motion motion : MOTIONS_MANY)
                    {
                        for (const int variant : {0, 2})
                        {
                            ++cases;
                            const std::vector<RectSpec> base = BuildRects(count, variant, scale);
                            // Under a moving intensity a field is composited
                            // with a gain from an older bake (up to 2 levels),
                            // and a rect that has just moved into the sum has
                            // another bake history here than in the reference:
                            // bake afresh in every effect of those cases.
                            const uint32_t caseBypass =
                                bypass | (motion == Motion::INTENSITY ? uint32_t(NeonBypass::FIELD_REBAKE) : 0u);
                            EdgeLightingEffect multi;
                            CreateWithBypass(multi, caseBypass);
                            EdgeLightingEffect front;
                            CreateWithBypass(front, caseBypass);
                            std::vector<std::unique_ptr<EdgeLightingEffect>> singles;
                            const std::shared_ptr<BufferProbe> multiTap = std::make_shared<BufferProbe>();
                            const std::shared_ptr<BufferProbe> frontTap = std::make_shared<BufferProbe>();
                            std::vector<std::shared_ptr<BufferProbe>> singleTaps;
                            multi.AddRenderer(multiTap);
                            front.AddRenderer(frontTap);
                            for (int i = 0; i < count; ++i)
                            {
                                singles.emplace_back(new EdgeLightingEffect());
                                CreateWithBypass(*singles.back(), caseBypass);
                                singleTaps.push_back(std::make_shared<BufferProbe>());
                                singles.back()->AddRenderer(singleTaps.back());
                            }
                            int badFrames = 0;
                            int caseWorst = 0;
                            for (int f = 0; f < frames; ++f)
                            {
                                const std::vector<RectSpec> rects = RectsAt(base, motion, f, variant);
                                std::vector<RectSpec> summed = rects;
                                std::vector<EdgeLightingEffect *> reference{&front};
                                std::vector<size_t> over;
                                int drawing = 0;
                                for (size_t i = 0; i < rects.size(); ++i)
                                {
                                    if (rects[i].neon.enable && ++drawing > SUMMED_RECTS)
                                    {
                                        summed[i].neon.enable = false;
                                        over.push_back(i);
                                        reference.push_back(singles[i].get());
                                    }
                                    singles[i]->SetConfig(SingleConfig(rects, i));
                                    singles[i]->Update(DT);
                                }
                                multi.SetConfig(MultiConfig(rects));
                                multi.Update(DT);
                                front.SetConfig(MultiConfig(summed));
                                front.Update(DT);
                                const RGBA a = RenderInTurn({&multi}, FRAME_WIDTH, FRAME_HEIGHT);
                                const RGBA b = RenderInTurn(reference, FRAME_WIDTH, FRAME_HEIGHT);
                                long differing = 0;
                                const int diff = FrameDifference(a, b, differing);
                                offPixels += differing;
                                caseWorst = std::max(caseWorst, diff);
                                worstLevel = std::max(worstLevel, diff);
                                ++compared;
                                overFrames += over.empty() ? 0 : 1;

                                // The shared buffer: the four's, each later
                                // rect's premultiplied over it.
                                std::vector<double> expected(frontTap->GetData().begin(), frontTap->GetData().end());
                                for (const size_t i : over)
                                {
                                    const std::vector<float> &data = singleTaps[i]->GetData();
                                    for (size_t p = 0; p + 3 < data.size() && p + 3 < expected.size(); p += 4)
                                    {
                                        const double alpha = double(data[p + 3]);
                                        for (size_t k = 0; k < 4; ++k)
                                        {
                                            expected[p + k] = double(data[p + k]) + expected[p + k] * (1.0 - alpha);
                                        }
                                    }
                                }
                                const double error = BufferError(*multiTap, expected, frontTap->IsReady()) * 4e-3 /
                                                     (4e-3 + MANY_ROUNDING_PER_RECT * double(over.size()));
                                worstBuffer = std::max(worstBuffer, error);
                                if (diff > MANY_LEVELS || error < 0.0 || error > 1.0)
                                {
                                    ++badFrames;
                                    if (badFrames <= 3)
                                    {
                                        std::printf("  DIFF %d rects scale %.2f %s variant %d frame %d: max %d, %ld px, "
                                                    "buffer error %.2f\n",
                                                    count, scale, MotionName(motion), variant, f, diff, differing, error);
                                    }
                                }
                            }
                            failed += badFrames ? 1 : 0;
                            std::printf("%d rects scale %.2f %-9s variant %d: %s (worst %d)\n", count, scale,
                                        MotionName(motion), variant, badFrames ? "FAIL" : "ok", caseWorst);
                            std::fflush(stdout);
                        }
                    }
                }
            }
            std::printf("\nmore than four rects: %d case(s), %ld frame(s) against the four summed with the rest drawn "
                        "over, %ld with rects over the sum; worst %d level(s) (%d allowed), %ld px differing; shared "
                        "buffer worst %.3f of the half-float tolerance\n",
                        cases, compared, overFrames, worstLevel, MANY_LEVELS, offPixels, worstBuffer);
            // With nothing drawn over, the comparison never reached the path.
            return MAX_NEON_RECTS > SUMMED_RECTS && overFrames == 0 ? failed + 1 : failed;
        }
    }

    /// `neon-scale-check instances [--variants V] [--frames F] [--bypass MASK]
    /// [--time] [--dither] [--dump DIR] [--verbose]`: the several-rects neon against N separate renderers.
    ///
    /// For 2, 3 and 4 overlapping rects (varied sizes, colours, arcs, segments,
    /// one-sided glows, cutoffs and fills, the opaque ALL on the back rect),
    /// at resolution scales 1.0 and 0.5, still, with every hue rotating and
    /// with every intensity pulsing (so each rect's field settles and bakes),
    /// and with rects switched off and on part-way through, it draws the
    /// frames of ONE effect holding all the rects (rects of NeonConfig::rects) and of N
    /// effects each holding one rect, drawn in turn onto the same target in
    /// z-order. Every frame must be byte-identical. Returns the process exit
    /// code: non-zero on any difference. --bypass sets NeonRenderer::SetBypass
    /// on every effect (0, the renderer as shipped, by default; 0xff is every
    /// skip off): With --time, after the comparison, prints the frame time of N rects as one
    /// effect against N effects drawn in turn, still / hue / intensity, and the
    /// CPU time of the calls. --time-only skips the comparison and prints only the table of --time (the builds interleaved by a script). --memory prints, instead of the comparison, the neon's
    /// live textures (size and format, MEMTEX lines to join to the library's
    /// "Framebuffer[NAME] sized to" log lines by id) and their total for 1-4 rects at 1080p and 4K, scale
    /// 0.5, still and under a rotating hue. --grid N (with --time, --time-only or --memory) swaps the
    /// case layout for 1 to N cards in a grid, N up to MAX_NEON_RECTS. --bypass tells a difference of the skips from one of the rects.
    int InstancesCheck(int argc, char **argv)
    {
        int variants = 6;
        int frames = 16;
        std::string dumpDir;
        uint32_t bypass = 0;
        bool timed = false;
        bool dither = false;
        bool memory = false;
        bool timeOnly = false;
        bool manyOnly = false; // only the more-than-four section
        bool recoveryOnly = false; // only RecoveryCases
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
            else if (std::strcmp(argv[i], "--one-rect") == 0)
            {
                gOneRect = true;
            }
            else if (std::strcmp(argv[i], "--many-only") == 0)
            {
                manyOnly = true;
            }
            else if (std::strcmp(argv[i], "--recovery-only") == 0)
            {
                recoveryOnly = true;
            }
            else if (std::strcmp(argv[i], "--time-only") == 0)
            {
                timeOnly = true;
                timed = true;
            }
            else if (std::strcmp(argv[i], "--memory") == 0)
            {
                memory = true;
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
            else if (std::strcmp(argv[i], "--grid") == 0 && i + 1 < argc)
            {
                gGridCount = std::atoi(argv[++i]);
                if (gGridCount < 1 || gGridCount > MAX_NEON_RECTS)
                {
                    std::fprintf(stderr, "--grid N: N must be 1 to %d (MAX_NEON_RECTS, config/config.h); raise that to go further\n",
                                 MAX_NEON_RECTS);
                    return 2;
                }
            }
        }
        if (gGridCount > 0 && !(timed || memory))
        {
            std::fprintf(stderr, "--grid N applies to --time, --time-only and --memory only\n");
            return 2;
        }
        // The timing table's counts and scales: 1-4 rects at 0.5 and 1.0 as ever; 1-N at 0.5 with --grid.
        const int timeMax = gGridCount > 0 ? gGridCount : 4;
        const std::vector<float> timeScales = gGridCount > 0 ? std::vector<float>{0.5f} : std::vector<float>{0.5f, 1.0f};

        const GLSession gl;
        std::printf("%s\n", RendererName().c_str());
        NeonTools::PassRecorder::Install();
        NeonTools::PassRecorder::SetReadbackKinds({NeonTools::PassKind::P1B, NeonTools::PassKind::P1C});

        if (timeOnly)
        {
            TimeTable(timeMax, timeScales);
            NeonTools::PassRecorder::Release();
            return 0;
        }

        if (memory)
        {
            // Texture memory of 1-4 rects (1-N with --grid) at 1080p and 4K, scale 0.5, still and
            // under a rotating hue (which allocates the glow's field), and nothing else.
            const int maxCount = gGridCount > 0 ? gGridCount : 4;
            std::vector<double> mib(size_t(maxCount) * 4, 0.0);
            for (int size = 0; size < 2; ++size)
            {
                for (Motion motion : {Motion::STILL, Motion::HUE})
                {
                    for (int count = 1; count <= maxCount; ++count)
                    {
                        mib[size_t(count - 1) * 4 + size_t(size) * 2 + (motion == Motion::HUE ? 1 : 0)] =
                            MemoryCase(count, size == 0 ? 1920 : 3840, size == 0 ? 1080 : 2160, 0.5f, motion);
                    }
                }
            }
            if (gGridCount > 0)
            {
                std::printf("\ntexture memory, MiB (scale 0.5, grid layout)\n%-5s %10s %10s %10s %10s\n", "rects",
                            "1080p still", "1080p hue", "4K still", "4K hue");
                for (int count = 1; count <= maxCount; ++count)
                {
                    const double *row = &mib[size_t(count - 1) * 4];
                    std::printf("%-5d %10.2f %10.2f %10.2f %10.2f\n", count, row[0], row[1], row[2], row[3]);
                }
            }
            NeonTools::PassRecorder::Release();
            return 0;
        }

        const int failedRecoveries = RecoveryCases();
        if (recoveryOnly)
        {
            NeonTools::PassRecorder::Release();
            return failedRecoveries == 0 ? 0 : 1;
        }

        // 0.35 because a scale whose grid is not a whole fraction of the
        // viewport is where the blit's rounding shows most (4204 pixels at one
        // level in 182 of 1152 frames, against 7 pixels at 1.0 and 0.5).
        static const float CASE_SCALES[] = {1.0f, 0.5f, 0.35f};
        static const Motion MOTIONS[] = {Motion::STILL, Motion::HUE, Motion::INTENSITY, Motion::MOVE};
        int cases = 0;
        int failedCases = 0;
        long framesChecked = 0;
        long litFrames = 0;
        long buffersChecked = 0;
        long rectBuffersChecked = 0;
        long badRectBuffers = 0;
        long rectBuffersWithinSteps = 0;
        long summedFrames = 0;
        long linearRectBuffers = 0;
        long badBuffers = 0;
        double worstBufferError = 0.0;
        for (int count = 2; !manyOnly && count <= 4; ++count)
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
                        const std::shared_ptr<BufferProbe> multiTap = std::make_shared<BufferProbe>();
                        multi.AddRenderer(multiTap);
                        std::vector<std::shared_ptr<BufferProbe>> singleTaps;
                        for (const std::unique_ptr<EdgeLightingEffect> &s : singles)
                        {
                            singleTaps.push_back(std::make_shared<BufferProbe>());
                            s->AddRenderer(singleTaps.back());
                        }

                        int worst = 0;
                        int badFrames = 0;
                        std::vector<RectBuffer> multiBuffers;
                        std::vector<RectBuffer> singleBuffers;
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
                            std::vector<NeonTools::DrawRecord> multiDraws;
                            std::vector<NeonTools::DrawRecord> singleDraws;
                            const RGBA a = RenderInTurn({&multi}, FRAME_WIDTH, FRAME_HEIGHT, &multiDraws);
                            const RGBA b = RenderInTurn(singlePtrs, FRAME_WIDTH, FRAME_HEIGHT, &singleDraws);
                            // Two or more rects drawing: their glows add before
                            // one tone map, so the frame is no longer the singles
                            // drawn in turn (batch-reference judges it). One rect
                            // drawing: byte-identical.
                            int enabled = 0;
                            for (const RectSpec &r : rects)
                            {
                                enabled += r.neon.enable ? 1 : 0;
                            }
                            const bool summed = enabled >= 2;
                            long differing = 0;
                            const int diff = summed ? 0 : FrameDifference(a, b, differing);
                            summedFrames += summed ? 1 : 0;

                            // Each rect's own reduced buffer, exactly.
                            bool unmatched = false;
                            TrackRectBuffers(multiDraws, rects, scale, f, summed, multiBuffers, unmatched);
                            TrackRectBuffers(singleDraws, rects, scale, f, false, singleBuffers, unmatched);
                            for (size_t k = 0; k < rects.size(); ++k)
                            {
                                if (!rects[k].neon.enable)
                                {
                                    continue;
                                }
                                ++rectBuffersChecked;
                                const bool both = multiBuffers[k].valid && singleBuffers[k].valid;
                                float worstTexel = 0.0f;
                                int steps = 0;
                                const long texels =
                                    both ? RectBufferDifferences(multiBuffers[k], singleBuffers[k], worstTexel, steps) : -1;
                                const bool withinSteps = texels > 0 && steps <= RECT_BUFFER_STEPS && !unmatched;
                                linearRectBuffers += texels == 0 && multiBuffers[k].linear;
                                if (withinSteps)
                                {
                                    ++rectBuffersWithinSteps;
                                    std::printf("  rect buffer within %d steps: %d rects scale %.2f %s variant %d frame %d rect %zu, "
                                                "%ld texels, worst %.3g (%s)\n",
                                                RECT_BUFFER_STEPS, count, scale, MotionName(motion), variant, f, k, texels, worstTexel,
                                                NeonTools::PassKindName(multiBuffers[k].kind));
                                }
                                if ((texels != 0 && !withinSteps) || unmatched)
                                {
                                    ++badRectBuffers;
                                    ++badFrames;
                                    if (badRectBuffers <= 10)
                                    {
                                        std::printf("  RECT BUFFER %d rects scale %.2f %s variant %d frame %d rect %zu: %s",
                                                    count, scale, MotionName(motion), variant, f, k,
                                                    unmatched ? "a pass 1b / 1c draw matched no rect"
                                                              : (!both ? "no buffer recorded"
                                                                       : (texels < 0 ? "window outside the grid"
                                                                                     : "texels differ")));
                                        if (texels > 0)
                                        {
                                            std::printf(" (%ld texels, worst %.3g = %d steps; multi %s of frame %d, single %s of frame %d)",
                                                        texels, worstTexel, steps,
                                                        NeonTools::PassKindName(multiBuffers[k].kind), multiBuffers[k].frame,
                                                        NeonTools::PassKindName(singleBuffers[k].kind), singleBuffers[k].frame);
                                        }
                                        std::printf("\n");
                                    }
                                }
                            }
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

                            // The shared buffer: a lone rect's is the single's, several
                            // rects' is their linear windows summed and tone-mapped.
                            std::vector<BufferProbe *> tapPtrs;
                            for (const std::shared_ptr<BufferProbe> &t : singleTaps)
                            {
                                tapPtrs.push_back(t.get());
                            }
                            bool anyReady = false;
                            std::vector<double> expected = CombineOnCpu(tapPtrs, anyReady);
                            if (summed && anyReady)
                            {
                                expected = SumOnCpu(multiBuffers, multiTap->GetTexels());
                            }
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
                            if (diff > 0)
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
        std::printf("shared buffer: %ld frame(s) against the single-rect buffer (one rect) or the rects' linear "
                    "windows summed on the CPU (more), worst error %.3f of the half-float tolerance, %ld outside it\n",
                    buffersChecked, worstBufferError, badBuffers);
        std::printf("rect buffers: %ld compared with the single-rect effects', %ld linear ones equal after the tone map "
                    "and %ld others within %d steps of their format (allowed), %ld beyond\n",
                    rectBuffersChecked, linearRectBuffers, rectBuffersWithinSteps, RECT_BUFFER_STEPS, badRectBuffers);
        std::printf("frames with two or more rects drawing (not compared with the rects drawn in turn): %ld\n",
                    summedFrames);
        failedCases += ManyRectCases(frames, bypass);
        if (dither)
        {
            DitherProbe();
        }
        if (timed)
        {
            TimeTable(timeMax, timeScales);
        }
        NeonTools::PassRecorder::Release();
        if (failedRecoveries)
        {
            std::printf("FAIL: %d recovery case(s), at the top.\n", failedRecoveries);
        }
        if (failedCases)
        {
            std::printf("FAIL: %d case(s) differ from the rects drawn separately.\n", failedCases);
        }
        if (failedCases || failedRecoveries)
        {
            return 1;
        }
        std::printf("PASS\n");
        return 0;
    }
}
