#include "probe-id.h"
#include "instances.h"

#include "config-shapes.h"
#include "harness.h"
#include "scenes.h"

#include "core/shared-buffer-registry.h"
#include "core/shared-buffer.h"
#include "renderer/base-renderer.h"
#include "renderer/neon-renderer.h"
#include "util/capture-util.h"

#include "pass-recorder.h"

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
            /// Every rect slides across the viewport (alternating directions, the odd ones
            /// also up and down), partly off screen at both ends, so the instances'
            /// regions move, resize against the viewport's edge and reallocate while
            /// the frames are compared (step 4 of the multi-rect plan).
            MOVE,
        } Motion;

        const char *MotionName(Motion m)
        {
            return m == Motion::STILL ? "still"
                                      : (m == Motion::HUE ? "hue" : (m == Motion::INTENSITY ? "intensity" : "move"));
        }

        /// One rect of a case: its geometry and per-rect config (kept apart so
        /// the cases read as before; Group() folds them into a NeonRectConfig)
        /// and the layer scale it was built with (the group takes rects[0]'s).
        typedef struct RectSpec
        {
            RectGeometry geometry;
            GlowSide glowSide = GlowSide::BOTH;     ///< The shape's one-sided cut
            float glowSideSoftness = 0.0f;
            NeonRectConfig neon;
            float scale = 0.5f;
        } RectSpec;

        NeonRectConfig AsRect(const RectSpec &spec)
        {
            return spec.neon;
        }

        /// The shape a spec's rect is drawn on: its own, so rect i sits on shape i.
        Shape AsShape(const RectSpec &spec)
        {
            return ToolShapes::MakeShape(spec.geometry, spec.glowSide, spec.glowSideSoftness);
        }

        /// One case's rects, back to front, as the frame's own config: one
        /// group, the layer's scale being rects[0]'s.
        Config MultiConfig(const std::vector<RectSpec> &rects)
        {
            Config c = BaseConfig();
            c.neon.resolutionScale = rects[0].scale;
            ToolShapes::ClearRects(c);
            for (const RectSpec &spec : rects)
            {
                ToolShapes::AddRectOnShape(c, AsRect(spec), AsShape(spec));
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
            c.neon.rects[0].shapeId = c.shapes[0].id;
            c.shapes[0] = AsShape(rects[k]);
            c.shapes[0].id = c.neon.rects[0].shapeId;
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
                else if (motion == Motion::MOVE)
                {
                    const float dir = i % 2 == 0 ? 1.0f : -1.0f;
                    rects[i].geometry.position +=
                        glm::vec2(dir * 110.0f * float(frame - 6), float(i % 2) * 30.0f * float(frame - 8));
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
                RectGeometry &g = c.shapes[0].geometry;
                g.width = 420.0f + 70.0f * float((i + variant) % 4);
                g.height = 240.0f + 50.0f * float((i * 2 + variant) % 3);
                g.position = glm::vec2(80.0f + 190.0f * float(i), 60.0f + 120.0f * float((i + variant) % 3));
                g.cornerRadius = (i + variant) % 4 == 0 ? 0.0f : 18.0f + 9.0f * float(i);
                NeonRectConfig &n = c.neon.rects[0];
                // One-sided glow, cutoffs and arcs on the second and third.
                if (i == 1 && variant % 2 == 0)
                {
                    c.shapes[0].glowSide = GlowSide::OUTSIDE;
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
                spec.geometry = c.shapes[0].geometry;
                spec.glowSide = c.shapes[0].glowSide;
                spec.glowSideSoftness = c.shapes[0].glowSideSoftness;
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
        /// @p effects drawn in turn onto one cleared target, read back. With
        /// @p draws, every neon pass they ran is recorded into it (PassRecorder;
        /// begun here, after the capture's framebuffer is bound, so the
        /// recorder takes it as the caller's).
        RGBA RenderInTurn(const std::vector<EdgeLightingEffect *> &effects, int width, int height,
                          std::vector<NeonTools::DrawRecord> *draws = nullptr)
        {
            OffscreenCapture capture;
            capture.Begin(width, height);
            glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            if (draws)
            {
                NeonTools::PassRecorder::Begin();
            }
            for (EdgeLightingEffect *effect : effects)
            {
                effect->Render(width, height);
            }
            if (draws)
            {
                NeonTools::PassRecorder::End();
                *draws = NeonTools::PassRecorder::GetDraws();
            }
            CaptureUtil::Image image;
            capture.Read(image);
            capture.End();
            return image.pixels;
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
        void MemoryCase(int count, int width, int height, float scale, Motion motion)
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
            {
                // The rects are laid out for the 1280 x 720 frame; scale them with the viewport.
                std::vector<RectSpec> base = BuildRects(count, 0, scale);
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
            }
            capture.End();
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

        /// The neon's shared buffer as a reader's Render is handed it, read back as
        /// floats (RGBA, bottom row first). Draws nothing; one per effect.
        class BufferTap : public BaseRenderer
        {
        public:
            bool Initialize() override { return true; }
            void Update(const FrameContext &) override {}
            void OnConfigChanged(const Config &) override {}
            /// Registered so the effect accepts this probe; one id per probe.
            const RendererId mId = ToolsCommon::NewProbeId();
            RendererId GetRendererId() const override { return mId; }
            void Render(const FrameContext &ctx) override
            {
                const auto buffer = /* a shared_ptr to the reader's view (a SharedBuffer before E2) */ GetSharedBufferRegistry()->Find(SharedBufferId::NEON);
                ready = buffer && buffer->IsReady();
                texels = ready ? buffer->GetTexels() : glm::ivec2(0);
                data.clear();
                if (!ready)
                {
                    return;
                }
                data.assign(size_t(texels.x) * size_t(texels.y) * 4, 0.0f);
                                GLuint fbo = 0;
                glGenFramebuffers(1, &fbo);
                glBindFramebuffer(GL_FRAMEBUFFER, fbo);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, buffer->GetTextureId(), 0);
                if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE)
                {
                    glPixelStorei(GL_PACK_ALIGNMENT, 1);
                    glReadPixels(0, 0, texels.x, texels.y, GL_RGBA, GL_FLOAT, data.data());
                }
                glBindFramebuffer(GL_FRAMEBUFFER, ctx.targetFbo);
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
        } RectBuffer;

        /// Keep, per rect of @p rects, the buffer of the last pass 1b / 1c in
        /// @p draws that drew it. The rect is told apart by its uRectSize,
        /// which pass 1b takes scaled and which differs between a case's rects
        /// by tens of px; a draw that matches none sets @p unmatched. A
        /// disabled rect's entry is dropped: it draws nothing to compare.
        void TrackRectBuffers(const std::vector<NeonTools::DrawRecord> &draws, const std::vector<RectSpec> &rects,
                              float scale, int frame, std::vector<RectBuffer> &buffers, bool &unmatched)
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

        /// Texels of @p multi (a window of the grid at its origin, or the whole
        /// grid) that differ from @p single (the whole grid) at the same grid
        /// position, plus @p single's lit texels outside the window. Bitwise:
        /// both are reads of the same format, so equal means equal.
        /// @p worst is the largest difference, and @p steps the largest in
        /// steps of the format (see FormatStep), rounded up.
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
                    const glm::vec4 got = inside ? m.At(mx, my) : glm::vec4(0.0f);
                    if (got != expected)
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
        bool memory = false;
        bool timeOnly = false;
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
        }

        const GLSession gl;
        std::printf("%s\n", RendererName().c_str());
        NeonTools::PassRecorder::Install();
        NeonTools::PassRecorder::SetReadbackKinds({NeonTools::PassKind::P1B, NeonTools::PassKind::P1C});

        if (timeOnly)
        {
            TimeTable();
            NeonTools::PassRecorder::Release();
            return 0;
        }

        if (memory)
        {
            // Texture memory of 1-4 rects at 1080p and 4K, scale 0.5, still and under a
            // rotating hue (which allocates the glow's field), and nothing else.
            for (int size = 0; size < 2; ++size)
            {
                for (Motion motion : {Motion::STILL, Motion::HUE})
                {
                    for (int count = 1; count <= 4; ++count)
                    {
                        MemoryCase(count, size == 0 ? 1920 : 3840, size == 0 ? 1080 : 2160, 0.5f, motion);
                    }
                }
            }
            NeonTools::PassRecorder::Release();
            return 0;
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
        long regionFrames = 0;
        long regionFramesAtOne = 0;
        long regionPixelsAtOne = 0;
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
                            long differing = 0;
                            const int diff = Differences(a, b, differing);

                            // Two or more rects drawing: every instance keeps a
                            // window of the grid, and the blit may round one
                            // level differently (see RectBuffer). Exact otherwise.
                            int enabled = 0;
                            for (const RectSpec &r : rects)
                            {
                                enabled += r.neon.enable ? 1 : 0;
                            }
                            const bool regionFrame = enabled >= 2;
                            const int allowed = regionFrame ? 1 : 0;
                            if (regionFrame)
                            {
                                ++regionFrames;
                                if (diff == 1)
                                {
                                    ++regionFramesAtOne;
                                    regionPixelsAtOne += differing;
                                }
                            }

                            // Each rect's own reduced buffer, exactly.
                            bool unmatched = false;
                            TrackRectBuffers(multiDraws, rects, scale, f, multiBuffers, unmatched);
                            TrackRectBuffers(singleDraws, rects, scale, f, singleBuffers, unmatched);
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
                            if (diff > allowed)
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
        std::printf("rect buffers: %ld compared texel for texel with the single-rect effects', %ld within %d steps "
                    "of their format (allowed), %ld beyond\n",
                    rectBuffersChecked, rectBuffersWithinSteps, RECT_BUFFER_STEPS, badRectBuffers);
        std::printf("frames with two or more rects drawing (1 level allowed): %ld, %ld at 1 level (%ld px)\n",
                    regionFrames, regionFramesAtOne, regionPixelsAtOne);
        if (dither)
        {
            DitherProbe();
        }
        if (timed)
        {
            TimeTable();
        }
        NeonTools::PassRecorder::Release();
        if (failedCases)
        {
            std::printf("FAIL: %d case(s) differ from the rects drawn separately.\n", failedCases);
            return 1;
        }
        std::printf("PASS\n");
        return 0;
    }
}
