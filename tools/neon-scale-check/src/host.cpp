#include "probe-id.h"
#include "config-shapes.h"
#include "modes.h"

#include "buffer-probe.h"
#include "harness.h"
#include "host-common.h"
#include "scenes.h"

#include "core/edge-lighting.h"
#include "gl/framebuffer.h"
#include "gl/gl-header.h"
#include "renderer/base-renderer.h"
#include "renderer/frame-context.h"
#include "renderer/neon/neon-instance.h"
#include "renderer/neon/neon-renderer.h"
#include "gl/capture-util.h"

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
        using namespace HostCommon;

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
                AddLayers(effect, c.layers);
                if (c.bypass != 0)
                {
                    SetNeonBypass(effect, c.bypass);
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
                c.shapes[0].geometry.position = glm::vec2(900.0f, 420.0f);
                c.shapes[0].geometry.width = 600.0f;
                c.shapes[0].geometry.height = 500.0f;
                c.neon.rects[0].glowRadius = 120.0f;
                cases.push_back({"neon-edge", neon, c, 2, true});
            }

            // The blit's own cut and cutoffs (the one-sided glow).
            {
                Config c = neonScene(0.5f, 0.0f);
                c.shapes[0].glowSide = GlowSide::OUTSIDE;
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
                Shape secondShape = c.shapes[0];
                secondShape.geometry.position = glm::vec2(520.0f, 280.0f);
                secondShape.geometry.width = 500.0f;
                secondShape.geometry.height = 300.0f;
                second.colorStops = {Stop(0.0f, 1.0f, 0.5f, 0.1f), Stop(0.5f, 0.2f, 1.0f, 0.4f)};
                ToolShapes::AddRectOnShape(c, second, secondShape);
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
                c.shapes[0].geometry.position = glm::vec2(-120.0f, -90.0f);
                c.shapes[0].geometry.width = FRAME_WIDTH + 240.0f;
                c.shapes[0].geometry.height = FRAME_HEIGHT + 180.0f;
                c.neon.rects[0].glowRadius = 80.0f;
                cases.push_back({"neon-overrun", neon, c, 2, true});
            }
            {
                Config c = BaseConfig();
                c.neon.enable = false;
                c.droplets.enable = true;
                c.shapes[0].geometry.position = glm::vec2(-100.0f, -80.0f);
                c.shapes[0].geometry.width = FRAME_WIDTH + 200.0f;
                c.shapes[0].geometry.height = FRAME_HEIGHT + 160.0f;
                cases.push_back({"droplets-overrun", {RendererLayer::DROPLETS}, c, 3, false});
            }
            // The debug wireframe exactly on the frame's boundary: its line
            // loop sits on the region's edge pixels, where a wrong viewport or
            // origin writes into the 1 px ring beyond.
            {
                Config c = BaseConfig();
                c.neon.enable = false;
                c.shapes[0].geometry.position = glm::vec2(0.0f, 0.0f);
                c.shapes[0].geometry.width = static_cast<float>(FRAME_WIDTH);
                c.shapes[0].geometry.height = static_cast<float>(FRAME_HEIGHT);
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

    /// `neon-scale-check host [--only CASE] [--dump DIR] [--verbose]`: the
    /// effect drawn into a SUB-RECTANGLE of a larger target - the mode a host
    /// uses to put it in a panel of its window - against the same effect
    /// drawn into a whole target at origin 0.
    ///
    /// Per case (a layer set and its config) two effects run in lockstep, one
    /// into a frame-sized target (the reference), one through
    /// `EdgeLightingEffect::Render(fbo, origin, size)` into a larger host target
    /// prefilled with a position-dependent pattern. Per frame, in four modes
    /// (aligned origin 128,64; odd origin 173,91; the origin alternating every
    /// frame; the odd origin under a host scissor):
    ///   A. the host region equals the reference byte for byte, all channels
    ///      (under the scissor: inside the scissor box, and the prefill's
    ///      clear colour in the rest of the region);
    ///   B. every pixel outside the region, the 1 px ring round it included,
    ///      equals the prefill;
    ///   C. the framebuffer and the viewport are the ones asked for after the
    ///      frame;
    ///   D. a probe renderer before and after the layers is handed the
    ///      context the host passed, finds the target bound and the viewport
    ///      set on entry to both phases, and sees the clock time and step.
    /// Cases with the neon also compare the shared buffer, texel for texel.
    /// See README.md for the gl_FragCoord readers this exists to guard.
    /// Returns the process exit code: non-zero on any mismatch.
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
        failed += HostStateCheck(only, dump, verbose, run);
        if (run == 0)
        {
            std::fprintf(stderr, "neon-scale-check host: no case named '%s'\n", only.c_str());
            return 2;
        }
        std::printf("host: %d of %d cases held%s\n", run - failed, run, failed == 0 ? "" : " - FAILED");
        return failed == 0 ? 0 : 1;
    }
}
