#include "probe-id.h"
#include "host.h"

#include "buffer-probe.h"
#include "harness.h"
#include "scenes.h"

#include "core/edge-lighting.h"
#include "gl/framebuffer.h"
#include "gl/gl-header.h"
#include "renderer/base-renderer.h"
#include "renderer/frame-context.h"
#include "renderer/neon-instance.h"
#include "renderer/neon-renderer.h"
#include "util/capture-util.h"

#include <algorithm>
#include <cstdint>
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
        const float STEP = 1.0f / 60.0f;

        /// The host target: the effect's frame plus room on every side for an
        /// origin of either kind and a ring of untouched pixels round it.
        const int HOST_W = FRAME_WIDTH + 300;
        const int HOST_H = FRAME_HEIGHT + 200;

        const glm::ivec2 ORIGIN_ALIGNED(128, 64);
        const glm::ivec2 ORIGIN_ODD(173, 91);

        /// The box, in the frame's own coordinates, a host scissor clips the
        /// effect to in the scissored mode: well inside the frame, off every
        /// edge the neon draws on.
        const glm::ivec4 SCISSOR_IN_FRAME(100, 80, 700, 400);

        /// The clear colour behind the effect: the reference is cleared to it
        /// and so is the host's region of the prefill, so what the layers
        /// composite over is the same in both. Exact in 8 bits.
        const unsigned char CLEAR_BYTES[4] = {5, 5, 8, 255};

        /// The effect's frame at the host target's pixel (x, y), y up, for the
        /// prefill outside it: a hash of the position, so a pixel the effect
        /// touches by mistake is told from the pixel it should have left.
        void PatternPixel(int x, int y, unsigned char out[4])
        {
            uint32_t h = static_cast<uint32_t>(x) * 73856093u ^ static_cast<uint32_t>(y) * 19349663u;
            h ^= h >> 13;
            h *= 0x5bd1e995u;
            h ^= h >> 15;
            out[0] = static_cast<unsigned char>(h & 0xff);
            out[1] = static_cast<unsigned char>((h >> 8) & 0xff);
            out[2] = static_cast<unsigned char>((h >> 16) & 0xff);
            out[3] = 255;
        }

        /// One layer set and its settings.
        typedef struct HostCase
        {
            const char *name;
            std::vector<RendererLayer> layers;
            Config config;
            int frames;         ///< Frames per mode; more than one where something moves with the clock.
            bool sharedBuffer;  ///< Compare the neon's shared buffer, host against reference.
            /// Levels the region may differ by at an ODD origin (0 = exact). The
            /// layers that draw through an interpolated uv (the scaled blits, the
            /// spotlight's lamp-local strip coordinates) interpolate in window
            /// coordinates, where the fragment's rounding depends on the origin's
            /// parity: the neon's vPos has the same property (see the
            /// REGION_ORIGIN_SNAP note in CLAUDE.md), and no origin the host
            /// chooses can be snapped here. An ALIGNED origin is always exact,
            /// which is where a missing origin subtraction shows.
            int oddTolerance = 0;
            /// NeonBypass bits set on the neon of BOTH effects, so the two draw
            /// the same passes: RING_FIELD keeps the plain edge ring pass
            /// drawing, which every settled case otherwise replaces with the ring
            /// field's composite.
            uint32_t bypass = 0;
        } HostCase;

        /// How the host places the effect for one run of frames.
        typedef struct HostMode
        {
            const char *name;
            glm::ivec2 originA;
            glm::ivec2 originB; ///< Alternates with originA frame by frame; equal to it when the origin holds.
            bool scissor;
        } HostMode;

        const HostMode MODES[] = {
            {"aligned", ORIGIN_ALIGNED, ORIGIN_ALIGNED, false},
            {"odd", ORIGIN_ODD, ORIGIN_ODD, false},
            {"moving", ORIGIN_ALIGNED, ORIGIN_ODD, false},
            {"scissored", ORIGIN_ODD, ORIGIN_ODD, true},
        };

        /// Checks, on every phase of every frame, that the context is what the
        /// host passed and that the GL state it names holds when the renderer
        /// is called. Draws nothing.
        class ContextProbe : public BaseRenderer
        {
        public:
            explicit ContextProbe(const EdgeLightingEffect *effect) : mEffect(effect) {}

            /// What the next frame's phases must be handed.
            void Expect(uint32_t fbo, const glm::ivec2 &origin, const glm::ivec2 &size, float dt)
            {
                mFbo = fbo;
                mOrigin = origin;
                mSize = size;
                mDt = dt;
            }

            bool Initialize() override { return true; }
            void OnConfigChanged(const Config &) override {}
            /// Registered so the effect accepts this probe; one id per probe.
            const RendererId mId = ToolsCommon::NewProbeId();
            RendererId GetRendererId() const override { return mId; }

            void Update(const FrameContext &ctx) override
            {
                // No target at update time: the effect has not been told one.
                if (ctx.targetFbo != 0 || ctx.viewportOrigin != glm::ivec2(0) || ctx.viewportSize != glm::ivec2(0))
                {
                    Fail("Update was handed a target");
                }
                if (ctx.wallDeltaTime != mDt)
                {
                    Fail("Update's wallDeltaTime is not the step");
                }
                if (ctx.clockTime != mEffect->GetClock().GetTime())
                {
                    Fail("Update's clockTime is not the clock's");
                }
            }

            void RenderOffscreen(const FrameContext &ctx) override { Check(ctx, "RenderOffscreen"); }
            void Render(const FrameContext &ctx) override { Check(ctx, "Render"); }

            void ResetFailures()
            {
                mFailures = 0;
                mFirst.clear();
            }
            int GetFailures() const { return mFailures; }
            const std::string &GetFirst() const { return mFirst; }

        private:
            void Check(const FrameContext &ctx, const char *phase)
            {
                if (ctx.targetFbo != mFbo || ctx.viewportOrigin != mOrigin || ctx.viewportSize != mSize)
                {
                    Fail(std::string(phase) + " was not handed the host's target");
                }
                if (ctx.wallDeltaTime != mDt)
                {
                    Fail(std::string(phase) + "'s wallDeltaTime is not the step");
                }
                if (ctx.clockTime != mEffect->GetClock().GetTime())
                {
                    Fail(std::string(phase) + "'s clockTime is not the clock's");
                }
                // The state the context names holds on entry: the layers
                // before this one restored from the context, not from a query.
                if (Framebuffer::GetBoundId() != ctx.targetFbo)
                {
                    Fail(std::string(phase) + ": the target is not bound on entry");
                }
                GLint vp[4];
                glGetIntegerv(GL_VIEWPORT, vp);
                if (vp[0] != ctx.viewportOrigin.x || vp[1] != ctx.viewportOrigin.y || vp[2] != ctx.viewportSize.x ||
                    vp[3] != ctx.viewportSize.y)
                {
                    Fail(std::string(phase) + ": the viewport is not the context's on entry");
                }
            }

            void Fail(const std::string &what)
            {
                if (mFailures++ == 0)
                {
                    mFirst = what;
                }
            }

            const EdgeLightingEffect *mEffect;
            uint32_t mFbo = 0;
            glm::ivec2 mOrigin{0};
            glm::ivec2 mSize{0};
            float mDt = 0.0f;
            int mFailures = 0;
            std::string mFirst;
        };

        /// The host's target, its prefill upload and the readback.
        class HostTarget
        {
        public:
            HostTarget() : mFramebuffer("Host.Target")
            {
                mFramebuffer.Resize(HOST_W, HOST_H);
                glGenTextures(1, &mPrefillTexture);
                glBindTexture(GL_TEXTURE_2D, mPrefillTexture);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, HOST_W, HOST_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                glGenFramebuffers(1, &mPrefillFbo);
                glBindFramebuffer(GL_FRAMEBUFFER, mPrefillFbo);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mPrefillTexture, 0);
            }

            ~HostTarget()
            {
                glDeleteFramebuffers(1, &mPrefillFbo);
                glDeleteTextures(1, &mPrefillTexture);
            }

            HostTarget(const HostTarget &) = delete;
            HostTarget &operator=(const HostTarget &) = delete;

            uint32_t GetId() const { return mFramebuffer.GetId(); }

            /// The prefill for a frame placed at @p origin: the pattern
            /// everywhere but the frame's rectangle, which holds the clear
            /// colour. Bottom row first, as GL stores it.
            static std::vector<unsigned char> MakePrefill(const glm::ivec2 &origin)
            {
                std::vector<unsigned char> data(size_t(HOST_W) * HOST_H * 4);
                for (int y = 0; y < HOST_H; ++y)
                {
                    for (int x = 0; x < HOST_W; ++x)
                    {
                        unsigned char *p = &data[(size_t(y) * HOST_W + x) * 4];
                        const bool inside = x >= origin.x && x < origin.x + FRAME_WIDTH && y >= origin.y &&
                                            y < origin.y + FRAME_HEIGHT;
                        if (inside)
                        {
                            std::memcpy(p, CLEAR_BYTES, 4);
                        }
                        else
                        {
                            PatternPixel(x, y, p);
                        }
                    }
                }
                return data;
            }

            /// Write @p data over the whole target, with no scissor, mask or
            /// blend in the way. State is put back as found.
            void Upload(const std::vector<unsigned char> &data)
            {
                glBindTexture(GL_TEXTURE_2D, mPrefillTexture);
                glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, HOST_W, HOST_H, GL_RGBA, GL_UNSIGNED_BYTE, data.data());
                const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
                glDisable(GL_SCISSOR_TEST);
                glBindFramebuffer(GL_READ_FRAMEBUFFER, mPrefillFbo);
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER, mFramebuffer.GetId());
                glBlitFramebuffer(0, 0, HOST_W, HOST_H, 0, 0, HOST_W, HOST_H, GL_COLOR_BUFFER_BIT, GL_NEAREST);
                if (scissor)
                {
                    glEnable(GL_SCISSOR_TEST);
                }
            }

            bool Read(CaptureUtil::Image &out) const { return CaptureUtil::ReadFramebuffer(mFramebuffer, out); }

        private:
            Framebuffer mFramebuffer;
            GLuint mPrefillTexture = 0;
            GLuint mPrefillFbo = 0;
        };

        /// What a run of frames found.
        typedef struct Tally
        {
            long inside = 0;     ///< Pixels of the frame's region that differ from what was owed.
            long outside = 0;    ///< Pixels outside it that differ from the prefill.
            int maxLevel = 0;
            glm::ivec2 first{-1, -1}; ///< First differing pixel, host coordinates, y up.
            int stateFailures = 0;
            int sharedFailures = 0;
            std::string note;

            bool Ok() const { return inside == 0 && outside == 0 && stateFailures == 0 && sharedFailures == 0; }
        } Tally;

        const unsigned char *ImagePixel(const CaptureUtil::Image &image, int x, int yUp)
        {
            return &image.pixels[(size_t(image.height - 1 - yUp) * image.width + x) * 4];
        }

        /// Judge one frame: @p host against what it is owed. Inside the
        /// frame's rectangle - and, under a scissor, inside its box - that is
        /// the reference; everywhere else the prefill, untouched.
        void Compare(const CaptureUtil::Image &host, const CaptureUtil::Image &ref, const std::vector<unsigned char> &prefill,
                     const glm::ivec2 &origin, bool scissor, int tolerance, Tally &tally)
        {
            for (int y = 0; y < HOST_H; ++y)
            {
                for (int x = 0; x < HOST_W; ++x)
                {
                    const int fx = x - origin.x;
                    const int fy = y - origin.y;
                    const bool inFrame = fx >= 0 && fx < FRAME_WIDTH && fy >= 0 && fy < FRAME_HEIGHT;
                    const bool inBox = inFrame && (!scissor || (fx >= SCISSOR_IN_FRAME.x && fx < SCISSOR_IN_FRAME.x + SCISSOR_IN_FRAME.z &&
                                                                 fy >= SCISSOR_IN_FRAME.y && fy < SCISSOR_IN_FRAME.y + SCISSOR_IN_FRAME.w));
                    const unsigned char *owed = inBox ? ImagePixel(ref, fx, fy) : &prefill[(size_t(y) * HOST_W + x) * 4];
                    const unsigned char *got = ImagePixel(host, x, y);
                    int worst = 0;
                    for (int c = 0; c < 4; ++c)
                    {
                        worst = std::max(worst, std::abs(int(owed[c]) - int(got[c])));
                    }
                    if (worst <= (inBox ? tolerance : 0))
                    {
                        continue;
                    }
                    if (inFrame)
                    {
                        ++tally.inside;
                    }
                    else
                    {
                        ++tally.outside;
                    }
                    tally.maxLevel = std::max(tally.maxLevel, worst);
                    if (tally.first.x < 0)
                    {
                        tally.first = glm::ivec2(x, y);
                    }
                }
            }
        }

        /// Both effects, the probe pair and the shared-buffer taps of one case.
        class Rig
        {
        public:
            explicit Rig(const HostCase &c)
            {
                CreateOne(mReference, c, false);
                CreateOne(mHost, c, true);
            }

            EdgeLightingEffect mReference;
            EdgeLightingEffect mHost;
            std::shared_ptr<ContextProbe> mProbeBefore;
            std::shared_ptr<ContextProbe> mProbeAfter;
            std::shared_ptr<BufferProbe> mReferenceTap;
            std::shared_ptr<BufferProbe> mHostTap;

        private:
            void CreateOne(EdgeLightingEffect &effect, const HostCase &c, bool host)
            {
                effect.Initialize();
                if (host)
                {
                    mProbeBefore = std::make_shared<ContextProbe>(&effect);
                    effect.AddRenderer(mProbeBefore);
                }
                for (const RendererLayer layer : c.layers)
                {
                    if (!effect.AddRenderer(layer))
                    {
                        std::fprintf(stderr, "neon-scale-check: a renderer failed to initialise\n");
                        std::exit(2);
                    }
                }
                if (c.bypass != 0)
                {
                    for (const std::shared_ptr<BaseRenderer> &r : effect.GetRenderers())
                    {
                        if (const std::shared_ptr<NeonRenderer> neonRenderer = std::dynamic_pointer_cast<NeonRenderer>(r))
                        {
                            neonRenderer->SetBypass(c.bypass);
                        }
                    }
                }
                if (host)
                {
                    mProbeAfter = std::make_shared<ContextProbe>(&effect);
                    effect.AddRenderer(mProbeAfter);
                }
                if (c.sharedBuffer)
                {
                    std::shared_ptr<BufferProbe> &tap = host ? mHostTap : mReferenceTap;
                    tap = std::make_shared<BufferProbe>();
                    effect.AddRenderer(tap);
                }
            }
        };

        /// Draw the reference frame: the steady (second) frame at origin 0 into
        /// a frame-sized target cleared to the colour the host's region holds.
        bool DrawReference(EdgeLightingEffect &effect, CaptureUtil::Image &out)
        {
            OffscreenCapture capture;
            if (!capture.Begin(FRAME_WIDTH, FRAME_HEIGHT))
            {
                return false;
            }
            for (int pass = 0; pass < 2; ++pass)
            {
                glClearColor(CLEAR_BYTES[0] / 255.0f, CLEAR_BYTES[1] / 255.0f, CLEAR_BYTES[2] / 255.0f, 1.0f);
                glClear(GL_COLOR_BUFFER_BIT);
                effect.Render(FRAME_WIDTH, FRAME_HEIGHT);
            }
            const bool ok = capture.Read(out);
            capture.End();
            return ok;
        }

        /// Run every mode of one case; true when all held.
        bool RunCase(const HostCase &c, const std::string &dumpDir, bool verbose)
        {
            Rig rig(c);
            HostTarget target;
            bool allOk = true;
            int frameIndex = 0;

            for (const HostMode &mode : MODES)
            {
                Tally tally;
                for (int i = 0; i < c.frames; ++i, ++frameIndex)
                {
                    const glm::ivec2 origin = (i % 2 == 0) ? mode.originA : mode.originB;

                    const glm::ivec2 size(FRAME_WIDTH, FRAME_HEIGHT);
                    // The probes learn the step before the frame's Update runs.
                    rig.mProbeBefore->Expect(target.GetId(), origin, size, STEP);
                    rig.mProbeAfter->Expect(target.GetId(), origin, size, STEP);
                    rig.mProbeBefore->ResetFailures();
                    rig.mProbeAfter->ResetFailures();
                    rig.mReference.SetConfig(c.config);
                    rig.mHost.SetConfig(c.config);
                    rig.mReference.Update(STEP);
                    rig.mHost.Update(STEP);

                    CaptureUtil::Image ref;
                    if (!DrawReference(rig.mReference, ref))
                    {
                        std::fprintf(stderr, "neon-scale-check host: the reference target failed\n");
                        return false;
                    }

                    // The host frame, twice, each over a fresh prefill: the
                    // second is the steady frame the reference is.
                    const std::vector<unsigned char> prefill = HostTarget::MakePrefill(origin);
                    for (int pass = 0; pass < 2; ++pass)
                    {
                        target.Upload(prefill);
                        if (mode.scissor)
                        {
                            glEnable(GL_SCISSOR_TEST);
                            glScissor(origin.x + SCISSOR_IN_FRAME.x, origin.y + SCISSOR_IN_FRAME.y, SCISSOR_IN_FRAME.z,
                                      SCISSOR_IN_FRAME.w);
                        }
                        rig.mHost.Render(target.GetId(), origin, size);
                        if (mode.scissor)
                        {
                            glDisable(GL_SCISSOR_TEST);
                        }
                    }

                    // C: the target and the viewport are the ones asked for.
                    GLint vp[4];
                    glGetIntegerv(GL_VIEWPORT, vp);
                    if (Framebuffer::GetBoundId() != target.GetId() || vp[0] != origin.x || vp[1] != origin.y ||
                        vp[2] != size.x || vp[3] != size.y)
                    {
                        ++tally.stateFailures;
                        tally.note = "the framebuffer or viewport was not left as asked";
                    }

                    CaptureUtil::Image host;
                    if (!target.Read(host))
                    {
                        std::fprintf(stderr, "neon-scale-check host: the host target failed to read back\n");
                        return false;
                    }
                    const long before = tally.inside + tally.outside;
                    Compare(host, ref, prefill, origin, mode.scissor, ((origin.x | origin.y) & 1) ? c.oddTolerance : 0, tally);

                    // D: both probes saw the context.
                    const int probeFailures = rig.mProbeBefore->GetFailures() + rig.mProbeAfter->GetFailures();
                    if (probeFailures != 0 && tally.stateFailures == 0)
                    {
                        tally.stateFailures = probeFailures;
                        tally.note = !rig.mProbeBefore->GetFirst().empty() ? rig.mProbeBefore->GetFirst()
                                                                           : rig.mProbeAfter->GetFirst();
                    }

                    // The shared buffer, texel for texel.
                    if (c.sharedBuffer)
                    {
                        const bool same = rig.mReferenceTap->IsReady() == rig.mHostTap->IsReady() &&
                                          rig.mReferenceTap->GetTexels() == rig.mHostTap->GetTexels() &&
                                          rig.mReferenceTap->GetData() == rig.mHostTap->GetData();
                        if (!same)
                        {
                            ++tally.sharedFailures;
                        }
                    }

                    if (!dumpDir.empty() && tally.inside + tally.outside > before)
                    {
                        const std::string stem = dumpDir + "/" + c.name + "-" + mode.name + "-" + std::to_string(i);
                        CaptureUtil::WritePNG(stem + "-host.png", host);
                        CaptureUtil::WritePNG(stem + "-reference.png", ref);
                    }
                }

                const bool ok = tally.Ok();
                allOk = allOk && ok;
                if (!ok || verbose)
                {
                    std::printf("  %-22s %-10s %s", c.name, mode.name, ok ? "ok" : "FAIL");
                    if (!ok)
                    {
                        std::printf(": %ld px differ inside, %ld outside (max %d levels, first at %d,%d), %d state, %d shared buffer %s",
                                    tally.inside, tally.outside, tally.maxLevel, tally.first.x, tally.first.y,
                                    tally.stateFailures, tally.sharedFailures, tally.note.c_str());
                    }
                    std::printf("\n");
                }
            }
            return allOk;
        }

        /// The layer sets and configs. Each isolates the readers one layer
        /// brings; all-layers puts them together.
        std::vector<HostCase> BuildCases()
        {
            std::vector<HostCase> cases;
            const std::vector<RendererLayer> neon = {RendererLayer::NEON};

            auto neonScene = [](float scale, float hue)
            {
                Config c = BaseConfig();
                c.neon.resolutionScale = scale;
                c.neon.rects[0].colorStops = {Stop(0.0f, 0.2f, 0.9f, 1.0f), Stop(0.5f, 1.0f, 0.3f, 0.9f)};
                c.neon.rects[0].hueRotationRate = hue;
                return c;
            };

            // The reduced path with the field passes, the hue moving.
            cases.push_back({"neon-s1.0", neon, neonScene(1.0f, 0.5f), 3, true});
            cases.push_back({"neon-s0.5", neon, neonScene(0.5f, 0.5f), 3, true});
            cases.push_back({"neon-s0.25", neon, neonScene(0.25f, 0.5f), 3, true});

            // A glow quad and a ring larger than the frame: the viewport has
            // to clip what the meshes overrun.
            {
                Config c = neonScene(0.5f, 0.0f);
                c.neon.rects[0].geometry.position = glm::vec2(900.0f, 420.0f);
                c.neon.rects[0].geometry.width = 600.0f;
                c.neon.rects[0].geometry.height = 500.0f;
                c.neon.rects[0].glowRadius = 120.0f;
                cases.push_back({"neon-edge", neon, c, 2, true});
            }

            // The blit's own cut and cutoffs (the one-sided glow).
            {
                Config c = neonScene(0.5f, 0.0f);
                c.neon.rects[0].glowSide = GlowSide::OUTSIDE;
                c.neon.rects[0].insideCutoff = {true, 30.0f, 6.0f};
                c.neon.rects[0].outsideCutoff = {true, 60.0f, 6.0f};
                cases.push_back({"neon-cut", neon, c, 2, true, 1});
            }

            // The opaque fill: ALL is the scissored clear, BOTH with a cutoff the shader.
            {
                Config c = neonScene(0.5f, 0.0f);
                c.neon.rects[0].opaqueMode = OpaqueMode::ALL;
                c.neon.rects[0].opaqueColor = glm::vec4(0.1f, 0.2f, 0.4f, 1.0f);
                cases.push_back({"fill-all", neon, c, 2, false});
            }
            {
                Config c = neonScene(0.5f, 0.0f);
                c.neon.rects[0].opaqueMode = OpaqueMode::BOTH;
                c.neon.rects[0].opaqueColor = glm::vec4(0.1f, 0.2f, 0.4f, 1.0f);
                c.neon.rects[0].opaqueInsideCutoff = {true, 40.0f, 6.0f};
                c.neon.rects[0].opaqueOutsideCutoff = {true, 40.0f, 6.0f};
                cases.push_back({"fill-cutoff", neon, c, 2, false});
            }

            // Two rects: the combine pass and the shared buffer.
            {
                Config c = neonScene(0.5f, 0.5f);
                NeonRectConfig second = c.neon.rects[0];
                second.geometry.position = glm::vec2(520.0f, 280.0f);
                second.geometry.width = 500.0f;
                second.geometry.height = 300.0f;
                second.colorStops = {Stop(0.0f, 1.0f, 0.5f, 0.1f), Stop(0.5f, 0.2f, 1.0f, 0.4f)};
                c.neon.rects.push_back(second);
                cases.push_back({"rects2", neon, c, 3, true});
            }

            // The plain edge ring pass (P2c) with the ring field switched off:
            // without it every case above settles on the ring field's composite
            // and the ring program's own origin is never read. The second case
            // reaches the same pass the way a config does, a gradient stop that
            // is not opaque.
            cases.push_back({"ring-pass", neon, neonScene(0.5f, 0.0f), 2, true, 1, static_cast<uint32_t>(NeonBypass::RING_FIELD)});
            {
                Config c = neonScene(0.5f, 0.5f);
                c.neon.rects[0].colorStops = {ColorStop{0.0f, glm::vec4(0.2f, 0.9f, 1.0f, 0.6f)},
                                              ColorStop{0.5f, glm::vec4(1.0f, 0.3f, 0.9f, 1.0f)}};
                cases.push_back({"ring-translucent", neon, c, 3, true, 1});
            }

            // A rect larger than the frame on every side: its glow quad, the ring
            // and the blit all overrun the region, and the viewport has to clip them.
            {
                Config c = neonScene(0.5f, 0.0f);
                c.neon.rects[0].geometry.position = glm::vec2(-120.0f, -90.0f);
                c.neon.rects[0].geometry.width = FRAME_WIDTH + 240.0f;
                c.neon.rects[0].geometry.height = FRAME_HEIGHT + 180.0f;
                c.neon.rects[0].glowRadius = 80.0f;
                cases.push_back({"neon-overrun", neon, c, 2, true});
            }
            {
                Config c = BaseConfig();
                c.neon.enable = false;
                c.droplets.enable = true;
                c.neon.rects[0].geometry.position = glm::vec2(-100.0f, -80.0f);
                c.neon.rects[0].geometry.width = FRAME_WIDTH + 200.0f;
                c.neon.rects[0].geometry.height = FRAME_HEIGHT + 160.0f;
                cases.push_back({"droplets-overrun", {RendererLayer::DROPLETS}, c, 3, false});
            }
            // The debug wireframe exactly on the frame's boundary: its line
            // loop sits on the region's edge pixels, where a wrong viewport or
            // origin writes into the 1 px ring beyond.
            {
                Config c = BaseConfig();
                c.neon.enable = false;
                c.neon.rects[0].geometry.position = glm::vec2(0.0f, 0.0f);
                c.neon.rects[0].geometry.width = static_cast<float>(FRAME_WIDTH);
                c.neon.rects[0].geometry.height = static_cast<float>(FRAME_HEIGHT);
                c.debug.enable = true;
                c.debug.showWireframe = true;
                cases.push_back({"wireframe-boundary", {RendererLayer::NEON, RendererLayer::DEBUG}, c, 2, false});
            }

            {
                Config c = BaseConfig();
                c.neon.enable = false;
                c.droplets.enable = true;
                c.droplets.speed = 1.0f;
                cases.push_back({"droplets", {RendererLayer::DROPLETS}, c, 3, false});
            }
            {
                Config c = BaseConfig();
                c.neon.enable = false;
                c.lensFlare.enable = true;
                c.lensFlare.rotationRate = 0.3f;
                c.lensFlare.perimeterPosition = 0.15f;
                c.lensFlare.resolutionScale = 1.0f;
                cases.push_back({"flare-s1.0", {RendererLayer::LENS_FLARE}, c, 3, false});
                c.lensFlare.resolutionScale = 0.5f;
                cases.push_back({"flare-s0.5", {RendererLayer::LENS_FLARE}, c, 3, false, 1});
            }
            {
                Config c = BaseConfig();
                c.neon.enable = false;
                c.spotlight.enable = true;
                SpotLight lamp;
                lamp.position = glm::vec2(640.0f, 60.0f);
                lamp.angle = 90.0f;
                c.spotlight.lamps = {lamp};
                c.spotlight.resolutionScale = 1.0f;
                cases.push_back({"spot-s1.0", {RendererLayer::SPOTLIGHT}, c, 2, false, 1});
                c.spotlight.resolutionScale = 0.5f;
                cases.push_back({"spot-s0.5", {RendererLayer::SPOTLIGHT}, c, 2, false, 1});
            }
            {
                Config c = neonScene(0.5f, 0.0f);
                c.debug.enable = true;
                c.debug.showWireframe = true;
                c.debug.showGradientLUT = true;
                c.debug.showColorStops = true;
                c.debug.showSharedBuffer = true;
                cases.push_back({"debug", {RendererLayer::NEON, RendererLayer::DEBUG}, c, 2, false});
            }
            {
                Config c = neonScene(0.5f, 0.5f);
                c.droplets.enable = true;
                c.lensFlare.enable = true;
                c.lensFlare.rotationRate = 0.3f;
                c.lensFlare.resolutionScale = 1.0f;
                c.spotlight.enable = true;
                SpotLight lamp;
                lamp.position = glm::vec2(640.0f, 60.0f);
                c.spotlight.lamps = {lamp};
                c.spotlight.resolutionScale = 1.0f;
                c.debug.enable = true;
                c.debug.showWireframe = true;
                c.debug.showSharedBuffer = true;
                cases.push_back({"all-layers",
                                 {RendererLayer::NEON, RendererLayer::DROPLETS, RendererLayer::LENS_FLARE,
                                  RendererLayer::SPOTLIGHT, RendererLayer::DEBUG},
                                 c, 3, true, 1});
            }
            return cases;
        }
    } // namespace

    int HostCheck(int argc, char **argv)
    {
        std::string only;
        std::string dump;
        bool verbose = false;
        for (int i = 2; i < argc; ++i)
        {
            if (std::strcmp(argv[i], "--only") == 0 && i + 1 < argc)
            {
                only = argv[++i];
            }
            else if (std::strcmp(argv[i], "--dump") == 0 && i + 1 < argc)
            {
                dump = argv[++i];
            }
            else if (std::strcmp(argv[i], "--verbose") == 0)
            {
                verbose = true;
            }
        }

        GLSession gl;
        std::printf("host: the effect in a %d x %d target, frame %d x %d at origins (%d,%d) and (%d,%d)\n", HOST_W, HOST_H,
                    FRAME_WIDTH, FRAME_HEIGHT, ORIGIN_ALIGNED.x, ORIGIN_ALIGNED.y, ORIGIN_ODD.x, ORIGIN_ODD.y);
        std::printf("GPU: %s\n", RendererName().c_str());

        int run = 0;
        int failed = 0;
        for (const HostCase &c : BuildCases())
        {
            if (!only.empty() && only != c.name)
            {
                continue;
            }
            ++run;
            // Scoped so the case's effects, with their GL objects, are gone
            // before the next one builds its own.
            const bool ok = RunCase(c, dump, verbose);
            if (!ok)
            {
                ++failed;
            }
            else if (!verbose)
            {
                std::printf("  %-22s ok\n", c.name);
            }
        }
        if (run == 0)
        {
            std::fprintf(stderr, "neon-scale-check host: no case named '%s'\n", only.c_str());
            return 2;
        }
        std::printf("host: %d of %d cases held%s\n", run - failed, run, failed == 0 ? "" : " - FAILED");
        return failed == 0 ? 0 : 1;
    }
}
