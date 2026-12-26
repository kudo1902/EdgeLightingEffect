#include "probe-id.h"
#include "config-shapes.h"

#include "harness.h"
#include "host-common.h"
#include "scenes.h"

#include "core/edge-lighting.h"
#include "gl/framebuffer.h"
#include "gl/gl-header.h"
#include "gl/gl-state-scope.h"
#include "gl/gl-state.h"
#include "renderer/base-renderer.h"
#include "renderer/renderer-registry.h"
#include "gl/capture-util.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// The host's GL state (D4 of docs/design/render-kit-plan.md): the effect draws
// the same frame whatever fixed-function state the host had set, and gives that
// state back. Five families, each against the SAME effect drawn under GL's
// defaults:
//   hostile  - blend, colour mask, culling, depth, stencil and scissor set the
//              way a host's own pass might have left them;
//   restore  - after Render every field reads back as the host set it;
//   switch   - SetRestoreHostState(false): the frame is still right, and
//              nothing is given back;
//   custom   - a host renderer between built-ins changes state behind the
//              library's cache and the layers after it still draw;
//   left     - a sampler object on every texture unit, an unpack or pack buffer,
//              a row length or a skip, from before the effect is built: the same
//              frames, the same readback, the transfer state given back.
namespace NeonScaleCheck
{
    namespace
    {
        using namespace HostCommon;

        /// GL's own state, written whole: what every case starts and ends in,
        /// and the state the reference frame is drawn under.
        void SetGLDefaults()
        {
            glDisable(GL_BLEND);
            glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ONE, GL_ZERO);
            glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glDisable(GL_CULL_FACE);
            glCullFace(GL_BACK);
            glFrontFace(GL_CCW);
            glDisable(GL_DEPTH_TEST);
            glDepthMask(GL_TRUE);
            glDepthFunc(GL_LESS);
            glDisable(GL_STENCIL_TEST);
            glStencilFunc(GL_ALWAYS, 0, 0xFF);
            glDisable(GL_SCISSOR_TEST);
            glScissor(0, 0, HOST_W, HOST_H);
        }

        /// One way a host's state can be set against the effect.
        typedef struct Hostile
        {
            const char *name;
            void (*set)(const glm::ivec2 &origin);
            bool scissor;       ///< The host clip: composites honour the box, offscreen passes do not.
            bool leavesTraces;  ///< The frame cannot end in this state by accident: a switch-off run must not restore it.
        } Hostile;

        void SetBlendOffBadFunc(const glm::ivec2 &)
        {
            glDisable(GL_BLEND);
            glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ZERO, GL_ONE);
            glBlendEquationSeparate(GL_MAX, GL_MAX);
        }
        void SetBlendOnBad(const glm::ivec2 &)
        {
            glEnable(GL_BLEND);
            glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ZERO, GL_ONE);
            glBlendEquationSeparate(GL_FUNC_REVERSE_SUBTRACT, GL_MAX);
        }
        void SetMaskNoAlpha(const glm::ivec2 &) { glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE); }
        void SetMaskNoRed(const glm::ivec2 &) { glColorMask(GL_FALSE, GL_TRUE, GL_TRUE, GL_TRUE); }
        void SetCullAll(const glm::ivec2 &)
        {
            glEnable(GL_CULL_FACE);
            glCullFace(GL_FRONT_AND_BACK);
        }
        void SetCullClockwise(const glm::ivec2 &)
        {
            glEnable(GL_CULL_FACE);
            glCullFace(GL_BACK);
            glFrontFace(GL_CW);
        }
        void SetDepthNever(const glm::ivec2 &)
        {
            glEnable(GL_DEPTH_TEST);
            glDepthFunc(GL_NEVER);
            glDepthMask(GL_FALSE);
        }
        void SetStencilNever(const glm::ivec2 &)
        {
            glEnable(GL_STENCIL_TEST);
            glStencilFunc(GL_NEVER, 1, 0xFF);
        }
        void SetScissorTiny(const glm::ivec2 &origin)
        {
            glEnable(GL_SCISSOR_TEST);
            glScissor(origin.x + SCISSOR_IN_FRAME.x, origin.y + SCISSOR_IN_FRAME.y, SCISSOR_IN_FRAME.z,
                      SCISSOR_IN_FRAME.w);
        }
        void SetEverything(const glm::ivec2 &origin)
        {
            SetBlendOnBad(origin);
            glColorMask(GL_FALSE, GL_TRUE, GL_TRUE, GL_FALSE);
            SetCullAll(origin);
            glFrontFace(GL_CW);
            SetDepthNever(origin);
            SetStencilNever(origin);
        }
        void SetEverythingScissored(const glm::ivec2 &origin)
        {
            SetEverything(origin);
            SetScissorTiny(origin);
        }
        void SetBlendOnBadScissored(const glm::ivec2 &origin)
        {
            SetBlendOnBad(origin);
            SetScissorTiny(origin);
        }
        void SetNothing(const glm::ivec2 &) {}

        const Hostile HOSTILES[] = {
            {"default", SetNothing, false, false},
            {"blend-off-bad-func", SetBlendOffBadFunc, false, false},
            {"blend-on-bad", SetBlendOnBad, false, true},
            {"mask-no-alpha", SetMaskNoAlpha, false, true},
            {"mask-no-red", SetMaskNoRed, false, true},
            {"cull-all", SetCullAll, false, true},
            {"cull-clockwise", SetCullClockwise, false, true},
            {"depth-never", SetDepthNever, false, true},
            {"stencil-never", SetStencilNever, false, true},
            {"scissor-tiny", SetScissorTiny, true, true},
            {"everything", SetEverything, false, true},
            {"everything-scissored", SetEverythingScissored, true, true},
            {"blend-on-bad-scissored", SetBlendOnBadScissored, true, true},
        };

        /// A host renderer in the stack that changes state behind the library's
        /// cache, in both phases: what a host's own pass would do.
        class StateVandal : public BaseRenderer
        {
        public:
            bool Initialize() override { return true; }
            void Update(const FrameContext &) override {}
            void OnConfigChanged(const Config &) override {}
            const RendererId mId = ToolsCommon::NewProbeId();
            RendererId GetRendererId() const override { return mId; }
            void RenderOffscreen(const FrameContext &) override
            {
                record();
                vandalise();
            }
            void Render(const FrameContext &) override
            {
                record();
                vandalise();
            }

            /// The state this renderer found on entry, one per call, in order.
            static std::vector<PipelineState> &Entries()
            {
                static std::vector<PipelineState> entries;
                return entries;
            }

        private:
            static void record()
            {
                GLState reader;
                Entries().push_back(reader.Capture());
            }

            static void vandalise()
            {
                glDisable(GL_BLEND);
                glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ZERO, GL_ONE);
                glBlendEquationSeparate(GL_MAX, GL_MAX);
                glColorMask(GL_TRUE, GL_FALSE, GL_TRUE, GL_FALSE);
                glEnable(GL_CULL_FACE);
                glCullFace(GL_FRONT_AND_BACK);
                glEnable(GL_DEPTH_TEST);
                glDepthFunc(GL_NEVER);
                glEnable(GL_STENCIL_TEST);
                glStencilFunc(GL_NEVER, 1, 0xFF);
                glEnable(GL_SCISSOR_TEST);
                glScissor(0, 0, 1, 1);
            }
        };

        /// A config with its layers, scale and what to name it.
        typedef struct StateScene
        {
            const char *name;
            std::vector<RendererLayer> layers;
            Config config;
        } StateScene;

        Config AllLayers(float scale)
        {
            Config c = BaseConfig();
            c.neon.resolutionScale = scale;
            c.neon.rects[0].colorStops = {Stop(0.0f, 0.2f, 0.9f, 1.0f), Stop(0.5f, 1.0f, 0.3f, 0.9f)};
            c.neon.rects[0].hueRotationRate = 0.5f;
            c.droplets.enable = true;
            c.lensFlare.enable = true;
            c.lensFlare.rotationRate = 0.3f;
            c.lensFlare.resolutionScale = scale;
            c.spotlight.enable = true;
            SpotLight lamp;
            lamp.position = glm::vec2(640.0f, 60.0f);
            c.spotlight.lamps = {lamp};
            c.spotlight.resolutionScale = scale;
            c.debug.enable = true;
            c.debug.showWireframe = true;
            c.debug.showSharedBuffer = true;
            c.debug.showGradientLUT = true;
            c.debug.showColorStops = true;
            return c;
        }

        const std::vector<RendererLayer> ALL_LAYERS = {RendererLayer::NEON, RendererLayer::DROPLETS,
                                                      RendererLayer::LENS_FLARE, RendererLayer::SPOTLIGHT,
                                                      RendererLayer::DEBUG};

        std::vector<StateScene> BuildScenes()
        {
            std::vector<StateScene> scenes;
            scenes.push_back({"all-layers-s1.0", ALL_LAYERS, AllLayers(1.0f)});
            scenes.push_back({"all-layers-s0.5", ALL_LAYERS, AllLayers(0.5f)});
            {
                // The opaque fill through the scissored clear, over a reduced glow.
                Config c = BaseConfig();
                c.neon.resolutionScale = 0.5f;
                c.neon.rects[0].opaqueMode = OpaqueMode::ALL;
                c.neon.rects[0].opaqueColor = glm::vec4(0.1f, 0.2f, 0.4f, 1.0f);
                scenes.push_back({"fill-all-s0.5", {RendererLayer::NEON}, c});
            }
            {
                // Two rects: the combine pass and its own blend.
                Config c = BaseConfig();
                c.neon.resolutionScale = 0.5f;
                c.neon.rects[0].hueRotationRate = 0.5f;
                NeonRectConfig second = c.neon.rects[0];
                Shape secondShape = c.shapes[0];
                secondShape.geometry.position = glm::vec2(520.0f, 280.0f);
                secondShape.geometry.width = 500.0f;
                secondShape.geometry.height = 300.0f;
                second.colorStops = {Stop(0.0f, 1.0f, 0.5f, 0.1f), Stop(0.5f, 0.2f, 1.0f, 0.4f)};
                ToolShapes::AddRectOnShape(c, second, secondShape);
                scenes.push_back({"rects2-s0.5", {RendererLayer::NEON}, c});
            }
            return scenes;
        }

        std::unique_ptr<EdgeLightingEffect> MakeEffect(const StateScene &scene, bool vandals)
        {
            std::unique_ptr<EdgeLightingEffect> effect = std::make_unique<EdgeLightingEffect>();
            effect->Initialize();
            size_t index = 0;
            for (const RendererLayer layer : scene.layers)
            {
                if (!effect->AddRenderer(layer))
                {
                    std::fprintf(stderr, "neon-scale-check: a renderer failed to initialise\n");
                    std::exit(2);
                }
                // One vandal after the first layer and one before the last:
                // each sits between built-ins that draw after it.
                if (vandals && (index == 0 || index + 2 == scene.layers.size()))
                {
                    effect->AddRenderer(std::make_shared<StateVandal>());
                }
                ++index;
            }
            effect->SetConfig(scene.config);
            effect->Update(STEP);
            return effect;
        }

        /// The state GL holds now, read through the library's own capture.
        PipelineState ReadGLState()
        {
            GLState probe;
            return probe.Capture();
        }

        /// Draw two frames of @p effect into the target at @p origin, each over
        /// a fresh prefill and under @p hostile, and read the second back.
        /// Counts, into @p tally, what the host state does not give back.
        typedef std::function<void(const glm::ivec2 &origin, const glm::ivec2 &size)> DrawFn;

        bool DrawUnder(const DrawFn &draw, HostTarget &target, const glm::ivec2 &origin,
                       const std::vector<unsigned char> &prefill, const Hostile &hostile, bool restoreExpected,
                       bool vandals, CaptureUtil::Image &out, Tally &tally)
        {
            const glm::ivec2 size(FRAME_WIDTH, FRAME_HEIGHT);
            for (int pass = 0; pass < 2; ++pass)
            {
                SetGLDefaults();
                target.Upload(prefill);
                hostile.set(origin);
                const PipelineState before = ReadGLState();
                StateVandal::Entries().clear();
                draw(origin, size);
                const PipelineState after = ReadGLState();
                if (vandals && restoreExpected)
                {
                    // A host renderer in the stack sees the state its host set,
                    // in both phases, whatever the built-ins before it left.
                    if (StateVandal::Entries().size() < 2)
                    {
                        ++tally.stateFailures;
                        tally.note = "a custom renderer was not called in both phases";
                    }
                    for (const PipelineState &entry : StateVandal::Entries())
                    {
                        if (entry != before)
                        {
                            ++tally.stateFailures;
                            tally.note = "a custom renderer did not see the host's state on entry";
                            break;
                        }
                    }
                }
                if (restoreExpected && after != before)
                {
                    ++tally.stateFailures;
                    tally.note = "the host's GL state was not given back";
                    if (std::getenv("HOST_STATE_DEBUG") != nullptr)
                    {
                        const uint32_t *b = reinterpret_cast<const uint32_t *>(&before);
                        const uint32_t *a = reinterpret_cast<const uint32_t *>(&after);
                        for (size_t i = 0; i < sizeof(PipelineState) / 4; ++i)
                        {
                            if (a[i] != b[i])
                            {
                                std::printf("    word %zu: host %08x after %08x\n", i, b[i], a[i]);
                            }
                        }
                    }
                }
                if (!restoreExpected && hostile.leavesTraces && after == before)
                {
                    ++tally.stateFailures;
                    tally.note = "the switch is off yet the host's state came back";
                }
                SetGLDefaults();
            }
            return target.Read(out);
        }

        DrawFn effectDraw(EdgeLightingEffect &effect, HostTarget &target)
        {
            return [&effect, &target](const glm::ivec2 &origin, const glm::ivec2 &size) {
                effect.Render(target.GetId(), origin, size);
            };
        }

        /// Judge @p got against @p owed (both host-target images): inside the
        /// frame, and under a scissor inside its box, @p owed; everywhere else
        /// the prefill.
        void CompareToFrame(const CaptureUtil::Image &got, const CaptureUtil::Image &owed,
                            const std::vector<unsigned char> &prefill, const glm::ivec2 &origin, bool scissor,
                            Tally &tally)
        {
            for (int y = 0; y < HOST_H; ++y)
            {
                for (int x = 0; x < HOST_W; ++x)
                {
                    const int fx = x - origin.x;
                    const int fy = y - origin.y;
                    const bool inFrame = fx >= 0 && fx < FRAME_WIDTH && fy >= 0 && fy < FRAME_HEIGHT;
                    const bool inBox = inFrame && (!scissor || (fx >= SCISSOR_IN_FRAME.x &&
                                                                 fx < SCISSOR_IN_FRAME.x + SCISSOR_IN_FRAME.z &&
                                                                 fy >= SCISSOR_IN_FRAME.y &&
                                                                 fy < SCISSOR_IN_FRAME.y + SCISSOR_IN_FRAME.w));
                    const unsigned char *want = inBox ? ImagePixel(owed, x, y) : &prefill[(size_t(y) * HOST_W + x) * 4];
                    const unsigned char *have = ImagePixel(got, x, y);
                    int worst = 0;
                    for (int c = 0; c < 4; ++c)
                    {
                        worst = std::max(worst, std::abs(int(want[c]) - int(have[c])));
                    }
                    if (worst == 0)
                    {
                        continue;
                    }
                    (inFrame ? tally.inside : tally.outside) += 1;
                    tally.maxLevel = std::max(tally.maxLevel, worst);
                    if (tally.first.x < 0)
                    {
                        tally.first = glm::ivec2(x, y);
                    }
                }
            }
        }

        void Report(const char *scene, const char *what, const Tally &tally, bool verbose, bool &allOk)
        {
            const bool ok = tally.Ok();
            allOk = allOk && ok;
            if (!ok || verbose)
            {
                std::printf("  state-%-18s %-34s %s", scene, what, ok ? "ok" : "FAIL");
                if (!ok)
                {
                    std::printf(": %ld px differ inside, %ld outside (max %d levels, first at %d,%d), %d state %s",
                                tally.inside, tally.outside, tally.maxLevel, tally.first.x, tally.first.y,
                                tally.stateFailures, tally.note.c_str());
                }
                std::printf("\n");
            }
        }

        /// Every hostile state, with the restore switch on, then a few with it
        /// off, then the custom renderer: all against the default frame.
        bool RunScene(const StateScene &scene, const std::string &dumpDir, bool verbose)
        {
            HostTarget target;
            const glm::ivec2 origin = ORIGIN_ALIGNED;
            const std::vector<unsigned char> prefill = HostTarget::MakePrefill(origin);
            bool allOk = true;

            // The default-state frame every other is owed.
            CaptureUtil::Image owed;
            {
                std::unique_ptr<EdgeLightingEffect> reference = MakeEffect(scene, false);
                Tally ignored;
                if (!DrawUnder(effectDraw(*reference, target), target, origin, prefill, HOSTILES[0], true, false, owed,
                               ignored))
                {
                    std::fprintf(stderr, "neon-scale-check host: the reference target failed to read back\n");
                    return false;
                }
            }

            struct Run
            {
                const char *label;
                const Hostile *hostile;
                bool restore;
                bool vandals;
            };
            std::vector<Run> runs;
            for (const Hostile &h : HOSTILES)
            {
                runs.push_back({h.name, &h, true, false});
            }
            // The switch off: the default state still draws the same frame, and
            // so do the states that break most.
            for (const char *name : {"default", "blend-on-bad", "mask-no-alpha", "cull-all", "depth-never",
                                     "stencil-never", "scissor-tiny", "everything"})
            {
                for (const Hostile &h : HOSTILES)
                {
                    if (std::strcmp(h.name, name) == 0)
                    {
                        runs.push_back({name, &h, false, false});
                    }
                }
            }
            // A host renderer that changes state behind the cache, under the
            // default state and the worst one.
            runs.push_back({"custom-renderer", &HOSTILES[0], true, true});
            runs.push_back({"custom-renderer+everything", &HOSTILES[10], true, true});

            for (const Run &run : runs)
            {
                std::unique_ptr<EdgeLightingEffect> effect = MakeEffect(scene, run.vandals);
                effect->SetRestoreHostState(run.restore);
                Tally tally;
                CaptureUtil::Image got;
                if (!DrawUnder(effectDraw(*effect, target), target, origin, prefill, *run.hostile, run.restore,
                               run.vandals, got, tally))
                {
                    std::fprintf(stderr, "neon-scale-check host: the host target failed to read back\n");
                    return false;
                }
                const long before = tally.inside + tally.outside;
                CompareToFrame(got, owed, prefill, origin, run.hostile->scissor, tally);
                if (!dumpDir.empty() && tally.inside + tally.outside > before)
                {
                    const std::string stem = dumpDir + "/state-" + scene.name + "-" + run.label + (run.restore ? "" : "-norestore");
                    CaptureUtil::WritePNG(stem + "-host.png", got);
                    CaptureUtil::WritePNG(stem + "-owed.png", owed);
                }
                std::string label = run.label;
                label += run.restore ? "" : " (no restore)";
                Report(scene.name, label.c_str(), tally, verbose, allOk);
            }
            return allOk;
        }

        /// Something a host can leave bound or set that is no draw's state: what a
        /// texture unit samples with, and how pixels are transferred.
        typedef struct Leftover
        {
            const char *name;
            void (*set)(GLuint sampler, GLuint buffer);
        } Leftover;

        const GLuint SAMPLER_UNITS = 16;
        const GLint LEFT_ROW_LENGTH = 2048;
        const GLint LEFT_SKIP = 8;

        const Leftover LEFTOVERS[] = {
            {"none", [](GLuint, GLuint) {}},
            {"samplers",
             [](GLuint sampler, GLuint)
             {
                 for (GLuint unit = 0; unit < SAMPLER_UNITS; ++unit)
                 {
                     glBindSampler(unit, sampler);
                 }
             }},
            {"unpack-buffer", [](GLuint, GLuint buffer) { glBindBuffer(GL_PIXEL_UNPACK_BUFFER, buffer); }},
            {"unpack-skips",
             [](GLuint, GLuint)
             {
                 glPixelStorei(GL_UNPACK_SKIP_PIXELS, LEFT_SKIP);
                 glPixelStorei(GL_UNPACK_SKIP_ROWS, LEFT_SKIP);
             }},
            {"unpack-rows",
             [](GLuint, GLuint)
             {
                 glPixelStorei(GL_UNPACK_ROW_LENGTH, LEFT_ROW_LENGTH);
                 glPixelStorei(GL_UNPACK_ALIGNMENT, 8);
             }},
            {"pack-buffer", [](GLuint, GLuint buffer) { glBindBuffer(GL_PIXEL_PACK_BUFFER, buffer); }},
            {"pack-rows-skips",
             [](GLuint, GLuint)
             {
                 glPixelStorei(GL_PACK_ROW_LENGTH, LEFT_ROW_LENGTH);
                 glPixelStorei(GL_PACK_SKIP_PIXELS, LEFT_SKIP);
                 glPixelStorei(GL_PACK_SKIP_ROWS, LEFT_SKIP);
                 glPixelStorei(GL_PACK_ALIGNMENT, 8);
             }},
        };

        /// The pixel-transfer state GL holds now.
        std::vector<GLint> ReadTransferState()
        {
            std::vector<GLint> values;
            for (const GLenum name :
                 {GL_PIXEL_UNPACK_BUFFER_BINDING, GL_UNPACK_ALIGNMENT, GL_UNPACK_ROW_LENGTH, GL_UNPACK_SKIP_ROWS,
                  GL_UNPACK_SKIP_PIXELS, GL_PIXEL_PACK_BUFFER_BINDING, GL_PACK_ALIGNMENT, GL_PACK_ROW_LENGTH,
                  GL_PACK_SKIP_ROWS, GL_PACK_SKIP_PIXELS})
            {
                GLint value = 0;
                glGetIntegerv(name, &value);
                values.push_back(value);
            }
            return values;
        }

        void ClearLeftovers()
        {
            for (GLuint unit = 0; unit < SAMPLER_UNITS; ++unit)
            {
                glBindSampler(unit, 0);
            }
            glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
            glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
            for (const GLenum name : {GL_UNPACK_ROW_LENGTH, GL_UNPACK_SKIP_ROWS, GL_UNPACK_SKIP_PIXELS,
                                      GL_PACK_ROW_LENGTH, GL_PACK_SKIP_ROWS, GL_PACK_SKIP_PIXELS})
            {
                glPixelStorei(name, 0);
            }
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            glPixelStorei(GL_PACK_ALIGNMENT, 4);
        }

        /// A fresh effect built, drawn, recoloured and drawn again with @p left in
        /// force, then read back through CaptureUtil with it still in force: every
        /// allocation, upload, sample and readback the library makes sees it.
        bool DrawLeft(const StateScene &scene, const Leftover &left, HostTarget &target, const glm::ivec2 &origin,
                      const std::vector<unsigned char> &prefill, CaptureUtil::Image &out, Tally &tally)
        {
            const glm::ivec2 size(FRAME_WIDTH, FRAME_HEIGHT);
            GLuint sampler = 0;
            GLuint buffer = 0;
            glGenSamplers(1, &sampler);
            glSamplerParameteri(sampler, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glSamplerParameteri(sampler, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            // Too small for any image the library makes.
            glGenBuffers(1, &buffer);
            glBindBuffer(GL_PIXEL_UNPACK_BUFFER, buffer);
            glBufferData(GL_PIXEL_UNPACK_BUFFER, 64, nullptr, GL_STREAM_DRAW);
            glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);

            SetGLDefaults();
            ClearLeftovers();
            left.set(sampler, buffer);
            const std::vector<GLint> host = ReadTransferState();
            std::unique_ptr<EdgeLightingEffect> effect = MakeEffect(scene, false);
            effect->Render(target.GetId(), origin, size);
            // The second ring overwrites the first in place, the other upload path.
            Config recoloured = scene.config;
            recoloured.neon.rects[0].colorStops = {Stop(0.0f, 1.0f, 0.8f, 0.1f), Stop(0.5f, 0.1f, 0.4f, 1.0f)};
            effect->SetConfig(recoloured);
            effect->Update(STEP);

            // Cleared again after the upload, which leaves its own alignment set.
            ClearLeftovers();
            target.Upload(prefill);
            ClearLeftovers();
            left.set(sampler, buffer);
            effect->Render(target.GetId(), origin, size);
            const bool read = target.Read(out);
            if (ReadTransferState() != host)
            {
                ++tally.stateFailures;
                tally.note = "the host's pixel-transfer state was not given back";
            }
            ClearLeftovers();
            glDeleteSamplers(1, &sampler);
            glDeleteBuffers(1, &buffer);
            return read;
        }

        /// Every leftover against the same frames drawn with none.
        bool RunLeftovers(const StateScene &scene, const std::string &dumpDir, bool verbose)
        {
            HostTarget target;
            const glm::ivec2 origin = ORIGIN_ALIGNED;
            const std::vector<unsigned char> prefill = HostTarget::MakePrefill(origin);
            CaptureUtil::Image owed;
            bool allOk = true;
            for (const Leftover &left : LEFTOVERS)
            {
                Tally tally;
                CaptureUtil::Image got;
                if (!DrawLeft(scene, left, target, origin, prefill, got, tally))
                {
                    std::fprintf(stderr, "neon-scale-check host: the host target failed to read back\n");
                    ClearLeftovers();
                    return false;
                }
                if (owed.pixels.empty())
                {
                    owed = got;
                }
                CompareToFrame(got, owed, prefill, origin, false, tally);
                if (!dumpDir.empty() && tally.inside + tally.outside > 0)
                {
                    const std::string stem = dumpDir + "/state-" + scene.name + "-left-" + left.name;
                    CaptureUtil::WritePNG(stem + "-host.png", got);
                    CaptureUtil::WritePNG(stem + "-owed.png", owed);
                }
                Report(scene.name, (std::string("left ") + left.name).c_str(), tally, verbose, allOk);
            }
            return allOk;
        }

        /// One renderer driven with NO effect - the host's scissor on and a
        /// hostile blend - against the same renderer in an effect under the
        /// same state: the frame must match and the host's state must come back.
        bool RunDirect(const char *sceneName, RendererLayer layer, const Config &config, const std::string &dumpDir,
                       bool verbose)
        {
            HostTarget target;
            const glm::ivec2 origin = ORIGIN_ALIGNED;
            const std::vector<unsigned char> prefill = HostTarget::MakePrefill(origin);
            const Hostile &hostile = HOSTILES[12];
            bool allOk = true;

            CaptureUtil::Image owed;
            {
                StateScene scene{sceneName, {layer}, config};
                std::unique_ptr<EdgeLightingEffect> effect = MakeEffect(scene, false);
                Tally ignored;
                if (!DrawUnder(effectDraw(*effect, target), target, origin, prefill, hostile, true, false, owed,
                               ignored))
                {
                    std::fprintf(stderr, "neon-scale-check host: the reference target failed to read back\n");
                    return false;
                }
            }

            std::shared_ptr<BaseRenderer> renderer = RendererRegistry::Instance().Create(ToId(layer));
            if (!renderer || !renderer->Initialize())
            {
                std::fprintf(stderr, "neon-scale-check host: a direct renderer failed to initialise\n");
                return false;
            }
            renderer->OnConfigChanged(config);
            const DrawFn direct = [&renderer, &target](const glm::ivec2 &o, const glm::ivec2 &size) {
                FrameContext ctx;
                ctx.targetFbo = target.GetId();
                ctx.viewportOrigin = o;
                ctx.viewportSize = size;
                ctx.wallDeltaTime = STEP;
                ctx.clockTime = STEP;
                renderer->Update(ctx);
                RestoreTarget(ctx);
                renderer->RenderOffscreen(ctx);
                renderer->Render(ctx);
            };
            Tally tally;
            CaptureUtil::Image got;
            if (!DrawUnder(direct, target, origin, prefill, hostile, true, false, got, tally))
            {
                std::fprintf(stderr, "neon-scale-check host: the host target failed to read back\n");
                return false;
            }
            const long before = tally.inside + tally.outside;
            CompareToFrame(got, owed, prefill, origin, hostile.scissor, tally);
            if (!dumpDir.empty() && tally.inside + tally.outside > before)
            {
                const std::string stem = dumpDir + "/state-direct-" + sceneName;
                CaptureUtil::WritePNG(stem + "-host.png", got);
                CaptureUtil::WritePNG(stem + "-owed.png", owed);
            }
            Report(sceneName, "driven without an effect", tally, verbose, allOk);
            return allOk;
        }
    } // namespace

    int HostStateCheck(const std::string &only, const std::string &dumpDir, bool verbose, int &run)
    {
        int failed = 0;
        for (const StateScene &scene : BuildScenes())
        {
            const std::string caseName = std::string("state-") + scene.name;
            if (!only.empty() && only != caseName)
            {
                continue;
            }
            ++run;
            const bool drawState = RunScene(scene, dumpDir, verbose);
            const bool ok = RunLeftovers(scene, dumpDir, verbose) && drawState;
            if (!ok)
            {
                ++failed;
            }
            else if (!verbose)
            {
                std::printf("  %-22s ok\n", caseName.c_str());
            }
        }

        // Renderers driven without an effect: each call captures the host's
        // state itself and gives it back (GLStateScope).
        const struct
        {
            const char *name;
            RendererLayer layer;
        } direct[] = {{"direct-neon", RendererLayer::NEON},
                      {"direct-lens-flare", RendererLayer::LENS_FLARE},
                      {"direct-spotlight", RendererLayer::SPOTLIGHT},
                      {"direct-droplets", RendererLayer::DROPLETS}};
        for (const auto &entry : direct)
        {
            const std::string caseName = std::string("state-") + entry.name;
            if (!only.empty() && only != caseName)
            {
                continue;
            }
            ++run;
            if (!RunDirect(entry.name, entry.layer, AllLayers(0.5f), dumpDir, verbose))
            {
                ++failed;
            }
            else if (!verbose)
            {
                std::printf("  %-22s ok\n", caseName.c_str());
            }
        }
        return failed;
    }
}
