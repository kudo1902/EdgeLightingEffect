#include "modes.h"
#include "config-shapes.h"

#include "buffer-probe.h"
#include "gl-tracker.h"
#include "harness.h"
#include "scenes.h"

#include "animation/animation-recipes.h"
#include "core/edge-lighting.h"
#include "gl/gl-header.h"

#include <algorithm>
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
        static const float STEP = 1.0f / 60.0f;
        /// Frames before the loss: enough for a hue or intensity frame's field
        /// to settle and for the coverage table to be baked and unchanged.
        static const int FRAMES_BEFORE = 4;
        /// Frames compared after: the first goes through every first-frame path.
        static const int FRAMES_AFTER = 4;
        static const int W = FRAME_WIDTH;
        static const int H = FRAME_HEIGHT;

        /// How the loss reaches the library.
        typedef enum class Loss
        {
            LOST_FIRST, ///< OnContextLost with the old context still current, then it dies.
            DEAD_FIRST, ///< The context dies, then OnContextLost with none current.
        } Loss;

        typedef struct SceneCase
        {
            std::string name;
            std::vector<RendererLayer> layers;
            Config config;
            bool animate = false;      ///< An intensity pulse attached to the effect.
            Loss loss = Loss::DEAD_FIRST;
            bool frameWhileLost = false;
            bool twice = false;        ///< Lost / Restored again straight after the first.
            bool destroyedLost = false; ///< The effect is destroyed after the loss, never restored.
            bool configWhileLost = false;    ///< SetConfig with a changed config while the context is lost.
            bool addWhileLost = false;       ///< AddRenderer (both overloads) and Initialize while lost: all refused.
            bool animationWhileLost = false; ///< An animation attached, then SetConfig, while lost.
            bool bystander = false;          ///< A second effect alive across the loss, never told of it.
            bool lateInit = false;           ///< The effect is lost and restored before its Initialize.
        } SceneCase;

        /// One effect with its host-renderer tap and its animation.
        class Rig
        {
        public:
            Rig(const SceneCase &c)
            {
                mEffect = std::make_unique<EdgeLightingEffect>();
                if (!c.lateInit)
                {
                    mEffect->Initialize();
                }
                AddLayers(*mEffect, c.layers);
                // A host's own renderer in the stack: it reads the neon's shared buffer
                // in its Render. It must never be called while the context is lost.
                mTap = std::make_shared<BufferProbe>();
                mEffect->AddRenderer(mTap);
                mEffect->SetConfig(c.config);
                if (c.animate)
                {
                    mAnimation = MakeIntensityPulse(1.0f, 0.4f, 1.0f);
                    mEffect->Attach(mAnimation);
                    mAnimation->Play();
                }
            }

            EdgeLightingEffect &Effect() { return *mEffect; }

            /// An intensity pulse, attached and playing.
            void AttachPulse()
            {
                mAnimation = MakeIntensityPulse(1.0f, 0.4f, 1.0f);
                mEffect->Attach(mAnimation);
                mAnimation->Play();
            }
            const BufferProbe &Tap() const { return *mTap; }
            void Destroy() { mEffect.reset(); }
            bool Alive() const { return mEffect != nullptr; }

            /// The effect at the clock time and animation state of @p other.
            void MatchTimeOf(const Rig &other)
            {
                mEffect->GetClock().SetTime(other.mEffect->GetClock().GetTime());
                if (mAnimation && other.mAnimation)
                {
                    mAnimation->SetElapsed(other.mAnimation->GetElapsed());
                }
            }

        private:
            std::unique_ptr<EdgeLightingEffect> mEffect;
            std::shared_ptr<BufferProbe> mTap;
            AnimationPtr mAnimation;
        };

        Config NeonScene(float scale, float hueRate)
        {
            Config c = BaseConfig();
            c.neon.resolutionScale = scale;
            c.neon.rects[0].hueRotationRate = hueRate;
            // Partial arcs and a segment, so the glow coverage table, its segment table and the
            // arc / segment look-up tables all exist.
            Arc a;
            a.start = 0.02f;
            a.length = 0.30f;
            a.colorStops = {Stop(0.0f, 0.0f, 0.9f, 1.0f), Stop(1.0f, 0.2f, 0.3f, 1.0f)};
            Arc b;
            b.start = 0.55f;
            b.length = 0.25f;
            b.colorStops = {Stop(0.0f, 1.0f, 0.2f, 0.8f), Stop(1.0f, 1.0f, 0.6f, 0.1f)};
            c.neon.rects[0].arcs = {a, b};
            SegmentBoost s;
            s.position = 0.15f;
            s.length = 0.06f;
            s.boost = 2.0f;
            s.colorStops = {Stop(0.0f, 1.0f, 1.0f, 1.0f)};
            SegmentBoost t;
            t.position = 0.65f;
            t.length = 0.05f;
            t.boost = 2.0f;
            t.colorStops = {Stop(0.0f, 1.0f, 0.3f, 0.7f)};
            c.neon.rects[0].segmentBoosts = {s, t};
            return c;
        }

        Config AllLayers(float neonScale)
        {
            Config c = NeonScene(neonScale, 0.0f);
            c.droplets.enable = true;
            c.droplets.speed = 1.0f;
            c.lensFlare.enable = true;
            c.lensFlare.rotationRate = 0.3f;
            c.lensFlare.perimeterPosition = 0.15f;
            c.lensFlare.resolutionScale = 0.5f;
            c.spotlight.enable = true;
            c.spotlight.resolutionScale = 0.5f;
            SpotLight lamp;
            lamp.position = glm::vec2(640.0f, 60.0f);
            lamp.angle = 90.0f;
            c.spotlight.lamps = {lamp};
            c.debug.enable = true;
            c.debug.showWireframe = true;
            c.debug.showGradientLUT = true;
            c.debug.showColorStops = true;
            c.debug.showSharedBuffer = true;
            return c;
        }

        /// The config the edits-while-lost scenes set: the rect resizes and brightens, the flare and the lamps move.
        Config EditedConfig(Config c)
        {
            c.shapes[0].geometry.width = 700.0f;
            c.neon.rects[0].intensity = 1.5f;
            // Not a rate (hue, droplets speed, flare rotation): a rate integrates over time, so an
            // effect that held the old rate for four frames is not a fresh effect at the new one.
            c.lensFlare.perimeterPosition = 0.4f;
            for (SpotLight &lamp : c.spotlight.lamps)
            {
                lamp.angle = 70.0f;
            }
            return c;
        }

        const std::vector<RendererLayer> ALL = {RendererLayer::NEON, RendererLayer::DROPLETS, RendererLayer::LENS_FLARE,
                                                RendererLayer::SPOTLIGHT, RendererLayer::DEBUG};
        const std::vector<RendererLayer> NEON_ONLY = {RendererLayer::NEON};

        std::vector<SceneCase> BuildScenes()
        {
            std::vector<SceneCase> scenes;
            auto add = [&](const char *name, const std::vector<RendererLayer> &layers, const Config &config, bool animate = false) {
                SceneCase c;
                c.name = name;
                c.layers = layers;
                c.config = config;
                c.animate = animate;
                scenes.push_back(c);
                return scenes.size() - 1;
            };

            add("all-layers-s1.0", ALL, AllLayers(1.0f));
            add("all-layers-s0.5", ALL, AllLayers(0.5f));
            add("hue-s1.0", NEON_ONLY, NeonScene(1.0f, 0.5f));
            add("hue-s0.5", NEON_ONLY, NeonScene(0.5f, 0.5f));
            add("intensity-s1.0", NEON_ONLY, NeonScene(1.0f, 0.0f), true);
            add("intensity-s0.5", NEON_ONLY, NeonScene(0.5f, 0.0f), true);
            {
                Config c = NeonScene(0.5f, 0.0f);
                NeonRectConfig second = c.neon.rects[0];
                Shape secondShape = c.shapes[0];
                secondShape.geometry.position = glm::vec2(500.0f, 260.0f);
                secondShape.geometry.width = 400.0f;
                secondShape.geometry.height = 300.0f;
                ToolShapes::AddRectOnShape(c, second, secondShape);
                add("two-rects-s0.5", NEON_ONLY, c);
                c.neon.resolutionScale = 1.0f;
                add("two-rects-s1.0", NEON_ONLY, c);
            }
            {
                Config c = BaseConfig();
                c.neon.enable = false;
                c.lensFlare.enable = true;
                c.lensFlare.rotationRate = 0.3f;
                c.lensFlare.perimeterPosition = 0.15f;
                c.lensFlare.resolutionScale = 0.5f;
                c.spotlight.enable = true;
                c.spotlight.resolutionScale = 0.5f;
                SpotLight lamp;
                lamp.position = glm::vec2(640.0f, 60.0f);
                lamp.angle = 90.0f;
                c.spotlight.lamps = {lamp};
                add("flare-spot-scaled", {RendererLayer::LENS_FLARE, RendererLayer::SPOTLIGHT}, c);
            }
            {
                Config c = NeonScene(0.5f, 0.0f);
                c.debug.enable = true;
                c.debug.showSharedBuffer = true;
                c.debug.showGradientLUT = true;
                c.debug.showColorStops = true;
                add("debug-inset", {RendererLayer::NEON, RendererLayer::DEBUG}, c);
            }

            // The ways of losing it, on a heavy scene each.
            {
                SceneCase c = scenes[0];
                c.name = "lost-first";
                c.loss = Loss::LOST_FIRST;
                scenes.push_back(c);
            }
            {
                SceneCase c = scenes[1];
                c.name = "frame-while-lost";
                c.frameWhileLost = true;
                scenes.push_back(c);
            }
            {
                SceneCase c = scenes[3];
                c.name = "twice-in-a-row";
                c.twice = true;
                scenes.push_back(c);
            }
            {
                SceneCase c = scenes[1];
                c.name = "twice-with-frame-between";
                c.twice = true;
                c.frameWhileLost = true;
                c.loss = Loss::LOST_FIRST;
                scenes.push_back(c);
            }
            {
                SceneCase c = scenes[1];
                c.name = "destroyed-after-loss";
                c.destroyedLost = true;
                scenes.push_back(c);
            }

            // The effect's other entry points while the context is lost.
            {
                SceneCase c = scenes[1];
                c.name = "setconfig-while-lost";
                c.configWhileLost = true;
                scenes.push_back(c);
            }
            {
                SceneCase c = scenes[2];
                c.name = "addrenderer-while-lost";
                c.addWhileLost = true;
                scenes.push_back(c);
            }
            {
                SceneCase c = scenes[1];
                c.name = "animation-while-lost";
                c.animationWhileLost = true;
                c.configWhileLost = true;
                scenes.push_back(c);
            }
            // Two effects alive across the loss; only the first is told.
            {
                SceneCase c = scenes[1];
                c.name = "two-effects-one-told";
                c.bystander = true;
                scenes.push_back(c);
            }
            {
                SceneCase c = scenes[2];
                c.name = "bystander-hue";
                c.bystander = true;
                c.loss = Loss::LOST_FIRST;
                scenes.push_back(c);
            }
            // Lost and restored before the effect was ever initialised.
            {
                SceneCase c = scenes[3];
                c.name = "restore-before-initialize";
                c.lateInit = true;
                scenes.push_back(c);
            }
            return scenes;
        }

        void Drive(Rig &rig)
        {
            rig.Effect().Update(STEP);
        }

        /// Lose the context: the old one dies, the effect is told, in the scene's order.
        void LoseContext(Rig &rig, Loss loss)
        {
            GLTracker::SetPhase(GLTracker::Phase::LOST);
            if (loss == Loss::LOST_FIRST)
            {
                rig.Effect().OnContextLost();
                DestroyContext();
            }
            else
            {
                DestroyContext();
                rig.Effect().OnContextLost();
            }
        }

        /// A new context, current, with its names above every old name.
        bool NewContext(std::string &problem)
        {
            GLTracker::SetPhase(GLTracker::Phase::OFF);
            CreateContext();
            // A fresh context holds none of the old one's state: nothing is bound in it. (The old
            // one left a texture, a buffer and a program bound by its last frame.)
            GLint texture = 0, buffer = 0, program = 0, framebuffer = 0;
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
            glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &buffer);
            glGetIntegerv(GL_CURRENT_PROGRAM, &program);
            glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebuffer);
            if (texture != 0 || buffer != 0 || program != 0 || framebuffer != 0)
            {
                problem = "the new context has objects bound: it is not a fresh one";
                return false;
            }
            GLTracker::BurnNames();
            CheckFootprint("NewContext (after burning names)");
            GLTracker::SetPhase(GLTracker::Phase::NEW);
            return true;
        }

        bool SameFrame(const RGBA &a, const RGBA &b, std::string &why)
        {
            if (a.size() != b.size())
            {
                why = "frame sizes differ";
                return false;
            }
            long diff = 0;
            int worst = 0;
            for (size_t i = 0; i < a.size(); ++i)
            {
                if (a[i] != b[i])
                {
                    ++diff;
                    worst = std::max(worst, std::abs(int(a[i]) - int(b[i])));
                }
            }
            if (diff != 0)
            {
                long litA = 0;
                long litB = 0;
                for (size_t i = 0; i < a.size(); ++i)
                {
                    litA += a[i] != 0 ? 1 : 0;
                    litB += b[i] != 0 ? 1 : 0;
                }
                why = std::to_string(diff) + " channel(s) differ, worst " + std::to_string(worst) + " levels (non-zero channels: " +
                      std::to_string(litA) + " restored, " + std::to_string(litB) + " fresh)";
                return false;
            }
            return true;
        }

        bool SameTap(const BufferProbe &a, const BufferProbe &b, std::string &why)
        {
            if (a.IsReady() != b.IsReady())
            {
                why = std::string("the shared buffer is ") + (a.IsReady() ? "ready" : "not ready") + " after the restore, fresh has it " +
                      (b.IsReady() ? "ready" : "not ready");
                return false;
            }
            if (a.GetTexels() != b.GetTexels() || a.GetData() != b.GetData())
            {
                why = "the neon's shared buffer differs";
                return false;
            }
            return true;
        }

        /// One frame after the restore: the config in force and the size drawn.
        typedef struct AfterFrame
        {
            Config config;
            int width;
            int height;
        } AfterFrame;

        /// The frames compared after the restore: settled frames first, then a config change
        /// (intensity up, a segment appearing), a viewport resize, and a layer switched off and on.
        std::vector<AfterFrame> AfterFrames(const Config &current)
        {
            Config edited = current;
            edited.neon.rects[0].intensity += 0.4f;
            SegmentBoost extra;
            extra.position = 0.4f;
            extra.length = 0.05f;
            extra.boost = 2.0f;
            extra.colorStops = {Stop(0.0f, 0.6f, 1.0f, 0.2f)};
            edited.neon.rects[0].segmentBoosts.push_back(extra);
            Config off = edited;
            off.neon.enable = false;
            std::vector<AfterFrame> frames;
            for (int i = 0; i < FRAMES_AFTER; ++i)
            {
                frames.push_back({current, W, H});
            }
            frames.push_back({edited, W, H});
            frames.push_back({edited, 960, 540});
            frames.push_back({off, 960, 540});
            frames.push_back({edited, W, H});
            return frames;
        }

        bool RunScene(const SceneCase &c, bool verbose)
        {
            GLTracker::SetPhase(GLTracker::Phase::OLD);
            GLTracker::ResetCounts();
            ResetPeakFootprint();
            std::string failure;
            bool ok = true;
            auto fail = [&](const std::string &what) {
                failure += (failure.empty() ? "" : " | ") + what;
                ok = false;
            };

            std::unique_ptr<Rig> lost = std::make_unique<Rig>(c);
            std::unique_ptr<Rig> other = c.bystander ? std::make_unique<Rig>(c) : nullptr;
            for (int i = 0; i < FRAMES_BEFORE && !c.lateInit; ++i)
            {
                Drive(*lost);
                RenderOnce(lost->Effect(), W, H);
                if (other)
                {
                    Drive(*other);
                    RenderOnce(other->Effect(), W, H);
                }
            }

            const Config current = c.configWhileLost ? EditedConfig(c.config) : c.config;
            // What a host does to an effect that is lost: set a config, attach an animation. The
            // reference gets the same edits once it exists.
            auto editLost = [&](Rig &rig) {
                if (c.animationWhileLost)
                {
                    rig.AttachPulse();
                }
                if (c.configWhileLost)
                {
                    rig.Effect().SetConfig(current);
                }
            };

            const int losses = c.twice ? 2 : 1;
            for (int n = 0; n < losses; ++n)
            {
                LoseContext(*lost, c.loss);
                if (c.frameWhileLost)
                {
                    // A host that keeps ticking: neither call may touch GL, whichever Render it uses.
                    lost->Effect().Update(STEP);
                    lost->Effect().Render(W, H);
                    lost->Effect().Render(0u, glm::ivec2(0), glm::ivec2(W, H));
                }
                if (n == 0)
                {
                    editLost(*lost);
                }
                if (c.addWhileLost)
                {
                    const size_t before = lost->Effect().GetLayerOrder().size();
                    if (lost->Effect().AddRenderer(RendererLayer::DROPLETS))
                    {
                        fail("AddRenderer(id) was accepted while the context was lost");
                    }
                    lost->Effect().AddRenderer(std::make_shared<BufferProbe>());
                    if (lost->Effect().Initialize())
                    {
                        fail("Initialize was accepted while the context was lost");
                    }
                    if (lost->Effect().GetLayerOrder().size() != before)
                    {
                        fail("a renderer was added while the context was lost");
                    }
                }
                std::string problem;
                if (c.destroyedLost && n == losses - 1)
                {
                    break;
                }
                if (!NewContext(problem))
                {
                    fail(problem);
                }
                if (!lost->Effect().OnContextRestored())
                {
                    fail("OnContextRestored returned false");
                }
            }
            if (c.lateInit)
            {
                if (lost->Tap().GetInitializeCalls() != 0)
                {
                    fail("OnContextRestored initialised a renderer of an effect that was never initialised");
                }
                if (!lost->Effect().Initialize())
                {
                    fail("Initialize after the restore failed");
                }
            }

            if (c.destroyedLost)
            {
                // The effect is destroyed with the old context gone and a new one current: an
                // effect already living there must not feel it.
                std::string problem;
                if (!NewContext(problem))
                {
                    fail(problem);
                }
                // Two effects live in the new context and are driven alike: the lost one's
                // destruction must leave both drawing the same frames.
                Rig fresh(c);
                Rig control(c);
                Drive(fresh);
                Drive(control);
                RenderOnce(fresh.Effect(), W, H);
                RenderOnce(control.Effect(), W, H);
                GLTracker::SetPhase(GLTracker::Phase::LOST);
                lost->Destroy();
                GLTracker::SetPhase(GLTracker::Phase::NEW);
                for (int i = 0; i < FRAMES_AFTER && ok; ++i)
                {
                    Drive(fresh);
                    Drive(control);
                    const RGBA a = RenderOnce(fresh.Effect(), W, H);
                    const RGBA b = RenderOnce(control.Effect(), W, H);
                    std::string why;
                    if (!SameFrame(a, b, why))
                    {
                        fail("an effect living in the new context drew differently after the lost one was destroyed: " + why);
                    }
                }
            }
            else
            {
                // The reference: a fresh effect in the new context at the restored effect's clock
                // time and animation state, with the same edits.
                Rig fresh(c);
                if (c.lateInit)
                {
                    fresh.Effect().Initialize();
                }
                editLost(fresh);
                fresh.MatchTimeOf(*lost);
                Config applied = current;
                int index = 0;
                for (const AfterFrame &frame : AfterFrames(current))
                {
                    ++index;
                    if (!ok)
                    {
                        break;
                    }
                    if (!(frame.config == applied))
                    {
                        lost->Effect().SetConfig(frame.config);
                        fresh.Effect().SetConfig(frame.config);
                        if (other)
                        {
                            other->Effect().SetConfig(frame.config);
                        }
                        applied = frame.config;
                    }
                    Drive(*lost);
                    Drive(fresh);
                    const RGBA a = RenderOnce(lost->Effect(), frame.width, frame.height);
                    const RGBA b = RenderOnce(fresh.Effect(), frame.width, frame.height);
                    std::string why;
                    const std::string at = "frame " + std::to_string(index) + " after the restore";
                    if (!SameFrame(a, b, why))
                    {
                        fail(at + " differs from a fresh effect's: " + why);
                    }
                    else if (!SameTap(lost->Tap(), fresh.Tap(), why))
                    {
                        fail(at + ": " + why);
                    }
                    if (other)
                    {
                        Drive(*other);
                        const RGBA o = RenderOnce(other->Effect(), frame.width, frame.height);
                        if (!SameFrame(o, b, why))
                        {
                            fail(at + ", the effect that was never told, differs from a fresh effect's: " + why);
                        }
                    }
                }
                if (c.lateInit && lost->Tap().GetInitializeCalls() != 1)
                {
                    fail("a renderer was initialised " + std::to_string(lost->Tap().GetInitializeCalls()) + " times, not once");
                }
                lost->Destroy();
                if (other)
                {
                    other->Destroy();
                }
            }

            const GLTracker::Report report = GLTracker::GetReport();
            if (!report.Ok())
            {
                fail(report.Describe());
            }
            GLTracker::SetPhase(GLTracker::Phase::OFF);

            std::printf("[%s] %s (peak footprint %zu MB)%s\n", ok ? "ok" : "FAIL", c.name.c_str(), PeakFootprintMB(),
                        (!ok || verbose) ? (std::string(": ") + (ok ? report.Describe() : failure)).c_str() : "");
            return ok;
        }
    } // namespace

    /// `neon-scale-check context-loss [--only SCENE] [--verbose]`: a host whose GL
    /// context was lost, or destroyed and recreated, calls
    /// `EdgeLightingEffect::OnContextLost()` with no context current (or a dead
    /// one) and `OnContextRestored()` with the new one current. The frames after
    /// that must be exactly what a FRESH effect, created in the new context with
    /// the same config and clock time, draws.
    ///
    /// Per scene (a layer set and its config) and per way of losing the context:
    ///   - frames of the effect before the loss;
    ///   - OnContextLost with the context still current / already destroyed;
    ///   - optionally a frame (Update, Render both overloads) drawn while lost,
    ///     which must make no GL call;
    ///   - a new context, its names burned past the old context's (so a stale
    ///     number can never be a live name), OnContextRestored;
    ///   - the same again, when the scene loses it twice in a row;
    ///   - then frames of the restored effect against frames of a fresh effect
    ///     (and the neon's shared buffer through a host renderer's tap), byte
    ///     for byte.
    /// Through the whole run gl-tracker.h fails the scene on
    ///   (a) any glDelete* between OnContextLost and OnContextRestored;
    ///   (b) after the restore, a glDelete* of a name the new context never made;
    ///   (c) any GL call at all between OnContextLost and OnContextRestored
    ///       (what that covers is stated in gl-tracker.h).
    /// One scene destroys the effect after OnContextLost and never restores it:
    /// its destructor must make no GL call, and an effect living in the new
    /// context must be untouched by it.
    /// Returns the process exit code: non-zero on any failure.
    int ContextLossCheck(int argc, char **argv)
    {
        std::string only;
        bool verbose = false;
        for (int i = 2; i < argc; ++i)
        {
            if (std::strcmp(argv[i], "--only") == 0 && i + 1 < argc)
            {
                only = argv[++i];
            }
            else if (std::strcmp(argv[i], "--max-footprint-mb") == 0 && i + 1 < argc)
            {
                SetFootprintLimitMB(static_cast<size_t>(std::strtoull(argv[++i], nullptr, 10)));
            }
            else if (std::strcmp(argv[i], "--verbose") == 0)
            {
                verbose = true;
            }
            else
            {
                std::fprintf(stderr, "neon-scale-check context-loss: unknown argument '%s'\n", argv[i]);
                return 2;
            }
        }

        GLSession session;
        GLTracker::Install();

        int failed = 0;
        int ran = 0;
        for (const SceneCase &c : BuildScenes())
        {
            if (!only.empty() && c.name != only)
            {
                continue;
            }
            ++ran;
            if (!RunScene(c, verbose))
            {
                ++failed;
            }
        }
        if (ran == 0)
        {
            std::fprintf(stderr, "neon-scale-check context-loss: no scene named '%s'\n", only.c_str());
            return 2;
        }
        std::printf("context-loss: %d scene(s), %d failed\n", ran, failed);
        return failed == 0 ? 0 : 1;
    }
}
