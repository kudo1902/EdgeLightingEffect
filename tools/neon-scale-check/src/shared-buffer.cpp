#include "probe-id.h"
#include "modes.h"

#include "config-shapes.h"
#include "harness.h"
#include "scenes.h"

#include "pass-recorder.h"

#include "buffer/shared-buffer-registry.h"
#include "buffer/shared-buffer.h"
#include "gl/gl-header.h"
#include "renderer/base-renderer.h"
#include "gl/capture-util.h"
#include "util/geometry-utils.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace NeonScaleCheck
{
    namespace
    {
        /// The share of the frame's light ON THE LINE (Rec. 709 luma above the
        /// clear, over the pixels within the filament's half-width of the
        /// edge) the buffer has to carry, blitted back, on a scene nothing
        /// masks. Measured on the line because the halo and the bloom carry
        /// most of a frame's light: without the filament the whole frame still
        /// came back at 0.93-0.995 of it, the line itself far lower.
        const double SHARED_MIN_LINE_ENERGY = 0.9;

        /// The page's clear, as harness.cpp's Render draws it.
        const float CLEAR[3] = {5.0f / 255.0f, 5.0f / 255.0f, 8.0f / 255.0f};

        /// What a scene's frame is drawn with besides the scene itself.
        typedef struct Variant
        {
            const char *id;
            float hueRotationRate; ///< 0: still, pass 1b shades. Non-zero: the field composites in its place.
        } Variant;

        const Variant VARIANTS[] = {{"still", 0.0f}, {"hue", 0.5f}};

        /// What a reader saw of the shared buffer in one Render.
        typedef struct Seen
        {
            bool ready = false;
            uint64_t version = 0;
            glm::ivec2 viewport{0};
            glm::ivec2 texels{0};
            GLuint texture = 0;
        } Seen;

        /// An internal reader of the neon's shared buffer, as a library
        /// renderer would be one: it takes the buffer in every Render and
        /// records what it was handed. Draws nothing. The check registers one
        /// after the neon and one before it: the effect runs every layer's
        /// offscreen phase before any layer's Render, so both must see the
        /// same image.
        class SharedBufferProbe : public BaseRenderer
        {
        public:
            bool Initialize() override { return true; }
            void Update(const FrameContext &) override {}
            void Render(const FrameContext &) override
            {
                const auto buffer = GetSharedBufferRegistry()->Find(SharedBufferId::NEON);
                mSeen = Seen{};
                if (buffer)
                {
                    mSeen = Seen{buffer->IsReady(), buffer->GetVersion(), buffer->GetViewport(), buffer->GetTexels(),
                                 buffer->GetTextureId()};
                }
            }
            void OnConfigChanged(const Config &) override {}
            /// Registered so the effect accepts this probe; one id per probe.
            const RendererId mId = ToolsCommon::NewProbeId();
            RendererId GetRendererId() const override { return mId; }

            /// What the last Render was handed.
            const Seen &Last() const { return mSeen; }

        private:
            Seen mSeen;
        };

        /// Whether anything but the glow lands on the frame or masks it: the
        /// one-sided cut, a cutoff, the opaque fill. The buffer holds none of
        /// those, so its light is compared only where none is set.
        bool IsUnmasked(const Config &c)
        {
            return c.shapes[0].glowSide == GlowSide::BOTH && !c.neon.rects[0].insideCutoff.enable &&
                   !c.neon.rects[0].outsideCutoff.enable && c.neon.rects[0].opaqueMode == OpaqueMode::NONE;
        }

        /// The buffer's texels as RGBA floats, bottom row first, read through
        /// a framebuffer of our own over its texture: a reader samples the
        /// shared buffer's texture, never binds the producer's framebuffer.
        std::vector<float> ReadBuffer(const Seen &seen)
        {
            const int w = seen.texels.x;
            const int h = seen.texels.y;
            std::vector<float> texels(size_t(w) * h * 4, 0.0f);
            // Outside any frame (no context to read the target from): the
            // host-side readback saves and restores what is bound itself.
            GLint previous = 0;
            glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previous);
            GLuint fbo = 0;
            glGenFramebuffers(1, &fbo);
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, seen.texture, 0);
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE)
            {
                glPixelStorei(GL_PACK_ALIGNMENT, 1);
                glReadPixels(0, 0, w, h, GL_RGBA, GL_FLOAT, texels.data());
            }
            glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(previous));
            glDeleteFramebuffers(1, &fbo);
            return texels;
        }

        /// The buffer as the neon's blit reads it - bilinear, clamped to its
        /// edge, at each pixel centre's uv over the viewport - composited over
        /// the clear, with no cut, cutoffs or dither: FRAME_WIDTH x
        /// FRAME_HEIGHT RGB, top row first, like Render's frames.
        RGB BlitBack(const Seen &seen, const std::vector<float> &texels)
        {
            RGB out(size_t(FRAME_WIDTH) * FRAME_HEIGHT * 3);
            const int w = seen.texels.x;
            const int h = seen.texels.y;
            auto texel = [&](int x, int y, int k)
            {
                x = std::min(std::max(x, 0), w - 1);
                y = std::min(std::max(y, 0), h - 1);
                return texels[(size_t(y) * w + x) * 4 + k];
            };
            for (int row = 0; row < FRAME_HEIGHT; ++row)
            {
                const int y = FRAME_HEIGHT - 1 - row; // gl_FragCoord rows run up
                for (int x = 0; x < FRAME_WIDTH; ++x)
                {
                    const float u = (float(x) + 0.5f) / float(seen.viewport.x);
                    const float v = (float(y) + 0.5f) / float(seen.viewport.y);
                    float rgba[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                    if (u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f)
                    {
                        const float fx = u * static_cast<float>(w) - 0.5f;
                        const float fy = v * static_cast<float>(h) - 0.5f;
                        const int x0 = int(std::floor(fx));
                        const int y0 = int(std::floor(fy));
                        const float ax = fx - static_cast<float>(x0);
                        const float ay = fy - static_cast<float>(y0);
                        for (int k = 0; k < 4; ++k)
                        {
                            const float bottom = texel(x0, y0, k) * (1.0f - ax) + texel(x0 + 1, y0, k) * ax;
                            const float top = texel(x0, y0 + 1, k) * (1.0f - ax) + texel(x0 + 1, y0 + 1, k) * ax;
                            rgba[k] = bottom * (1.0f - ay) + top * ay;
                        }
                    }
                    for (int k = 0; k < 3; ++k)
                    {
                        const float c = rgba[k] + CLEAR[k] * (1.0f - rgba[3]);
                        out[(size_t(row) * FRAME_WIDTH + x) * 3 + k] =
                            static_cast<unsigned char>(std::lround(std::min(std::max(c, 0.0f), 1.0f) * 255.0f));
                    }
                }
            }
            return out;
        }

        /// The buffer over black, top row first, its own size.
        RGB BufferImage(const Seen &seen, const std::vector<float> &texels)
        {
            const int w = seen.texels.x;
            const int h = seen.texels.y;
            RGB out(size_t(w) * h * 3);
            for (int row = 0; row < h; ++row)
            {
                const int y = h - 1 - row;
                for (int x = 0; x < w; ++x)
                {
                    for (int k = 0; k < 3; ++k)
                    {
                        const float c = texels[(size_t(y) * w + x) * 4 + k];
                        out[(size_t(row) * w + x) * 3 + k] =
                            static_cast<unsigned char>(std::lround(std::min(std::max(c, 0.0f), 1.0f) * 255.0f));
                    }
                }
            }
            return out;
        }

        /// A rect with the shape it is drawn on (E1: the outline is the shape's).
        typedef struct ShapedRect : public NeonRectConfig
        {
            Shape shape;
        } ShapedRect;

        /// The light of @p image on the line of @p config's rect - Rec. 709
        /// luma above the clear, summed over the pixels whose centre lies
        /// within the filament's half-width (at least 1.5 px) of the edge -
        /// against @p reference's over the same pixels.
        double LineEnergyRatioRect(const RGB &image, const RGB &reference, const ShapedRect &rect)
        {
            const glm::vec2 half(rect.shape.geometry.width * 0.5f, rect.shape.geometry.height * 0.5f);
            const glm::vec2 centre = rect.shape.geometry.position + half;
            const float radius = GeometryUtils::GetEffectiveCornerRadius(rect.shape.geometry);
            const float band = std::max(rect.lineWidth * 0.5f, 1.5f);
            const double clear = 0.2126 * 5.0 + 0.7152 * 5.0 + 0.0722 * 8.0;
            double sumImage = 0.0;
            double sumReference = 0.0;
            for (int y = 0; y < FRAME_HEIGHT; ++y)
            {
                for (int x = 0; x < FRAME_WIDTH; ++x)
                {
                    // sdRoundBox, in app px (top-left origin: the box is symmetric).
                    const glm::vec2 p = glm::vec2(float(x) + 0.5f, float(y) + 0.5f) - centre;
                    const glm::vec2 q = glm::abs(p) - half + glm::vec2(radius);
                    const float d = std::min(std::max(q.x, q.y), 0.0f) + glm::length(glm::max(q, glm::vec2(0.0f))) - radius;
                    if (std::fabs(d) > band)
                    {
                        continue;
                    }
                    const size_t i = (size_t(y) * FRAME_WIDTH + x) * 3;
                    sumImage += 0.2126 * image[i] + 0.7152 * image[i + 1] + 0.0722 * image[i + 2] - clear;
                    sumReference += 0.2126 * reference[i] + 0.7152 * reference[i + 1] + 0.0722 * reference[i + 2] - clear;
                }
            }
            return sumReference != 0.0 ? sumImage / sumReference : 1.0;
        }

        /// The same for rect 0 of @p config.
        double LineEnergyRatio(const RGB &image, const RGB &reference, const Config &config)
        {
            ShapedRect rect;
            static_cast<NeonRectConfig &>(rect) = config.neon.rects[0];
            rect.shape = config.GetShapeOf(config.neon.rects[0]);
            return LineEnergyRatioRect(image, reference, rect);
        }

        /// Whether @p seen describes a frame drawn at FRAME_WIDTH x
        /// FRAME_HEIGHT at @p config's scale: that viewport, and the whole of
        /// it at the scale, floor(viewport * scale) texels.
        bool DescribesFrame(const Seen &seen, const Config &config)
        {
            const glm::ivec2 texels(int(float(FRAME_WIDTH) * config.neon.resolutionScale),
                                    int(float(FRAME_HEIGHT) * config.neon.resolutionScale));
            return seen.viewport == glm::ivec2(FRAME_WIDTH, FRAME_HEIGHT) && seen.texels == texels &&
                   seen.texture != 0;
        }

        /// @p from's rect at half its size and moved off its centre, so most of
        /// the glow @p from drew lies outside the window the moved rect's write
        /// draws into.
        Config MovedRect(const Config &from)
        {
            Config to = from;
            to.shapes[0].geometry.width *= 0.5f;
            to.shapes[0].geometry.height *= 0.5f;
            to.shapes[0].geometry.position.x += from.shapes[0].geometry.width * 0.4f;
            to.shapes[0].geometry.position.y += from.shapes[0].geometry.height * 0.3f;
            return to;
        }

        /// How many texels of @p seen differ at all from @p reference's, both
        /// read back with ReadBuffer; -1 when either is not ready or the two
        /// are not the same size.
        long CountDifferingTexels(const Seen &seen, const Seen &reference)
        {
            if (!seen.ready || !reference.ready || seen.texels != reference.texels)
            {
                return -1;
            }
            const std::vector<float> a = ReadBuffer(seen);
            const std::vector<float> b = ReadBuffer(reference);
            long differ = 0;
            for (size_t i = 0; i < a.size(); i += 4)
            {
                differ += a[i] != b[i] || a[i + 1] != b[i + 1] || a[i + 2] != b[i + 2] || a[i + 3] != b[i + 3];
            }
            return differ;
        }

        /// Scene @p scene's rect, placed at @p position and sized, with
        /// nothing that masks the glow: the shared buffer holds none of the
        /// cut, the cutoffs or the fill, so its light on the line is compared
        /// only where none is set.
        ShapedRect SceneRect(int scene, glm::vec2 position, float width, float height)
        {
            Config c = BaseConfig();
            SCENES[scene].apply(c);
            ShapedRect r;
            static_cast<NeonRectConfig &>(r) = c.neon.rects[0];
            r.shape = c.shapes[0];
            r.shape.geometry.position = position;
            r.shape.geometry.width = width;
            r.shape.geometry.height = height;
            r.shape.glowSide = GlowSide::BOTH;
            r.insideCutoff.enable = false;
            r.outsideCutoff.enable = false;
            r.opaqueMode = OpaqueMode::NONE;
            return r;
        }

        /// @p rects as one group at @p scale.
        Config GroupConfig(const std::vector<ShapedRect> &rects, float scale)
        {
            Config c = BaseConfig();
            c.neon.resolutionScale = scale;
            ToolShapes::ClearRects(c);
            for (const ShapedRect &r : rects)
            {
                ToolShapes::AddRectOnShape(c, r, r.shape);
            }
            return c;
        }

        /// How many draws of @p kind the recorder saw in one frame of @p effect.
        int CountDraws(EdgeLightingEffect &effect, NeonTools::PassKind kind)
        {
            int n = 0;
            for (const NeonTools::DrawRecord &d : RecordDraws(effect))
            {
                // Several rects' combine is one add per window and then one
                // tone map (the resolve): count the two together.
                n += d.kind == kind ||
                     (kind == NeonTools::PassKind::PCOMBINE && d.kind == NeonTools::PassKind::PRESOLVE);
            }
            return n;
        }

        /// The frames of a config change as a host draws them: the first frame
        /// after the change, then a second with nothing moved. Returns the
        /// combine draws of each: the window adds and the resolve.
        void ChangeAndHold(EdgeLightingEffect &effect, const Config &config, int &first, int &second)
        {
            effect.SetConfig(config);
            effect.Update(0.0f);
            first = CountDraws(effect, NeonTools::PassKind::PCOMBINE);
            second = CountDraws(effect, NeonTools::PassKind::PCOMBINE);
        }

        /// The multi-rect half of the check: the shared buffer holds every
        /// rect that draws. Returns the failures.
        int MultiRectChecks(const std::shared_ptr<SharedBufferProbe> &, const std::string &imagesDir)
        {
            NeonTools::PassRecorder::Install();
            NeonTools::PassRecorder::SetReadback(false);
            int failures = 0;

            // 1. Scenes of two and three rects, every scale, still and under
            // the hue: ready, describing the frame, its light on EVERY rect's
            // line, and a still frame moving nothing - not the version, not a
            // combine draw.
            struct Pair
            {
                int a;
                int b;
                int c; // -1: two rects
            };
            const Pair PAIRS[] = {{0, 3, -1}, {9, 10, -1}, {1, 4, 2}};
            std::printf("\nseveral rects (each: the lowest light on a rect's line against the frame's; c = combine "
                        "draws on a held frame; f = redrawn under the hue)\n");
            std::printf("%-12s %-6s", "rects", "frame");
            static const int MULTI_SCALES[] = {0, 2, 4};
            for (int s : MULTI_SCALES)
            {
                std::printf(" %10s", SCALE_TAGS[s]);
            }
            std::printf("\n");
            int fieldCells = 0;
            for (const Variant &variant : VARIANTS)
            {
                for (const Pair &pair : PAIRS)
                {
                    char label[32];
                    std::snprintf(label, sizeof(label), "%d+%d%s", pair.a, pair.b, pair.c >= 0 ? "+3" : "");
                    std::printf("%-12s %-6s", label, variant.id);
                    for (int s : MULTI_SCALES)
                    {
                        std::vector<ShapedRect> rects;
                        rects.push_back(SceneRect(pair.a, glm::vec2(60.0f, 60.0f), 560.0f, 320.0f));
                        rects.push_back(SceneRect(pair.b, glm::vec2(380.0f, 200.0f), 600.0f, 360.0f));
                        if (pair.c >= 0)
                        {
                            rects.push_back(SceneRect(pair.c, glm::vec2(700.0f, 90.0f), 440.0f, 300.0f));
                        }
                        static const float RATES[] = {0.5f, -0.3f, 0.2f};
                        for (size_t i = 0; i < rects.size(); ++i)
                        {
                            rects[i].hueRotationRate = variant.hueRotationRate != 0.0f ? RATES[i] : 0.0f;
                        }
                        const Config config = GroupConfig(rects, SCALES[s]);

                        EdgeLightingEffect effect;
                        CreateEffect(effect);
                        const std::shared_ptr<SharedBufferProbe> reader = std::make_shared<SharedBufferProbe>();
                        effect.AddRenderer(reader);
                        if (variant.hueRotationRate != 0.0f)
                        {
                            effect.SetConfig(config);
                            effect.Update(1.0f / 60.0f);
                            RenderOnce(effect, FRAME_WIDTH, FRAME_HEIGHT);
                            effect.Update(1.0f / 60.0f);
                        }
                        const RGB frame = Render(effect, config);
                        const Seen seen = reader->Last();
                        if (!seen.ready || !DescribesFrame(seen, config))
                        {
                            std::printf(" %10s", "nobuf!");
                            ++failures;
                            continue;
                        }
                        const std::vector<float> texels = ReadBuffer(seen);
                        const int held = CountDraws(effect, NeonTools::PassKind::PCOMBINE);
                        const bool moved = reader->Last().version != seen.version;

                        const RGB blitted = BlitBack(seen, texels);
                        double lowest = 1e9;
                        for (const ShapedRect &r : rects)
                        {
                            lowest = std::min(lowest, LineEnergyRatioRect(blitted, frame, r));
                        }
                        bool bad = lowest < SHARED_MIN_LINE_ENERGY;
                        char mark = ' ';
                        if (variant.hueRotationRate == 0.0f && (moved || held != 0))
                        {
                            mark = 'c';
                            bad = true;
                        }
                        else if (variant.hueRotationRate != 0.0f && moved)
                        {
                            mark = 'f';
                            ++fieldCells;
                        }
                        std::printf(" %c l%5.3f%s ", mark, lowest, bad ? "!" : " ");
                        failures += bad;
                        if (!imagesDir.empty())
                        {
                            const std::string path = imagesDir + "/multi_" + label + "_" + variant.id + "_" +
                                                     SCALE_TAGS[s] + ".png";
                            if (!WritePNG(path, BufferImage(seen, texels), seen.texels.x, seen.texels.y))
                            {
                                std::fprintf(stderr, "neon-scale-check: cannot write %s\n", path.c_str());
                                return failures + 1;
                            }
                        }
                    }
                    std::printf("\n");
                }
            }
            std::printf("redrawn under the hue (f) in %d of the hue variant's cells\n", fieldCells);
            failures += fieldCells == 0;

            // 2. Switching between one rect and several, rect 0 disabled, none
            // enabled, an empty group. Each state's buffer is compared texel
            // for texel with a fresh effect given the same config: a stale
            // texel from the state before is the failure it looks for (the
            // windowed clear across a switch, the re-registration).
            const ShapedRect A = SceneRect(0, glm::vec2(80.0f, 70.0f), 520.0f, 300.0f);
            const ShapedRect B = SceneRect(9, glm::vec2(400.0f, 210.0f), 560.0f, 340.0f);
            ShapedRect offA = A;
            offA.enable = false;
            ShapedRect offB = B;
            offB.enable = false;
            struct Step
            {
                const char *name;
                std::vector<ShapedRect> rects;
                bool ready;
                bool combines; ///< Two or more rects draw: the first frame draws combine passes.
            };
            const Step STEPS[] = {
                {"one rect", {A}, true, false},
                {"two rects", {A, B}, true, true},
                {"back to one rect", {A}, true, false},
                {"rect 0 off, rect 1 on", {offA, B}, true, false},
                {"two rects again", {A, B}, true, true},
                {"both off", {offA, offB}, false, false},
                {"empty group", {}, false, false},
                {"one rect at index 1", {offA, B}, true, false},
                {"two rects once more", {A, B}, true, true},
            };
            EdgeLightingEffect effect;
            CreateEffect(effect);
            const std::shared_ptr<SharedBufferProbe> reader = std::make_shared<SharedBufferProbe>();
            effect.AddRenderer(reader);
            std::printf("\nswitching the rects that draw (buffer against a fresh effect's, differing texels):\n");
            int switchFailures = 0;
            for (const Step &step : STEPS)
            {
                const Config config = GroupConfig(step.rects, 0.5f);
                int first = 0;
                int second = 0;
                ChangeAndHold(effect, config, first, second);
                const Seen seen = reader->Last();
                bool bad = false;
                std::string what;
                if (seen.ready != step.ready)
                {
                    bad = true;
                    what += step.ready ? " NOT READY" : " STILL READY";
                }
                if (second != 0)
                {
                    bad = true;
                    what += " (a held frame drew a combine)";
                }
                if (step.combines && first < 2)
                {
                    bad = true;
                    what += " (the change drew no combine)";
                }
                if (!step.combines && first != 0)
                {
                    bad = true;
                    what += " (a combine with fewer than two rects)";
                }
                long differ = 0;
                if (step.ready && seen.ready)
                {
                    EdgeLightingEffect fresh;
                    CreateEffect(fresh);
                    const std::shared_ptr<SharedBufferProbe> freshReader = std::make_shared<SharedBufferProbe>();
                    fresh.AddRenderer(freshReader);
                    int f1 = 0;
                    int f2 = 0;
                    // With exactly one rect drawing, the reference is that rect
                    // ALONE at index 0 in a fresh effect: the shared buffer
                    // must be what a single-rect layer has always had.
                    std::vector<ShapedRect> drawing;
                    for (const ShapedRect &r : step.rects)
                    {
                        if (r.enable)
                        {
                            drawing.push_back(r);
                        }
                    }
                    ChangeAndHold(fresh, drawing.size() == 1 ? GroupConfig(drawing, 0.5f) : config, f1, f2);
                    differ = CountDifferingTexels(seen, freshReader->Last());
                    if (differ != 0)
                    {
                        bad = true;
                        what += " (texels differ)";
                    }
                }
                std::printf("  %-24s ready %-3s combine draws %d then %d, differing texels %ld%s%s\n", step.name,
                            seen.ready ? "yes" : "no", first, second, differ, bad ? "  FAIL" : "", what.c_str());
                switchFailures += bad;
            }
            failures += switchFailures;

            // 3. Two rects, the second slid across the viewport and off both
            // ends (steps of 100 px, x from -420 to 880, y moving too): with
            // several rects each instance's own buffer is a window of the
            // viewport grid, so every step moves its origin and, past an edge,
            // its size - the buffer is re-laid out, reallocated, and its clear
            // has to forget the old window. Each step is compared with a fresh
            // effect (no history), and must draw the combine on the change and
            // not on the held frame that follows it.
            std::printf("\nmoving rect 1 across the viewport and off both ends (buffer against a fresh effect's):\n");
            int moveFailures = 0;
            int moveSteps = 0;
            for (int step = 0; step < 14; ++step)
            {
                // Large enough that its glow quad has an interior hole: a stale texel of the
                // window's old place lands in it and nothing redraws it.
                ShapedRect moving = B;
                moving.shape.geometry.width = 900.0f;
                moving.shape.geometry.height = 480.0f;
                moving.glowRadius = 4.0f; // a thin ring round a big hole
                moving.shape.geometry.position = glm::vec2(-420.0f + 100.0f * float(step), 60.0f + 15.0f * float(step));
                const Config config = GroupConfig({A, moving}, 0.5f);
                int first = 0;
                int second = 0;
                ChangeAndHold(effect, config, first, second);
                const Seen seen = reader->Last();
                EdgeLightingEffect fresh;
                CreateEffect(fresh);
                const std::shared_ptr<SharedBufferProbe> freshReader = std::make_shared<SharedBufferProbe>();
                fresh.AddRenderer(freshReader);
                int f1 = 0;
                int f2 = 0;
                ChangeAndHold(fresh, config, f1, f2);
                const long differ = seen.ready ? CountDifferingTexels(seen, freshReader->Last()) : -1;
                const bool bad = !seen.ready || differ != 0 || second != 0 || first < 2;
                std::printf("  x %5.0f   ready %-3s combine draws %d then %d, differing texels %ld%s\n",
                            moving.shape.geometry.position.x, seen.ready ? "yes" : "no", first, second, differ,
                            bad ? "  FAIL" : "");
                moveFailures += bad;
                ++moveSteps;
            }
            std::printf("%d moves, %d failed\n", moveSteps, moveFailures);
            failures += moveFailures;

            // 4. A rect removed and added back, moved, with NO frame between
            // the two changes: the instance behind it is destroyed and a new
            // one made, whose buffer can land at the freed one's address and
            // carry the same version after its first draw. A combine keyed on
            // the buffer's address and version took the two for one and
            // skipped, so the shared buffer kept the old rect's place for as
            // long as nothing moved. Each case is held a frame at the first
            // config (nothing pending), then compared with a fresh effect.
            const ShapedRect C = SceneRect(0, glm::vec2(60.0f, 470.0f), 360.0f, 180.0f);
            ShapedRect movedC = C;
            movedC.shape.geometry.position = glm::vec2(840.0f, 470.0f);
            ShapedRect movedB = B;
            movedB.shape.geometry.position = glm::vec2(80.0f, 400.0f);
            struct Readd
            {
                const char *name;
                std::vector<ShapedRect> before;
                std::vector<ShapedRect> between;
                std::vector<ShapedRect> after;
            };
            const Readd READDS[] = {
                {"3 -> 2 -> 3, rect 2 moved", {A, B, C}, {A, B}, {A, B, movedC}},
                {"2 -> 1 -> 2, rect 1 moved", {A, B}, {A}, {A, movedB}},
                {"3 -> 1 -> 3, rects 1, 2 moved", {A, B, C}, {A}, {A, movedB, movedC}},
            };
            std::printf("\na rect removed and added back with no frame between (buffer against a fresh effect's):\n");
            int readdFailures = 0;
            for (const Readd &r : READDS)
            {
                EdgeLightingEffect readd;
                CreateEffect(readd);
                const std::shared_ptr<SharedBufferProbe> readdReader = std::make_shared<SharedBufferProbe>();
                readd.AddRenderer(readdReader);
                int first = 0;
                int second = 0;
                ChangeAndHold(readd, GroupConfig(r.before, 0.5f), first, second);
                readd.SetConfig(GroupConfig(r.between, 0.5f));
                readd.Update(0.0f);
                ChangeAndHold(readd, GroupConfig(r.after, 0.5f), first, second);
                const Seen seen = readdReader->Last();
                EdgeLightingEffect fresh;
                CreateEffect(fresh);
                const std::shared_ptr<SharedBufferProbe> freshReader = std::make_shared<SharedBufferProbe>();
                fresh.AddRenderer(freshReader);
                int f1 = 0;
                int f2 = 0;
                ChangeAndHold(fresh, GroupConfig(r.after, 0.5f), f1, f2);
                const long differ = seen.ready ? CountDifferingTexels(seen, freshReader->Last()) : -1;
                const bool bad = !seen.ready || differ != 0 || second != 0 || first < 2;
                std::printf("  %-30s ready %-3s combine draws %d then %d, differing texels %ld%s\n", r.name,
                            seen.ready ? "yes" : "no", first, second, differ, bad ? "  FAIL" : "");
                readdFailures += bad;
            }
            failures += readdFailures;

            // 5. Past four drawing rects the shared buffer is another buffer
            // (the four's sum with the rest over it). Steps across that line,
            // each against a fresh effect, on one effect's history.
            std::vector<ShapedRect> many;
            for (int i = 0; i < std::min(16, int(MAX_NEON_RECTS)); ++i)
            {
                many.push_back(SceneRect(i % 2 == 0 ? 0 : 9,
                                         glm::vec2(40.0f + 190.0f * float(i % 5), 40.0f + 150.0f * float(i % 4)),
                                         300.0f + 8.0f * float(i), 190.0f));
            }
            auto firstOf = [&many](int n)
            {
                return std::vector<ShapedRect>(many.begin(), many.begin() + std::min(n, int(many.size())));
            };
            std::vector<ShapedRect> backOff = firstOf(5);
            backOff[0].enable = false;
            std::vector<ShapedRect> movedLast = firstOf(8);
            movedLast.back().shape.geometry.position += glm::vec2(130.0f, 45.0f);
            std::vector<ShapedRect> movedFirst = movedLast;
            movedFirst.front().shape.geometry.position += glm::vec2(70.0f, 25.0f);
            struct Past
            {
                const char *name;
                std::vector<ShapedRect> rects;
            };
            const Past PASTS[] = {
                {"4 rects", firstOf(4)},           {"5 rects", firstOf(5)},
                {"back to 4", firstOf(4)},         {"8 rects", firstOf(8)},
                {"rect 7 moved", movedLast},      {"rect 0 moved too", movedFirst},
                {"rect 0 of 5 off", backOff},     {"16 rects", firstOf(16)},
                {"2 rects", firstOf(2)},           {"5 rects again", firstOf(5)},
                {"1 rect", firstOf(1)},            {"16 rects again", firstOf(16)},
            };
            std::printf("\nacross four drawing rects (buffer against a fresh effect's, differing texels):\n");
            int pastFailures = 0;
            EdgeLightingEffect pastEffect;
            CreateEffect(pastEffect);
            const std::shared_ptr<SharedBufferProbe> pastReader = std::make_shared<SharedBufferProbe>();
            pastEffect.AddRenderer(pastReader);
            for (const Past &step : PASTS)
            {
                const Config config = GroupConfig(step.rects, 0.5f);
                int first = 0;
                int second = 0;
                ChangeAndHold(pastEffect, config, first, second);
                const Seen seen = pastReader->Last();
                EdgeLightingEffect fresh;
                CreateEffect(fresh);
                const std::shared_ptr<SharedBufferProbe> freshReader = std::make_shared<SharedBufferProbe>();
                fresh.AddRenderer(freshReader);
                int f1 = 0;
                int f2 = 0;
                ChangeAndHold(fresh, config, f1, f2);
                const long differ = seen.ready ? CountDifferingTexels(seen, freshReader->Last()) : -1;
                const bool bad = !seen.ready || differ != 0 || second != 0;
                std::printf("  %-18s ready %-3s combine draws %2d then %d, differing texels %ld%s\n", step.name,
                            seen.ready ? "yes" : "no", first, second, differ, bad ? "  FAIL" : "");
                pastFailures += bad;
            }
            failures += pastFailures;
            NeonTools::PassRecorder::Release();
            return failures;
        }
    }

    /// `neon-scale-check shared-buffer [--images DIR]`: the neon's shared
    /// buffer (SharedBufferId::NEON), read the way an internal renderer reads
    /// it - by a probe renderer registered after the neon and one moved
    /// before it, each taking the buffer in its Render. For every scene at
    /// every scale, still and with the hue rotating (so the field's composite
    /// fills the buffer), it renders the steady frame and fails if:
    ///   - the probe is handed no ready buffer, or one that is not the whole
    ///     frame's viewport at the scale;
    ///   - the probe before the neon sees another image (ready, version) than
    ///     the one after it - the effect runs every layer's offscreen phase
    ///     before any composites;
    ///   - a still frame drawn with nothing changed moves the version;
    ///   - on a scene with no cut, cutoff or fill, the buffer blitted back the
    ///     way the neon's blit reads it carries under SHARED_MIN_LINE_ENERGY
    ///     of the frame's light on the line - what a buffer without the
    ///     filament does;
    ///   - the hue variant never reaches the field's composite, or the buffer
    ///     is ready while the neon is off or not ready once it is on again;
    ///   - after a rect that moves and shrinks at one scale - the buffer kept,
    ///     so only the windowed clear keeps the old glow out of it - the buffer
    ///     differs by a single texel from the moved rect's on a fresh effect.
    /// It does not compare frames: that sharing the buffer moves no pixel is
    /// `generate` and `diff --max 0` against a build from before.
    /// With --images, writes each buffer over black, top row first, as
    /// DIR/<scene>_<variant>_<scale>.png. Returns the process exit code.
    int SharedBufferCheck(int argc, char **argv)
    {
        std::string imagesDir;
        for (int i = 2; i < argc; ++i)
        {
            if (std::strcmp(argv[i], "--images") == 0 && i + 1 < argc)
            {
                imagesDir = argv[++i];
            }
        }

        const GLSession gl;
        // One effect, reused across every scene as `check` reuses its one,
        // with a probe after the neon and one moved before it.
        EdgeLightingEffect effect;
        CreateEffect(effect);
        const std::shared_ptr<SharedBufferProbe> probe = std::make_shared<SharedBufferProbe>();
        effect.AddRenderer(probe);
        const std::shared_ptr<SharedBufferProbe> early = std::make_shared<SharedBufferProbe>();
        effect.AddRenderer(early);
        {
            std::vector<std::shared_ptr<BaseRenderer>> order = effect.GetRenderers();
            std::rotate(order.begin(), order.end() - 1, order.end()); // the last one first
            effect.SetRendererOrder(order);
        }
        // Frames whose reader before the neon saw another image than the one
        // after it: the two-phase frame says there are none.
        int orderMisses = 0;

        std::printf("%s\n", RendererName().c_str());
        std::printf("%-14s %-6s", "scene", "frame");
        for (int s = 0; s < SCALE_COUNT; ++s)
        {
            std::printf(" %8s", SCALE_TAGS[s]);
        }
        std::printf("\n(each: the buffer's light on the line against the frame's, '-' where a cut, cutoff or fill "
                    "is set; f = the field's composite filled it)\n");

        int failures = 0;
        // Cells whose buffer the field's composite filled (pass 1c): the hue
        // variant exists to cover them, so it has to reach some.
        int fieldCells = 0;
        for (const Variant &variant : VARIANTS)
        {
            for (const Scene &scene : SCENES)
            {
                std::printf("%-14s %-6s", scene.id, variant.id);
                for (int s = 0; s < SCALE_COUNT; ++s)
                {
                    Config config = BaseConfig();
                    scene.apply(config);
                    config.neon.resolutionScale = SCALES[s];
                    config.neon.rects[0].hueRotationRate = variant.hueRotationRate;

                    // The steady frame. Under the hue the clock moves across the
                    // config change, as a host's frame loop moves it: with the
                    // clock held the frame after the change reuses its pass 1b
                    // and the field never settles. Render then draws two more
                    // frames at the held time - the field baked, then
                    // composited - the second of them the one measured.
                    if (variant.hueRotationRate != 0.0f)
                    {
                        effect.SetConfig(config);
                        effect.Update(1.0f / 60.0f);
                        RenderOnce(effect, FRAME_WIDTH, FRAME_HEIGHT);
                        effect.Update(1.0f / 60.0f);
                    }
                    const RGB frame = Render(effect, config);

                    const Seen seen = probe->Last();
                    orderMisses += early->Last().ready != seen.ready || early->Last().version != seen.version;
                    if (!seen.ready || !DescribesFrame(seen, config))
                    {
                        std::printf(" %8s", "nobuf!");
                        ++failures;
                        continue;
                    }
                    const std::vector<float> texels = ReadBuffer(seen);

                    // A frame that changes nothing, at the held time. A still
                    // config reuses the offscreen buffers, so its version must
                    // hold. Under the hue it holds where pass 1b shaded and
                    // moves where the field's composite filled the buffer,
                    // which is redrawn every frame by design (I56) - so the
                    // version also says which path ran.
                    RenderOnce(effect, FRAME_WIDTH, FRAME_HEIGHT);
                    const bool moved = probe->Last().version != seen.version;
                    bool bad = false;
                    char held = ' ';
                    if (variant.hueRotationRate == 0.0f && moved)
                    {
                        held = 'v';
                        bad = true;
                    }
                    else if (variant.hueRotationRate != 0.0f && moved)
                    {
                        held = 'f';
                        ++fieldCells;
                    }

                    if (IsUnmasked(config))
                    {
                        const double line = LineEnergyRatio(BlitBack(seen, texels), frame, config);
                        bad = bad || line < SHARED_MIN_LINE_ENERGY;
                        std::printf(" %c l%5.3f%s", held, line, bad ? "!" : " ");
                    }
                    else
                    {
                        std::printf(" %c %6s%s", held, "-", bad ? "!" : " ");
                    }
                    failures += bad;

                    if (!imagesDir.empty())
                    {
                        const std::string path = imagesDir + "/" + scene.id + "_" + variant.id + "_" +
                                                 SCALE_TAGS[s] + ".png";
                        if (!WritePNG(path, BufferImage(seen, texels), seen.texels.x, seen.texels.y))
                        {
                            std::fprintf(stderr, "neon-scale-check: cannot write %s\n", path.c_str());
                            return 2;
                        }
                    }
                }
                std::printf("\n");
            }
        }
        std::printf("field composite (f) in %d of the hue variant's cells\n", fieldCells);
        failures += fieldCells == 0;
        std::printf("reader before the neon saw another image than the reader after it: %d frame(s)\n", orderMisses);
        failures += orderMisses != 0;

        // With the neon off there is no glow to share: the buffer has to be
        // not ready on that frame - it is released with the layer - and
        // published again once the neon draws.
        Config off = BaseConfig();
        off.neon.enable = false;
        Render(effect, off);
        const bool withdrawn = !probe->Last().ready;
        Render(effect, BaseConfig());
        const bool republished = probe->Last().ready;
        std::printf("neon disabled: buffer %s; enabled again: %s\n", withdrawn ? "not ready" : "STILL READY",
                    republished ? "ready" : "NOT READY");
        failures += !withdrawn || !republished;

        // The windowed clear (SharedBuffer::BeginWrite) across a rect that
        // moves and shrinks at one scale and viewport, so the buffer is NOT
        // reallocated and only the clear of the last write's window keeps the
        // old glow out of it. The scenes above never reach that case - every
        // cell changes the scale, which reallocates the buffer and clears it
        // whole - and no frame shows a stale texel, since the blit reads only
        // where this write drew: only a reader sees one. Measured against the
        // moved rect drawn on a fresh effect, texel for texel. Still frames
        // only: the hue's would compare two effects' clocks.
        //
        // On an effect of its own, not `effect`: that one ran the hue variant
        // and then went back to rate 0, and the hue's phase is the rate
        // INTEGRATED over the clock (PhaseAccumulator), so its hue stays where
        // the rotation stopped while a fresh effect's sits at phase 0 - every
        // lit texel differs for a reason that is not the clear. Two effects
        // whose rate never moved hold the same phase.
        std::printf("moving rect, texels that differ from a fresh effect:");
        EdgeLightingEffect movingEffect;
        CreateEffect(movingEffect);
        const std::shared_ptr<SharedBufferProbe> movingProbe = std::make_shared<SharedBufferProbe>();
        movingEffect.AddRenderer(movingProbe);
        int movingMisses = 0;
        for (int s = 0; s < SCALE_COUNT; ++s)
        {
            Config from = BaseConfig();
            from.neon.resolutionScale = SCALES[s];
            const Config to = MovedRect(from);
            Render(movingEffect, from);
            Render(movingEffect, to);
            const Seen moved = movingProbe->Last();

            EdgeLightingEffect fresh;
            CreateEffect(fresh);
            const std::shared_ptr<SharedBufferProbe> freshProbe = std::make_shared<SharedBufferProbe>();
            fresh.AddRenderer(freshProbe);
            Render(fresh, to);
            const long differ = CountDifferingTexels(moved, freshProbe->Last());
            std::printf(" %s %ld%s", SCALE_TAGS[s], differ, differ != 0 ? "!" : "");
            movingMisses += differ != 0;
        }
        std::printf("\n");
        failures += movingMisses;

        failures += MultiRectChecks(probe, imagesDir);

        if (failures)
        {
            std::printf("FAIL: %d value(s) out of bounds (marked !; v = a held still frame moved the version). "
                        "See tools/neon-scale-check/README.md.\n",
                        failures);
            return 1;
        }
        std::printf("PASS\n");
        return 0;
    }
}
