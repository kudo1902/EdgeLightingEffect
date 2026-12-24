#include "batch-reference.h"
#include "instances-common.h"
#include "summed-reference.h"

#include "renderer/neon/neon-batch-block.h"
#include "renderer/neon/neon-programs.h"
#include "util/geometry-utils.h"

#include <algorithm>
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
    using namespace SummedReference;
    using EdgeLighting::NeonBatchBlockData;
    using EdgeLighting::NeonBatchRect;

    namespace
    {
        // --- The bounds, in 8-bit levels (see the README for what was measured) ---

        /// The shared buffer against tonemap(sum E_i). The reference inverts each
        /// single rect's half-float texels, so it is exact only to their rounding.
        const double SHARED_MAX = 2.5;
        /// The frame against the mask mirror: the output dither is +/- half a
        /// level and the GPU's bilinear weights differ from the mirror's.
        const double FRAME_MAX = 2.0;
        /// Rects that light no pixel together, against single effects in turn.
        const int DISJOINT_MAX = 1;
        /// The cut side: pixels compared (it must be exercised) and the levels allowed.
        constexpr size_t CUT_SIDE_MIN = 10000;
        constexpr double CUT_SIDE_MAX = 2.0;
        /// Soft-edge pixels over other light: compared, and the levels a frame
        /// may lie outside every whole-rects-in-or-out value.
        constexpr size_t SOFT_EDGE_MIN = 100;
        constexpr double SOFT_EDGE_MAX = 1.0;
        /// The same for the scenes not built for it: `four` reads 1.2, its
        /// frame's own distance from the CPU's bilinear sample of the windows.
        constexpr double SOFT_EDGE_OTHER_MAX = 1.5;

        /// Crossing pixels (two or more rings) against tonemap(sum E_k), E_k
        /// being rect k's full-resolution linear light: the frame's output
        /// dither and the half-float rounding of the tiles and the reference.
        constexpr double CROSS_MAX = 2.0;
        constexpr size_t CROSS_MIN = 1000;
        /// A line's profile across another ring against the same line beside it.
        constexpr int SHARP_MAX = 2;

        const int FRAMES = 9;

        // --- The masks, mirrored from the shaders --------------------------------

        double Smoothstep(double a, double b, double x)
        {
            const double t = std::min(std::max((x - a) / (b - a), 0.0), 1.0);
            return t * t * (3.0 - 2.0 * t);
        }

        double RoundBox(glm::dvec2 p, glm::dvec2 b, double r)
        {
            const glm::dvec2 q = glm::abs(p) - b + r;
            return std::min(std::max(q.x, q.y), 0.0) + glm::length(glm::max(q, glm::dvec2(0.0))) - r;
        }

        /// sdRoundBoxWidth for a one-pixel step on each axis, floored as the callers floor it.
        double RoundBoxWidth(glm::dvec2 p, glm::dvec2 b, double r)
        {
            const glm::dvec2 q = glm::abs(p) - b + r;
            const glm::dvec2 qp = glm::max(q, glm::dvec2(0.0));
            const glm::dvec2 g = (q.x > 0.0 && q.y > 0.0)
                                     ? qp / glm::length(qp)
                                     : (q.x > q.y ? glm::dvec2(1.0, 0.0) : glm::dvec2(0.0, 1.0));
            return std::max(g.x + g.y, 1e-6);
        }

        double OuterDistance(glm::dvec2 p, double d, glm::dvec2 half, double r, double cut)
        {
            return r > 1e-4 ? d - cut : RoundBox(p, half + cut, 0.0);
        }

        /// A rect's own frame at the effect-frame pixel position @p p (y up).
        typedef struct Local
        {
            glm::dvec2 p;
            glm::dvec2 half;
            double radius;
            double d;
            double aa;
        } Local;

        Local LocalOf(const RectSpec &spec, glm::dvec2 p)
        {
            Local l;
            l.half = glm::dvec2(spec.geometry.width, spec.geometry.height) * 0.5;
            l.radius = GeometryUtils::GetEffectiveCornerRadius(spec.geometry);
            l.p = p - glm::dvec2(spec.geometry.position.x + l.half.x,
                                 FRAME_HEIGHT - spec.geometry.position.y - l.half.y);
            l.d = RoundBox(l.p, l.half, l.radius);
            l.aa = RoundBoxWidth(l.p, l.half, l.radius);
            return l;
        }

        /// neonEdgeCut (neon-edge-cut.glsl).
        double GlowMask(const RectSpec &spec, const Local &l)
        {
            const NeonRectConfig &n = spec.neon;
            const bool cutIn = spec.glowSide != GlowSide::OUTSIDE && n.insideCutoff.enable;
            const bool cutOut = spec.glowSide != GlowSide::INSIDE && n.outsideCutoff.enable;
            const double soft = std::max(double(spec.glowSideSoftness), l.aa);
            const double back = 0.5 * l.aa;
            double result = 1.0;
            if (spec.glowSide == GlowSide::INSIDE)
            {
                result = 1.0 - Smoothstep(back - soft, back, l.d);
            }
            else if (spec.glowSide == GlowSide::OUTSIDE)
            {
                result = Smoothstep(-back, soft - back, l.d);
            }
            if (cutIn)
            {
                const double h = 0.5 * std::max(double(n.insideCutoff.softness), l.aa);
                const double dIn = l.d + n.insideCutoff.size + 0.5 * std::max(double(n.insideCutoff.softness), 0.0);
                result *= Smoothstep(-h, h, dIn);
            }
            if (cutOut)
            {
                const double h = 0.5 * std::max(double(n.outsideCutoff.softness), l.aa);
                const double mid = n.outsideCutoff.size + 0.5 * std::max(double(n.outsideCutoff.softness), 0.0);
                result *= 1.0 - Smoothstep(-h, h, OuterDistance(l.p, l.d, l.half, l.radius, mid));
            }
            return result;
        }

        /// neonFillCoverage (neon-fill-coverage.glsl).
        double FillCoverage(const RectSpec &spec, const Local &l)
        {
            const NeonRectConfig &n = spec.neon;
            const Cutoff &in = n.opaqueInsideCutoff;
            const Cutoff &out = n.opaqueOutsideCutoff;
            const double inSize = in.enable ? in.size : 1.0e6;
            const double outSize = out.enable ? out.size : 1.0e6;
            const double inHalf = 0.5 * std::max(double(in.softness), l.aa);
            const double outHalf = 0.5 * std::max(double(out.softness), l.aa);
            const double inMid = inSize + 0.5 * std::max(double(in.softness), 0.0);
            const double outMid = outSize + 0.5 * std::max(double(out.softness), 0.0);
            const double edgeIn = std::min(std::max(0.5 - l.d / l.aa, 0.0), 1.0);
            const double rise = Smoothstep(-inHalf, inHalf, l.d + inMid);
            const double fall = 1.0 - Smoothstep(-outHalf, outHalf, OuterDistance(l.p, l.d, l.half, l.radius, outMid));
            switch (n.opaqueMode)
            {
            case OpaqueMode::ALL:
                return 1.0;
            case OpaqueMode::OUTSIDE:
                return (1.0 - edgeIn) * fall;
            case OpaqueMode::INSIDE:
                return rise * edgeIn;
            case OpaqueMode::BOTH:
                return rise * fall;
            default:
                return 0.0;
            }
        }

        // --- What the library left bound ----------------------------------------

        typedef struct Image
        {
            int width = 0;
            int height = 0;
            std::vector<float> texels; ///< RGBA, bottom row first.

            /// The GPU's bilinear fetch, clamped to edge.
            glm::dvec4 Sample(glm::dvec2 uv) const
            {
                const glm::dvec2 t = uv * glm::dvec2(width, height) - 0.5;
                const glm::ivec2 base(int(std::floor(t.x)), int(std::floor(t.y)));
                const glm::dvec2 f = t - glm::dvec2(base);
                auto at = [&](int x, int y)
                {
                    x = std::min(std::max(x, 0), width - 1);
                    y = std::min(std::max(y, 0), height - 1);
                    const float *c = &texels[(size_t(y) * size_t(width) + size_t(x)) * 4];
                    return glm::dvec4(c[0], c[1], c[2], c[3]);
                };
                const glm::dvec4 lo = glm::mix(at(base.x, base.y), at(base.x + 1, base.y), f.x);
                const glm::dvec4 hi = glm::mix(at(base.x, base.y + 1), at(base.x + 1, base.y + 1), f.x);
                return glm::mix(lo, hi, f.y);
            }
        } Image;

        /// The BatchBlock and the rects' linear windows, as the last composite
        /// had them bound. False if the frame was not a summed one.
        bool ReadBatch(NeonBatchBlockData &block, std::vector<Image> &windows)
        {
            GLint buffer = 0;
            glGetIntegeri_v(GL_UNIFORM_BUFFER_BINDING, NeonDetail::BATCH_BLOCK_BINDING, &buffer);
            if (buffer == 0)
            {
                return false;
            }
            glBindBuffer(GL_COPY_READ_BUFFER, GLuint(buffer));
            glGetBufferSubData(GL_COPY_READ_BUFFER, 0, sizeof(block), &block);
            glBindBuffer(GL_COPY_READ_BUFFER, 0);
            windows.assign(size_t(block.info.x), Image());
            glPixelStorei(GL_PACK_ALIGNMENT, 1);
            for (size_t k = 0; k < windows.size(); ++k)
            {
                Image &w = windows[k];
                glActiveTexture(GL_TEXTURE0 + NeonDetail::BATCH_WINDOW_UNIT + GLenum(k));
                glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &w.width);
                glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &w.height);
                w.texels.assign(size_t(w.width) * size_t(w.height) * 4, 0.0f);
                glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_FLOAT, w.texels.data());
            }
            glActiveTexture(GL_TEXTURE0);
            return true;
        }

        bool InBox(glm::dvec2 p, const glm::vec4 &box)
        {
            return p.x >= box.x && p.y >= box.y && p.x < box.z && p.y < box.w;
        }

        // --- Statistics -----------------------------------------------------------

        typedef struct Stats
        {
            std::vector<double> errors;
            double max = 0.0;

            void Add(double e)
            {
                errors.push_back(e);
                max = std::max(max, e);
            }

            double Percentile99()
            {
                if (errors.empty())
                {
                    return 0.0;
                }
                const size_t k = std::min(errors.size() - 1, size_t(std::ceil(0.99 * double(errors.size()))) - 1);
                std::nth_element(errors.begin(), errors.begin() + std::ptrdiff_t(k), errors.end());
                return errors[k];
            }
        } Stats;

        /// neon-batch.glsl's batchShade: the tone map of @p full plus each
        /// fractional rect's light, averaged over every way of having them,
        /// each there with its mask's probability.
        glm::dvec3 Expected(const glm::dvec3 &full, const std::vector<std::pair<glm::dvec3, double>> &parts)
        {
            glm::dvec3 out(0.0);
            for (size_t subset = 0; subset < (size_t(1) << parts.size()); ++subset)
            {
                glm::dvec3 light = full;
                double chance = 1.0;
                for (size_t k = 0; k < parts.size(); ++k)
                {
                    const bool in = (subset >> k & 1u) != 0;
                    light += in ? parts[k].first : glm::dvec3(0.0);
                    chance *= in ? parts[k].second : 1.0 - parts[k].second;
                }
                const Rgb graded = ToneMap(Rgb{light.x, light.y, light.z});
                out += chance * glm::dvec3(graded[0], graded[1], graded[2]);
            }
            return out;
        }

        /// @p glow (premultiplied by its peak) over the fills under it.
        glm::dvec4 Composite(const glm::dvec3 &glow, const glm::dvec4 &fill)
        {
            const double a = std::min(std::max(glow.r, std::max(glow.g, glow.b)), 1.0);
            return glm::dvec4(glow, a) + fill * (1.0 - a);
        }

        /// The frame against the mirror: every pixel outside the rings, and at
        /// scale 1.0 (where a window holds the full-resolution light) the ring
        /// pixels too, in @p ring.
        void CompareFrame(const std::vector<RectSpec> &rects, const RGBA &frame, const Image &shared,
                          const NeonBatchBlockData &block, const std::vector<Image> &windows, float scale,
                          const std::vector<size_t> &drawing, Stats &blit, Stats &ring, Stats &soft, long &skipped)
        {
            const int count = int(windows.size());
            for (int y = 0; y < FRAME_HEIGHT; ++y)
            {
                for (int x = 0; x < FRAME_WIDTH; ++x)
                {
                    const glm::dvec2 p(x + 0.5, y + 0.5);
                    bool inRing = false;
                    bool inBand = false;
                    for (int k = 0; k < count; ++k)
                    {
                        const NeonBatchRect &r = block.rects[k];
                        inRing = inRing || (InBox(p, r.ringOuter) && !InBox(p, r.ringHole));
                        inBand = inBand || (InBox(p, r.bandOuter) && !InBox(p, r.bandHole));
                    }
                    if (inRing && scale < 1.0f)
                    {
                        ++skipped;
                        continue;
                    }

                    // neon-batch.glsl's formula.
                    glm::dvec3 full(0.0); // the light of the rects with a mask of 1
                    std::vector<std::pair<glm::dvec3, double>> parts; // and of those partly there
                    double kept = 1.0; // of the fills in front of the rect at hand
                    glm::dvec4 fill(0.0); // the fills, composited, premultiplied
                    bool masked = false;  // whether any mask is at play here
                    for (int k = count - 1; k >= 0; --k)
                    {
                        RectSpec spec = rects[drawing[size_t(k)]];
                        // ALL is honoured only on the backmost rect (D8).
                        if (k > 0 && spec.neon.opaqueMode == OpaqueMode::ALL)
                        {
                            spec.neon.opaqueMode = OpaqueMode::NONE;
                        }
                        const Local l = LocalOf(spec, p);
                        const NeonBatchRect &r = block.rects[k];
                        const glm::dvec2 uv = (p - glm::dvec2(r.centerHalf.x, r.centerHalf.y)) *
                                                  glm::dvec2(r.uvMap.x, r.uvMap.y) +
                                              glm::dvec2(r.uvMap.z, r.uvMap.w);
                        if ((inRing || inBand) && uv.x >= 0.0 && uv.y >= 0.0 && uv.x <= 1.0 && uv.y <= 1.0)
                        {
                            const glm::dvec3 e3(windows[size_t(k)].Sample(uv));
                            const double e = std::max(e3.x, std::max(e3.y, e3.z));
                            const double m = GlowMask(spec, l) * kept;
                            masked = masked || spec.glowSide != GlowSide::BOTH || spec.neon.insideCutoff.enable ||
                                     spec.neon.outsideCutoff.enable || kept < 1.0;
                            if (e > 0.0 && m >= 1.0)
                            {
                                full += e3;
                            }
                            else if (e > 0.0 && m > 0.0)
                            {
                                parts.emplace_back(e3, m);
                            }
                        }
                        const double f = FillCoverage(spec, l);
                        // Walking front to back: this fill lies under those
                        // already in @c fill.
                        const glm::dvec4 own(glm::dvec3(spec.neon.opaqueColor) * f, f);
                        fill += own * (1.0 - fill.a);
                        kept *= 1.0 - f;
                    }

                    const glm::dvec4 expected = Composite(Expected(full, parts), fill);
                    // Where no mask is at play the blit reads the shared
                    // buffer, tonemap(sum E) texel by texel, instead: the same
                    // value tone-mapped before the bilinear fetch and not
                    // after, so either is right there.
                    glm::dvec4 other = expected;
                    if (inBand && !inRing && !masked)
                    {
                        const glm::dvec4 t = shared.Sample(p / glm::dvec2(FRAME_WIDTH, FRAME_HEIGHT));
                        other = t + fill * (1.0 - t.a);
                    }

                    // The captured frame is top row first; y here is GL's.
                    const size_t i = (size_t(FRAME_HEIGHT - 1 - y) * FRAME_WIDTH + size_t(x)) * 4;
                    double worst = 0.0;
                    double shortcut = 0.0;
                    for (int c = 0; c < 4; ++c)
                    {
                        auto levels = [&](double value)
                        { return std::fabs(double(frame[i + size_t(c)]) - std::min(std::max(value, 0.0), 1.0) * 255.0); };
                        worst = std::max(worst, levels(expected[c]));
                        shortcut = std::max(shortcut, levels(other[c]));
                    }
                    worst = std::min(worst, shortcut);
                    if (frame[i + 3] == 0 && expected.a == 0.0)
                    {
                        continue;
                    }
                    (inRing ? ring : blit).Add(worst);

                    // A soft edge crossing light: whatever the formula, the
                    // pixel is a blend of the ways of having the partly-there
                    // rects wholly or not at all, so it lies between the least
                    // and the most of those, channel by channel. A dark rim is
                    // a pixel under all of them. (Not merely between all out
                    // and all in: the peak normalisation can lower one channel
                    // when light is added to another.)
                    if (parts.empty() || (parts.size() == 1 && full == glm::dvec3(0.0)))
                    {
                        continue;
                    }
                    glm::dvec4 low(2.0);
                    glm::dvec4 high(-1.0);
                    for (size_t subset = 0; subset < (size_t(1) << parts.size()); ++subset)
                    {
                        glm::dvec3 light = full;
                        for (size_t k = 0; k < parts.size(); ++k)
                        {
                            light += (subset >> k & 1u) != 0 ? parts[k].first : glm::dvec3(0.0);
                        }
                        const glm::dvec4 one = Composite(Expected(light, {}), fill);
                        low = glm::min(low, one);
                        high = glm::max(high, one);
                    }
                    double outside = 0.0;
                    for (int c = 0; c < 3; ++c)
                    {
                        const double value = double(frame[i + size_t(c)]);
                        outside = std::max(outside, low[c] * 255.0 - value);
                        outside = std::max(outside, value - high[c] * 255.0);
                    }
                    soft.Add(outside);
                }
            }
        }

        /// The notch: where rect 0 is cut to nothing it must not darken the
        /// others, so the frame there is rect 1 drawn alone (@p alone). Weighting
        /// tonemap(sum E) by each rect's share failed this: rect 0's uncut light
        /// divided rect 1's inside its line. Below scale 1.0 the pixels in both
        /// rings are left out, where rect 1's line is its reduced window.
        void CompareCutSide(const RectSpec &cut, const RGBA &frame, const RGBA &alone,
                            const NeonBatchBlockData &block, float scale, Stats &stats)
        {
            for (int y = 0; y < FRAME_HEIGHT; ++y)
            {
                for (int x = 0; x < FRAME_WIDTH; ++x)
                {
                    const glm::dvec2 p(x + 0.5, y + 0.5);
                    bool bothRings = true;
                    for (int k = 0; k < 2; ++k)
                    {
                        const NeonBatchRect &r = block.rects[k];
                        bothRings = bothRings && InBox(p, r.ringOuter) && !InBox(p, r.ringHole);
                    }
                    if ((bothRings && scale < 1.0f) || GlowMask(cut, LocalOf(cut, p)) != 0.0)
                    {
                        continue;
                    }
                    const size_t i = (size_t(FRAME_HEIGHT - 1 - y) * FRAME_WIDTH + size_t(x)) * 4;
                    if (frame[i + 3] == 0 && alone[i + 3] == 0)
                    {
                        continue;
                    }
                    int worst = 0;
                    for (size_t c = 0; c < 4; ++c)
                    {
                        worst = std::max(worst, std::abs(int(frame[i + c]) - int(alone[i + c])));
                    }
                    stats.Add(worst);
                }
            }
        }

        // --- The scenes -------------------------------------------------------------

        RectSpec MakeRect(float width, float height, float x, float y, float glowRadius, float scale)
        {
            Config c = BaseConfig();
            ToolShapes::Sh(c, 0).geometry.width = width;
            ToolShapes::Sh(c, 0).geometry.height = height;
            ToolShapes::Sh(c, 0).geometry.position = glm::vec2(x, y);
            ToolShapes::Sh(c, 0).geometry.cornerRadius = 20.0f;
            NeonRectConfig &n = c.neon.rects[0];
            n.glowRadius = glowRadius;
            n.opaqueMode = OpaqueMode::NONE;
            n.hueRotationRate = 0.0f;
            RectSpec spec;
            spec.geometry = ToolShapes::Sh(c, 0).geometry;
            spec.glowSide = ToolShapes::Sh(c, 0).glowSide;
            spec.glowSideSoftness = ToolShapes::Sh(c, 0).glowSideSoftness;
            spec.neon = n;
            spec.scale = scale;
            return spec;
        }

        typedef struct BatchScene
        {
            const char *id;
            std::vector<RectSpec> rects;
        } BatchScene;

        std::vector<BatchScene> BuildScenes(float scale)
        {
            auto plus = [scale]()
            {
                return std::vector<RectSpec>{MakeRect(900.0f, 160.0f, 190.0f, 280.0f, 20.0f, scale),
                                             MakeRect(160.0f, 560.0f, 560.0f, 80.0f, 20.0f, scale)};
            };
            std::vector<BatchScene> scenes;

            std::vector<RectSpec> rg = plus();
            rg[0].neon.colorStops = {Stop(0.0f, 1.0f, 0.0f, 0.0f)};
            rg[1].neon.colorStops = {Stop(0.0f, 0.0f, 1.0f, 0.0f)};
            scenes.push_back({"red-green", rg});

            // A one-sided rect with a cutoff crossing a two-sided one.
            std::vector<RectSpec> band = plus();
            band[0].glowSide = GlowSide::OUTSIDE;
            band[0].neon.outsideCutoff = Cutoff{true, 18.0f, 4.0f};
            band[0].neon.colorStops = {Stop(0.0f, 1.0f, 0.5f, 0.1f)};
            band[1].neon.colorStops = {Stop(0.0f, 0.1f, 0.8f, 1.0f)};
            scenes.push_back({"band", band});

            scenes.push_back({"four", BuildRects(4, 0, scale)});

            // A front rect whose opaque fill covers part of the back one.
            std::vector<RectSpec> fill = plus();
            fill[1].neon.opaqueMode = OpaqueMode::BOTH;
            fill[1].neon.opaqueInsideCutoff = Cutoff{true, 30.0f, 8.0f};
            fill[1].neon.opaqueOutsideCutoff = Cutoff{true, 12.0f, 6.0f};
            scenes.push_back({"front-fill", fill});

            std::vector<RectSpec> all = plus();
            all[0].neon.opaqueMode = OpaqueMode::ALL;
            all[1].neon.opaqueMode = OpaqueMode::INSIDE;
            all[1].glowSide = GlowSide::INSIDE;
            all[1].neon.insideCutoff = Cutoff{true, 40.0f, 10.0f};
            scenes.push_back({"all-inside", all});
            return scenes;
        }

        void WriteImage(const std::string &dir, const std::string &name, const RGBA &image)
        {
            std::vector<unsigned char> rgb(size_t(FRAME_WIDTH) * FRAME_HEIGHT * 3);
            for (int y = 0; y < FRAME_HEIGHT; ++y)
            {
                for (int x = 0; x < FRAME_WIDTH; ++x)
                {
                    const size_t src = (size_t(y) * FRAME_WIDTH + size_t(x)) * 4;
                    for (size_t c = 0; c < 3; ++c)
                    {
                        rgb[(size_t(y) * FRAME_WIDTH + size_t(x)) * 3 + c] = image[src + c];
                    }
                }
            }
            WritePNG(dir + "/" + name + ".png", rgb, FRAME_WIDTH, FRAME_HEIGHT);
        }

        /// One rect's own effect, with a tap on its shared buffer.
        typedef struct SingleRig
        {
            EdgeLightingEffect effect;
            std::shared_ptr<BufferTap> tap = std::make_shared<BufferTap>();
        } SingleRig;

        /// One scene, one motion, one scale: the multi-rect effect beside each
        /// rect alone, frame for frame.
        bool CheckScene(const BatchScene &scene, Motion motion, float scale, const std::string &pngDir)
        {
            EdgeLightingEffect multi;
            CreateEffect(multi);
            const std::shared_ptr<BufferTap> multiTap = std::make_shared<BufferTap>();
            multi.AddRenderer(multiTap);
            std::vector<std::unique_ptr<SingleRig>> rigs;
            for (size_t i = 0; i < scene.rects.size(); ++i)
            {
                rigs.emplace_back(new SingleRig());
                CreateEffect(rigs.back()->effect);
                rigs.back()->effect.AddRenderer(rigs.back()->tap);
            }

            Stats shared;
            Stats blit;
            Stats ring;
            Stats cutSide;
            Stats soft;
            // The scenes that must have soft edges under another rect's light.
            const bool needSoft = std::strcmp(scene.id, "band") == 0 || std::strcmp(scene.id, "front-fill") == 0;
            const bool checkCutSide = std::strcmp(scene.id, "band") == 0;
            long skipped = 0;
            bool ok = true;
            for (int f = 0; f < FRAMES; ++f)
            {
                const std::vector<RectSpec> rects = RectsAt(scene.rects, motion, f, 0, false);
                multi.SetConfig(MultiConfig(rects));
                multi.Update(f == 0 ? 0.0f : 0.1f);
                const RGBA frame = RenderInTurn({&multi}, FRAME_WIDTH, FRAME_HEIGHT);
                std::vector<BufferTap *> taps;
                std::vector<EdgeLightingEffect *> inTurn;
                for (size_t i = 0; i < rigs.size(); ++i)
                {
                    rigs[i]->effect.SetConfig(SingleConfig(rects, i));
                    rigs[i]->effect.Update(f == 0 ? 0.0f : 0.1f);
                    inTurn.push_back(&rigs[i]->effect);
                    taps.push_back(rigs[i]->tap.get());
                }
                // The first frame, a moving one and the last.
                const bool sample = f == 0 || f == FRAMES / 2 || f == FRAMES - 1;
                NeonBatchBlockData block;
                std::vector<Image> windows;
                const bool summed = sample && ReadBatch(block, windows);
                const RGBA turn = RenderInTurn(inTurn, FRAME_WIDTH, FRAME_HEIGHT);
                if (!sample)
                {
                    continue;
                }
                if (!summed || windows.size() != scene.rects.size() || !multiTap->ready)
                {
                    std::printf("  %-10s FAIL: frame %d was not a summed frame of %zu rects\n", scene.id, f,
                                scene.rects.size());
                    return false;
                }

                long clamped = 0;
                const std::vector<double> ideal = IdealOf(taps, clamped);
                if (ideal.size() != multiTap->data.size())
                {
                    std::printf("  %-10s FAIL: buffer sizes differ\n", scene.id);
                    return false;
                }
                for (size_t i = 0; i + 3 < ideal.size(); i += 4)
                {
                    if (ideal[i + 3] <= 0.0 && multiTap->data[i + 3] == 0.0f)
                    {
                        continue;
                    }
                    double worst = 0.0;
                    for (size_t c = 0; c < 4; ++c)
                    {
                        worst = std::max(worst, std::fabs(double(multiTap->data[i + c]) - ideal[i + c]) * 255.0);
                    }
                    shared.Add(worst);
                }

                Image buffer;
                buffer.width = multiTap->texels.x;
                buffer.height = multiTap->texels.y;
                buffer.texels = multiTap->data;
                std::vector<size_t> drawing;
                for (size_t i = 0; i < rects.size(); ++i)
                {
                    drawing.push_back(i);
                }
                CompareFrame(rects, frame, buffer, block, windows, scale, drawing, blit, ring, soft, skipped);
                if (checkCutSide)
                {
                    const RGBA alone = RenderInTurn({&rigs[1]->effect}, FRAME_WIDTH, FRAME_HEIGHT);
                    CompareCutSide(rects[0], frame, alone, block, scale, cutSide);
                }

                if (!pngDir.empty() && motion == Motion::STILL && scale == 0.5f && f == 0)
                {
                    WriteImage(pngDir, std::string(scene.id) + "-add", frame);
                    WriteImage(pngDir, std::string(scene.id) + "-over", turn);
                }
            }

            const bool sharedOk = !shared.errors.empty() && shared.max <= SHARED_MAX;
            const bool frameOk = !blit.errors.empty() && blit.max <= FRAME_MAX &&
                                 (ring.errors.empty() || ring.max <= FRAME_MAX);
            const bool cutOk = !checkCutSide || (cutSide.errors.size() >= CUT_SIDE_MIN && cutSide.max <= CUT_SIDE_MAX);
            const bool softOk = (!needSoft || soft.errors.size() >= SOFT_EDGE_MIN) && soft.max <= (needSoft ? SOFT_EDGE_MAX : SOFT_EDGE_OTHER_MAX);
            ok = sharedOk && frameOk && cutOk && softOk;
            std::printf("  %-10s %-9s %4.2f | %8zu %6.3f %6.3f | %8zu %6.3f %6.3f | %8zu %6.3f %6.3f | %s\n",
                        scene.id, MotionName(motion), scale, shared.errors.size(), shared.max, shared.Percentile99(),
                        blit.errors.size(), blit.max, blit.Percentile99(), ring.errors.size(), ring.max,
                        ring.Percentile99(), ok ? "ok" : "FAIL");
            if (checkCutSide)
            {
                std::printf("  %-10s cut side against the other rect alone: %zu pixel(s), worst %.0f level(s) | %s\n",
                            scene.id, cutSide.errors.size(), cutSide.max, cutOk ? "ok" : "FAIL");
            }
            if (!soft.errors.empty())
            {
                std::printf("  %-10s soft edges over light, outside every rect in-or-out: %zu pixel(s), worst %.3f "
                            "level(s) | %s\n",
                            scene.id, soft.errors.size(), soft.max, softOk ? "ok" : "FAIL");
            }
            std::fflush(stdout);
            return ok;
        }

        /// Rects whose glows never meet: summing them must change nothing.
        bool CheckDisjoint(float scale, const std::string &pngDir)
        {
            std::vector<RectSpec> rects = {MakeRect(300.0f, 200.0f, 60.0f, 60.0f, 3.0f, scale),
                                           MakeRect(300.0f, 200.0f, 900.0f, 440.0f, 3.0f, scale)};
            rects[0].neon.outsideCutoff = Cutoff{true, 40.0f, 8.0f};
            rects[1].neon.outsideCutoff = Cutoff{true, 40.0f, 8.0f};
            rects[1].neon.opaqueMode = OpaqueMode::BOTH;
            rects[1].neon.opaqueOutsideCutoff = Cutoff{true, 20.0f, 4.0f};
            bool ok = true;
            for (Motion motion : {Motion::STILL, Motion::HUE, Motion::INTENSITY})
            {
                EdgeLightingEffect multi;
                CreateEffect(multi);
                EdgeLightingEffect a;
                EdgeLightingEffect b;
                CreateEffect(a);
                CreateEffect(b);
                int worst = 0;
                long differing = 0;
                RGBA worstGot;
                RGBA worstWant;
                for (int f = 0; f < FRAMES; ++f)
                {
                    const std::vector<RectSpec> now = RectsAt(rects, motion, f, 0, false);
                    multi.SetConfig(MultiConfig(now));
                    multi.Update(0.1f);
                    a.SetConfig(SingleConfig(now, 0));
                    a.Update(0.1f);
                    b.SetConfig(SingleConfig(now, 1));
                    b.Update(0.1f);
                    const RGBA got = RenderInTurn({&multi}, FRAME_WIDTH, FRAME_HEIGHT);
                    const RGBA want = RenderInTurn({&a, &b}, FRAME_WIDTH, FRAME_HEIGHT);
                    for (size_t i = 0; i < got.size(); ++i)
                    {
                        const int d = std::abs(int(got[i]) - int(want[i]));
                        worst = std::max(worst, d);
                        differing += d != 0;
                        if (d > 1 && d >= worst && !pngDir.empty() && scale == 0.5f)
                        {
                            worstGot = got;
                            worstWant = want;
                        }
                    }
                }
                if (!worstGot.empty())
                {
                    WriteImage(pngDir, "disjoint-add", worstGot);
                    WriteImage(pngDir, "disjoint-over", worstWant);
                }
                const bool pass = worst <= DISJOINT_MAX;
                std::printf("  disjoint   %-9s %4.2f | worst %d level(s), %ld channel(s) differ over %d frames | %s\n",
                            MotionName(motion), scale, worst, differing, FRAMES, pass ? "ok" : "FAIL");
                ok = ok && pass;
            }
            return ok;
        }

        // --- Where rings cross ------------------------------------------------------

        std::vector<BatchScene> BuildCrossingScenes(float scale)
        {
            std::vector<BatchScene> scenes;

            auto bar = [scale](float w, float h, float x, float y, const ColorStop &colour, float lineWidth)
            {
                RectSpec spec = MakeRect(w, h, x, y, 20.0f, scale);
                spec.neon.colorStops = {colour};
                spec.neon.lineWidth = lineWidth;
                return spec;
            };

            scenes.push_back({"red-green", {bar(900.0f, 160.0f, 190.0f, 280.0f, Stop(0.0f, 1.0f, 0.0f, 0.0f), 4.0f),
                                            bar(160.0f, 560.0f, 560.0f, 80.0f, Stop(0.0f, 0.0f, 1.0f, 0.0f), 4.0f)}});

            // Two bars each way, so tiles of rects 1, 2 and 3 and three rings deep.
            scenes.push_back({"four", {bar(900.0f, 140.0f, 190.0f, 200.0f, Stop(0.0f, 1.0f, 0.2f, 0.1f), 6.0f),
                                       bar(150.0f, 600.0f, 400.0f, 60.0f, Stop(0.0f, 0.1f, 1.0f, 0.2f), 2.0f),
                                       bar(860.0f, 150.0f, 210.0f, 214.0f, Stop(0.0f, 0.2f, 0.4f, 1.0f), 1.0f),
                                       bar(150.0f, 560.0f, 412.0f, 80.0f, Stop(0.0f, 1.0f, 0.9f, 0.1f), 3.0f)}});

            std::vector<RectSpec> thin = {bar(900.0f, 160.0f, 190.0f, 280.0f, Stop(0.0f, 1.0f, 0.0f, 0.0f), 1.0f),
                                          bar(160.0f, 560.0f, 560.0f, 80.0f, Stop(0.0f, 0.0f, 0.0f, 1.0f), 1.0f)};
            for (RectSpec &spec : thin)
            {
                spec.neon.colorStops = {Stop(0.0f, 1.0f, 0.1f, 0.1f), Stop(0.33f, 0.1f, 1.0f, 0.1f),
                                        Stop(0.66f, 0.1f, 0.1f, 1.0f)};
                spec.neon.hueRotationRate = 0.4f;
            }
            scenes.push_back({"thin-hue", thin});
            return scenes;
        }

        /// An effect with the neon only, drawing with or without crossing tiles.
        void CreateTiled(EdgeLightingEffect &effect, bool tiles)
        {
            CreateWithBypass(effect, tiles ? 0u : static_cast<uint32_t>(NeonBypass::CROSSING_TILES));
        }

        /// Whether two or more rings of @p block hold the pixel centre @p p.
        int RingsAt(const NeonBatchBlockData &block, glm::dvec2 p)
        {
            int n = 0;
            for (int k = 0; k < int(block.info.x); ++k)
            {
                const NeonBatchRect &r = block.rects[k];
                n += InBox(p, r.ringOuter) && !InBox(p, r.ringHole) ? 1 : 0;
            }
            return n;
        }

        /// A 4x nearest-neighbour crop of @p image around (@p cx, @p cy), top row first.
        void WriteCrop(const std::string &dir, const std::string &name, const RGBA &image, int cx, int cy)
        {
            const int HALF = 40;
            const int ZOOM = 4;
            const int side = 2 * HALF * ZOOM;
            std::vector<unsigned char> rgb(size_t(side) * size_t(side) * 3);
            for (int y = 0; y < side; ++y)
            {
                for (int x = 0; x < side; ++x)
                {
                    const int sx = std::min(std::max(cx - HALF + x / ZOOM, 0), FRAME_WIDTH - 1);
                    const int sy = std::min(std::max(cy - HALF + y / ZOOM, 0), FRAME_HEIGHT - 1);
                    for (size_t c = 0; c < 3; ++c)
                    {
                        rgb[(size_t(y) * size_t(side) + size_t(x)) * 3 + c] =
                            image[(size_t(sy) * FRAME_WIDTH + size_t(sx)) * 4 + c];
                    }
                }
            }
            WritePNG(dir + "/" + name + ".png", rgb, side, side);
        }

        /// The crossing pixels of the summed frame against tonemap(sum E_k),
        /// with the tiles and, as the control, without. E_k is rect k's window
        /// in the same scene at scale 1.0: its linear light, one texel a pixel,
        /// shaded by pass 1b and so by none of the tile's draws.
        bool CheckCrossing(const BatchScene &scene, float scale, const std::string &pngDir)
        {
            EdgeLightingEffect tiled;
            CreateTiled(tiled, true);
            EdgeLightingEffect plain;
            CreateTiled(plain, false);
            EdgeLightingEffect reference;
            CreateTiled(reference, false);
            std::vector<RectSpec> full = scene.rects;
            for (RectSpec &spec : full)
            {
                spec.scale = 1.0f;
            }

            Stats on;
            Stats off;
            for (int f = 0; f < FRAMES; ++f)
            {
                // The hue scene turns; the others hold, so the field schedule
                // draws the rings and their tiles through both of its paths.
                const float dt = f == 0 ? 0.0f : 0.1f;
                const Config config = MultiConfig(scene.rects);
                tiled.SetConfig(config);
                tiled.Update(dt);
                plain.SetConfig(config);
                plain.Update(dt);
                reference.SetConfig(MultiConfig(full));
                reference.Update(dt);
                const RGBA frame = RenderInTurn({&tiled}, FRAME_WIDTH, FRAME_HEIGHT);
                NeonBatchBlockData block;
                std::vector<Image> windows;
                if (!ReadBatch(block, windows))
                {
                    std::printf("  %-10s FAIL: frame %d was not a summed frame\n", scene.id, f);
                    return false;
                }
                const RGBA without = RenderInTurn({&plain}, FRAME_WIDTH, FRAME_HEIGHT);
                RenderInTurn({&reference}, FRAME_WIDTH, FRAME_HEIGHT);
                NeonBatchBlockData referenceBlock;
                std::vector<Image> light;
                if (!ReadBatch(referenceBlock, light) || light.size() != windows.size())
                {
                    std::printf("  %-10s FAIL: the scale 1.0 reference was not a summed frame\n", scene.id);
                    return false;
                }
                if (f != 0 && f != FRAMES / 2 && f != FRAMES - 1)
                {
                    continue;
                }

                glm::ivec2 crop(-1);
                for (int y = 0; y < FRAME_HEIGHT; ++y)
                {
                    for (int x = 0; x < FRAME_WIDTH; ++x)
                    {
                        if (RingsAt(block, glm::dvec2(x + 0.5, y + 0.5)) < 2)
                        {
                            continue;
                        }
                        const size_t i = (size_t(FRAME_HEIGHT - 1 - y) * FRAME_WIDTH + size_t(x)) * 4;
                        const glm::dvec2 p(x + 0.5, y + 0.5);
                        glm::dvec3 sum(0.0);
                        for (size_t k = 0; k < light.size(); ++k)
                        {
                            const NeonBatchRect &r = referenceBlock.rects[k];
                            const glm::dvec2 uv = (p - glm::dvec2(r.centerHalf.x, r.centerHalf.y)) *
                                                      glm::dvec2(r.uvMap.x, r.uvMap.y) +
                                                  glm::dvec2(r.uvMap.z, r.uvMap.w);
                            if (uv.x >= 0.0 && uv.y >= 0.0 && uv.x <= 1.0 && uv.y <= 1.0)
                            {
                                sum += glm::dvec3(light[k].Sample(uv));
                            }
                        }
                        const Rgb graded = ToneMap(Rgb{sum.x, sum.y, sum.z});
                        double worstOn = 0.0;
                        double worstOff = 0.0;
                        for (size_t c = 0; c < 3; ++c)
                        {
                            const double want = graded[c] * 255.0;
                            worstOn = std::max(worstOn, std::fabs(double(frame[i + c]) - want));
                            worstOff = std::max(worstOff, std::fabs(double(without[i + c]) - want));
                        }
                        if (crop.x < 0 && worstOff > 24.0)
                        {
                            crop = glm::ivec2(x, FRAME_HEIGHT - 1 - y);
                        }
                        on.Add(worstOn);
                        off.Add(worstOff);
                    }
                }
                if (!pngDir.empty() && f == 0 && scale < 1.0f)
                {
                    const std::string stem = std::string(scene.id) + "-c4-" + std::to_string(int(scale * 100.0f));
                    WriteImage(pngDir, stem, frame);
                    WriteImage(pngDir, stem + "-off", without);
                    if (crop.x >= 0)
                    {
                        WriteCrop(pngDir, stem + "-crop", frame, crop.x, crop.y);
                        WriteCrop(pngDir, stem + "-off-crop", without, crop.x, crop.y);
                    }
                }
            }
            // At scale 1.0 a window already holds the full-resolution light, so
            // the control can only fail below it.
            const bool match = on.errors.size() >= CROSS_MIN && on.max <= CROSS_MAX;
            const bool control = scale >= 1.0f || off.max > CROSS_MAX;
            std::printf("  %-10s crossing %4.2f | %8zu pixel(s) | tiles %7.3f p99 %6.3f | without %7.3f p99 %6.3f | %s\n",
                        scene.id, scale, on.errors.size(), on.max, on.Percentile99(), off.max, off.Percentile99(),
                        match && control ? "ok" : "FAIL");
            std::fflush(stdout);
            return match && control;
        }

        /// A thin line of rect 1 crossing rect 0's ring must have the profile
        /// it has just outside that ring. Rect 0 is given no light, so the
        /// frame in its ring is rect 1's light as rect 0's ring reads it.
        bool CheckSharpness(float scale)
        {
            std::vector<RectSpec> rects = {MakeRect(900.0f, 160.0f, 190.0f, 280.0f, 20.0f, scale),
                                           MakeRect(160.0f, 560.0f, 560.0f, 80.0f, 20.0f, scale)};
            rects[0].neon.intensity = 0.0f;
            rects[0].neon.lineWidth = 8.0f;
            rects[1].neon.lineWidth = 1.0f;
            rects[1].neon.colorStops = {Stop(0.0f, 0.1f, 1.0f, 0.4f)};

            int worst[2] = {0, 0};
            size_t compared = 0;
            for (int pass = 0; pass < 2; ++pass)
            {
                EdgeLightingEffect effect;
                CreateTiled(effect, pass == 0);
                RGBA frame;
                for (int f = 0; f < 3; ++f)
                {
                    effect.SetConfig(MultiConfig(rects));
                    effect.Update(f == 0 ? 0.0f : 0.1f);
                    frame = RenderInTurn({&effect}, FRAME_WIDTH, FRAME_HEIGHT);
                }
                NeonBatchBlockData block;
                std::vector<Image> windows;
                if (!ReadBatch(block, windows))
                {
                    std::printf("  sharpness  FAIL: not a summed frame\n");
                    return false;
                }
                // Rect 1's left and right sides (vertical lines) through rect
                // 0's bottom and top straights, each row inside the ring against
                // the first row past it that no ring but rect 1's holds.
                const NeonBatchRect &ring = block.rects[0];
                const double sides[2] = {560.0, 720.0};
                const double edges[2] = {double(FRAME_HEIGHT - 440), double(FRAME_HEIGHT - 280)};
                for (double edge : edges)
                {
                    for (double side : sides)
                    {
                        const int x0 = int(side) - 8;
                        const int beside = int(edge > 0.5 * (ring.ringOuter.y + ring.ringOuter.w) ? ring.ringOuter.w + 1
                                                                                                  : ring.ringOuter.y - 2);
                        for (int y = int(edge) - 3; y <= int(edge) + 3; ++y)
                        {
                            if (RingsAt(block, glm::dvec2(side + 0.5, y + 0.5)) < 2)
                            {
                                continue;
                            }
                            for (int x = x0; x <= x0 + 16; ++x)
                            {
                                const size_t a = (size_t(FRAME_HEIGHT - 1 - y) * FRAME_WIDTH + size_t(x)) * 4;
                                const size_t b = (size_t(FRAME_HEIGHT - 1 - beside) * FRAME_WIDTH + size_t(x)) * 4;
                                for (size_t c = 0; c < 3; ++c)
                                {
                                    worst[pass] = std::max(worst[pass], std::abs(int(frame[a + c]) - int(frame[b + c])));
                                }
                                compared += pass == 0 ? 1 : 0;
                            }
                        }
                    }
                }
            }
            const bool match = compared >= 200 && worst[0] <= SHARP_MAX;
            const bool control = scale >= 1.0f || worst[1] > SHARP_MAX;
            std::printf("  sharpness  %4.2f | %zu pixel(s) | across the ring vs beside it: tiles %d, without %d level(s) "
                        "| %s\n",
                        scale, compared, worst[0], worst[1], match && control ? "ok" : "FAIL");
            return match && control;
        }
    }

    int BatchReferenceCheck(int argc, char **argv)
    {
        std::string pngDir;
        for (int i = 2; i < argc; ++i)
        {
            if (std::strcmp(argv[i], "--png") == 0 && i + 1 < argc)
            {
                pngDir = argv[++i];
                std::filesystem::create_directories(pngDir);
            }
        }

        const GLSession gl;
        std::printf("%s\n", RendererName().c_str());
        std::printf("batch-reference: levels of 255; shared = shared buffer against tonemap(sum E_i), "
                    "blit / ring = frame against the mask mirror (ring at scale 1.0 only)\n");
        std::printf("  %-10s %-9s %-4s | %8s %6s %6s | %8s %6s %6s | %8s %6s %6s |\n", "scene", "motion", "scale",
                    "shared n", "max", "p99", "blit n", "max", "p99", "ring n", "max", "p99");
        bool ok = true;
        for (float scale : {1.0f, 0.5f, 0.35f})
        {
            const std::vector<BatchScene> scenes = BuildScenes(scale);
            for (const BatchScene &scene : scenes)
            {
                for (Motion motion : {Motion::STILL, Motion::HUE, Motion::INTENSITY})
                {
                    ok = CheckScene(scene, motion, scale, pngDir) && ok;
                }
            }
            ok = CheckDisjoint(scale, pngDir) && ok;
            for (const BatchScene &scene : BuildCrossingScenes(scale))
            {
                ok = CheckCrossing(scene, scale, pngDir) && ok;
            }
            ok = CheckSharpness(scale) && ok;
        }
        std::printf("%s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 1;
    }
}
