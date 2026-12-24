#include "sequence.h"

#include "harness.h"
#include "scenes.h"
#include "buffer-probe.h"
#include "config-shapes.h"

#include "pass-recorder.h"

#include "buffer/shared-buffer-registry.h"
#include "buffer/shared-buffer.h"
#include "gl/gl-header.h"
#include "renderer/base-renderer.h"
#include "renderer/neon/neon-renderer.h"
#include "gl/capture-util.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace NeonScaleCheck
{
    namespace
    {
        /// FNV-1a 64, the same hash `presets` uses for a frame.
        const uint64_t FNV_OFFSET = 1469598103934665603ULL;
        const uint64_t FNV_PRIME = 1099511628211ULL;

        void HashBytes(uint64_t &h, const void *data, size_t size)
        {
            const unsigned char *p = static_cast<const unsigned char *>(data);
            for (size_t i = 0; i < size; ++i)
            {
                h ^= p[i];
                h *= FNV_PRIME;
            }
        }
        /// `normal` against `forced`, in 8-bit levels, on any channel of the
        /// frame or of the shared buffer: the held gather region reads within
        /// 1 level (I55), and each field's composite within 1 (I46, I52) - the
        /// two can meet on one pixel.
        const int NORMAL_TOLERANCE = 2;

        /// On a frame whose intensity moved: the fields keep their bake and
        /// composite it scaled by I / I0 (I56), up to 2 levels off on the
        /// default look and 6 at bloom 1.5 - the generator's ceiling.
        const int INTENSITY_TOLERANCE = 6;

        /// Failures listed per run before the rest are only counted.
        const int REPORT_LIMIT = 12;

        const float DT = 1.0f / 60.0f;

        /// The frames the sequences draw into: the page's, two smaller ones of
        /// other aspects, and an odd size, so a resize changes the reduced
        /// buffer's texel count by a fraction.
        const int VIEWPORTS[][2] = {{1280, 720}, {960, 540}, {800, 600}, {1023, 577}};
        const int VIEWPORT_COUNT = 4;

        /// Uniform floats from mt19937's raw 32 bits, as `partition` draws
        /// them: a seed names the same sequences on every platform.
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

            bool Chance(float p) { return Uniform(0.0f, 1.0f) < p; }

        private:
            std::mt19937 mEngine;
        };

        /// One frame of a sequence: the config, the frame it is drawn into,
        /// and what changed on it.
        typedef struct Step
        {
            Config config;
            glm::ivec2 viewport{0};
            std::string events;
            bool intensityMoved = false;
            /// NeonBypass shortcut bits (GLOW_HOLE, CORNER_SKIP, ...) the
            /// "normal" run is switched to on this frame: a verification
            /// toggle mid-sequence, which a scripted case uses to see that a
            /// geometry built under one setting is never reused under another.
            /// The other runs keep theirs (the shortcuts move a pixel by a
            /// level, which only "normal"'s bound allows).
            uint32_t shortcutBypass = 0;
        } Step;

        /// A config animated by one field over a stretch of frames.
        typedef struct Anim
        {
            int frames = 0; ///< Left to run; 0 when idle.
            float rate = 0.0f;
            int index = 0;
            glm::vec2 velocity{0.0f};
        } Anim;

#ifdef NEON_SCALE_CHECK_INSTANCES
        /// The extra neon rects of a sequence (rects 1.. of NeonConfig::rects), moved by a
        /// random process of their own - seeded apart from the first rect's, so
        /// a run with no extras draws the sequences it always drew. Most frames
        /// move ONE of the rects (the first's generator holds on its own
        /// stretches), so a frame where only a later rect moved is common: the
        /// case the per-rect skips exist for. It also adds, removes and
        /// reorders rects and switches them on and off.
        class ExtraRects
        {
        public:
            /// An extra rect and the shape it is drawn on (E1: the outline and the
            /// one-sided cut are the shape's), moved together.
            typedef struct Extra
            {
                NeonRectConfig rect;
                ToolShapes::ShapeData shape;
            } Extra;

            ExtraRects(uint32_t seed, int maxExtras, int initial)
                : mRng(seed * 2654435761u + 0x9e37u)
                , mMax(maxExtras)
            {
                for (int i = 0; i < initial && i < mMax; ++i)
                {
                    mExtras.push_back(randomRect(glm::ivec2(1280, 720), float(i)));
                }
            }

            /// One frame's change, written to @p out. @p intensityMoved is set
            /// when any extra's intensity changed.
            void Advance(const glm::ivec2 &viewport, Config &config,
                         std::string &events, bool &intensityMoved)
            {
                if (mMax == 0)
                {
                    return;
                }
                if (mHold > 0)
                {
                    --mHold;
                }
                else
                {
                    step(viewport, events, intensityMoved);
                    if (mRng.Chance(0.2f))
                    {
                        mHold = 1 + int(mRng.Pick(5));
                    }
                }
                // The group is the first rect (kept) and then the extras.
                config.neon.rects.resize(1);
                ToolShapes::TruncateShapes(config, 1);
                for (const Extra &extra : mExtras)
                {
                    ToolShapes::AddRectOnShape(config, extra.rect, extra.shape);
                }
            }

            size_t Count() const { return mExtras.size(); }

        private:
            static void note(std::string &events, const std::string &what)
            {
                events += (events.empty() ? "" : " ") + what;
            }

            Extra randomRect(const glm::ivec2 &viewport, float salt)
            {
                Config c = BaseConfig();
                const int sceneCount = int(sizeof(SCENES) / sizeof(SCENES[0]));
                SCENES[mRng.Pick(uint32_t(sceneCount))].apply(c);
                c.neon.rects[0].bloomStrength = std::min(c.neon.rects[0].bloomStrength, 1.5f);
                c.neon.rects[0].hueRotationRate = mRng.Chance(0.4f) ? 0.4f : 0.0f;
                RectGeometry &g = ToolShapes::Sh(c, 0).geometry;
                g.width = std::floor(mRng.Uniform(0.15f, 0.8f) * float(viewport.x));
                g.height = std::floor(mRng.Uniform(0.15f, 0.8f) * float(viewport.y));
                g.position.x = std::floor(mRng.Uniform(0.0f, float(viewport.x)) - g.width * 0.5f + salt);
                g.position.y = std::floor(mRng.Uniform(0.0f, float(viewport.y)) - g.height * 0.5f);
                g.cornerRadius = mRng.Chance(0.2f) ? 0.0f : mRng.Uniform(0.0f, 0.5f) * std::min(g.width, g.height);
                if (mRng.Chance(0.4f))
                {
                    Arc a;
                    a.start = mRng.Uniform(0.0f, 1.0f);
                    a.length = mRng.Uniform(0.1f, 0.6f);
                    c.neon.rects[0].arcs = {a};
                }
                if (mRng.Chance(0.3f))
                {
                    SegmentBoost sb;
                    sb.position = mRng.Uniform(0.0f, 1.0f);
                    sb.length = mRng.Uniform(0.03f, 0.2f);
                    sb.boost = mRng.Uniform(0.5f, 2.0f);
                    c.neon.rects[0].segmentBoosts = {sb};
                }
                return Extra{c.neon.rects[0], ToolShapes::ShapeAt(c, 0)};
            }

            void step(const glm::ivec2 &viewport, std::string &events, bool &intensityMoved)
            {
                // Structure: add, remove, reorder.
                if (int(mExtras.size()) < mMax && mRng.Chance(0.04f))
                {
                    mExtras.insert(mExtras.begin() + long(mRng.Pick(uint32_t(mExtras.size()) + 1)),
                                   randomRect(viewport, 0.0f));
                    note(events, "x-add");
                }
                if (!mExtras.empty() && mRng.Chance(0.03f))
                {
                    mExtras.erase(mExtras.begin() + long(mRng.Pick(uint32_t(mExtras.size()))));
                    note(events, "x-remove");
                }
                if (mExtras.size() > 1 && mRng.Chance(0.04f))
                {
                    const size_t i = mRng.Pick(uint32_t(mExtras.size() - 1));
                    std::swap(mExtras[i], mExtras[i + 1]);
                    note(events, "x-reorder");
                }
                // One extra moves most frames.
                if (mExtras.empty())
                {
                    return;
                }
                Extra &extra = mExtras[mRng.Pick(uint32_t(mExtras.size()))];
                NeonRectConfig &r = extra.rect;
                const uint32_t what = mRng.Pick(12);
                switch (what)
                {
                    case 0:
                    case 1:
                    {
                        extra.shape.geometry.position += glm::vec2(mRng.Uniform(-9.0f, 9.0f), mRng.Uniform(-9.0f, 9.0f));
                        note(events, "x-move");
                        break;
                    }
                    case 2:
                    {
                        // A jump of hundreds of px: the rect's region on the viewport grid moves
                        // (and, past the viewport's edge, changes size), so the instance's own
                        // reduced buffer is re-laid out and possibly reallocated (step 4).
                        extra.shape.geometry.position += glm::vec2(mRng.Uniform(-500.0f, 500.0f), mRng.Uniform(-300.0f, 300.0f));
                        note(events, "x-jump");
                        break;
                    }
                    case 3:
                    {
                        extra.shape.geometry.width = std::min(std::max(extra.shape.geometry.width + mRng.Uniform(-14.0f, 14.0f), 24.0f),
                                                    float(viewport.x));
                        note(events, "x-size");
                        break;
                    }
                    case 4:
                    {
                        if (r.arcs.empty())
                        {
                            r.arcs = {Arc{}};
                        }
                        Arc &a = r.arcs[0];
                        a.length = std::min(std::max(a.length + mRng.Uniform(-0.05f, 0.05f), 0.0f), 1.0f);
                        note(events, "x-arc");
                        break;
                    }
                    case 5:
                    {
                        const float before = r.intensity;
                        r.intensity = std::min(std::max(before + mRng.Uniform(-0.2f, 0.2f), 0.2f), 3.0f);
                        intensityMoved = intensityMoved || r.intensity != before;
                        note(events, "x-intensity");
                        break;
                    }
                    case 6:
                    {
                        r.hueRotationRate = r.hueRotationRate != 0.0f ? 0.0f : 0.5f;
                        note(events, "x-hue");
                        break;
                    }
                    case 7:
                    {
                        r.enable = !r.enable;
                        note(events, r.enable ? "x-enable" : "x-disable");
                        break;
                    }
                    case 8:
                    {
                        // ALL on any rect: honoured only on the backmost
                        // enabled one (D8), so toggling it moves the demotion.
                        r.opaqueMode = r.opaqueMode == OpaqueMode::ALL ? OpaqueMode::NONE : OpaqueMode::ALL;
                        r.opaqueColor = glm::vec4(0.05f, 0.06f, 0.1f, 1.0f);
                        note(events, "x-all");
                        break;
                    }
                    case 9:
                    {
                        extra.shape.glowSide = GlowSide(mRng.Pick(3));
                        r.outsideCutoff = Cutoff{mRng.Chance(0.5f), mRng.Uniform(2.0f, 40.0f), mRng.Uniform(0.0f, 8.0f)};
                        note(events, "x-side");
                        break;
                    }
                    case 10:
                    {
                        if (r.segmentBoosts.empty())
                        {
                            SegmentBoost sb;
                            sb.position = mRng.Uniform(0.0f, 1.0f);
                            sb.length = mRng.Uniform(0.03f, 0.2f);
                            sb.boost = mRng.Uniform(0.5f, 2.0f);
                            r.segmentBoosts = {sb};
                        }
                        else
                        {
                            r.segmentBoosts[0].position =
                                wrapUnit(r.segmentBoosts[0].position + mRng.Uniform(0.0f, 0.05f));
                        }
                        note(events, "x-segment");
                        break;
                    }
                    default:
                    {
                        r.glowRadius = mRng.Uniform(1.0f, 30.0f);
                        r.bloomStrength = mRng.Uniform(0.0f, 1.2f);
                        note(events, "x-glow");
                        break;
                    }
                }
            }

            static float wrapUnit(float x) { return x - std::floor(x); }

            Random mRng;
            int mMax;
            int mHold = 0;
            std::vector<Extra> mExtras;
        };
#else
        /// A library from before the per-rect group has one rect only.
        const int MAX_NEON_RECTS = 1;

        class ExtraRects
        {
        public:
            ExtraRects(uint32_t, int, int) {}
        };
#endif

        /// The random config sequence. Every frame either holds (a stretch of
        /// 1-6 unchanged frames, where the renderer's skips take over), or
        /// steps the animations running and maybe starts one, plus at most a
        /// few discrete changes.
        class SequenceGenerator
        {
        public:
            SequenceGenerator(uint32_t seed, int maxExtras, int initialExtras)
                : mRng(seed)
                , mExtras(seed, maxExtras, initialExtras)
            {
                mConfig = BaseConfig();
                const int sceneCount = int(sizeof(SCENES) / sizeof(SCENES[0]));
                SCENES[mRng.Pick(uint32_t(sceneCount))].apply(mConfig);
                pickViewport();
                mConfig.neon.resolutionScale = SCALES[mRng.Pick(SCALE_COUNT)];
                mConfig.neon.rects[0].hueRotationRate = mRng.Chance(0.5f) ? 0.5f : 0.0f;
                // Keep the scene's bloom inside what INTENSITY_TOLERANCE covers.
                mConfig.neon.rects[0].bloomStrength = std::min(mConfig.neon.rects[0].bloomStrength, 1.5f);
                randomRect();
                if (mRng.Chance(0.5f))
                {
                    randomArcs();
                }
                if (mRng.Chance(0.4f))
                {
                    addSegment();
                }
            }

            Step Next()
            {
                Step step;
                const float intensityBefore = mConfig.neon.rects[0].intensity;
                if (mHold > 0)
                {
                    --mHold;
                    step.events = "hold";
                }
                else
                {
                    advance(step.events);
                    if (mRng.Chance(0.15f))
                    {
                        mHold = 1 + int(mRng.Pick(6));
                    }
                }
                step.config = mConfig;
                step.viewport = mViewport;
                step.intensityMoved = mConfig.neon.rects[0].intensity != intensityBefore;
                // The extras, from their own process: appended to the events so a
                // failure names what moved.
#ifdef NEON_SCALE_CHECK_INSTANCES
                mExtras.Advance(mViewport, step.config, step.events, step.intensityMoved);
#endif
                return step;
            }

        private:
            void note(std::string &events, const char *what)
            {
                if (!events.empty())
                {
                    events += ' ';
                }
                events += what;
            }

            static float wrap(float x) { return x - std::floor(x); }

            void pickViewport()
            {
                const int *v = VIEWPORTS[mRng.Pick(VIEWPORT_COUNT)];
                mViewport = glm::ivec2(v[0], v[1]);
            }

            /// A rect of 10-85% of the frame on each axis, anywhere that keeps
            /// its centre in the frame - so its glow is often cut by the edge.
            void randomRect()
            {
                RectGeometry &g = ToolShapes::Sh(mConfig, 0).geometry;
                g.width = std::floor(mRng.Uniform(0.1f, 0.85f) * float(mViewport.x));
                g.height = std::floor(mRng.Uniform(0.1f, 0.85f) * float(mViewport.y));
                g.position.x = std::floor(mRng.Uniform(0.0f, float(mViewport.x)) - g.width * 0.5f);
                g.position.y = std::floor(mRng.Uniform(0.0f, float(mViewport.y)) - g.height * 0.5f);
                g.cornerRadius = mRng.Chance(0.2f) ? 0.0f : mRng.Uniform(0.0f, 0.5f) * std::min(g.width, g.height);
            }

            ColorStop randomStop(float position)
            {
                // Now and then a stop below full alpha: the ring is then not
                // opaque, which shuts the fields and the uniform-ring shortcut.
                const float alpha = mRng.Chance(0.15f) ? mRng.Uniform(0.3f, 1.0f) : 1.0f;
                return ColorStop{position, glm::vec4(mRng.Uniform(0.0f, 1.0f), mRng.Uniform(0.0f, 1.0f),
                                                     mRng.Uniform(0.0f, 1.0f), alpha)};
            }

            std::vector<ColorStop> randomStops()
            {
                std::vector<ColorStop> stops;
                const int count = 1 + int(mRng.Pick(4));
                for (int i = 0; i < count; ++i)
                {
                    stops.push_back(randomStop(float(i) / float(count)));
                }
                return stops;
            }

            void randomArcs()
            {
                mConfig.neon.rects[0].arcs.clear();
                const int count = 1 + int(mRng.Pick(4));
                for (int i = 0; i < count; ++i)
                {
                    Arc arc;
                    arc.start = mRng.Uniform(0.0f, 1.0f);
                    arc.length = mRng.Uniform(0.05f, 0.6f);
                    arc.intensity = mRng.Uniform(0.4f, 1.6f);
                    if (mRng.Chance(0.3f))
                    {
                        arc.colorStops = randomStops();
                    }
                    mConfig.neon.rects[0].arcs.push_back(arc);
                }
            }

            void addSegment()
            {
                if (mConfig.neon.rects[0].segmentBoosts.size() >= 4)
                {
                    return;
                }
                SegmentBoost s;
                s.position = mRng.Uniform(0.0f, 1.0f);
                s.length = mRng.Uniform(0.02f, 0.3f);
                s.boost = mRng.Uniform(0.3f, 2.0f);
                if (mRng.Chance(0.3f))
                {
                    s.colorStops = randomStops();
                }
                mConfig.neon.rects[0].segmentBoosts.push_back(s);
            }

            void startAnims(std::string &events)
            {
                NeonRectConfig &n = mConfig.neon.rects[0];
                auto start = [&](Anim &a, float rateLo, float rateHi)
                {
                    a.frames = 3 + int(mRng.Pick(28));
                    a.rate = mRng.Uniform(rateLo, rateHi) * (mRng.Chance(0.5f) ? -1.0f : 1.0f);
                };
                if (mArc.frames == 0 && !n.arcs.empty() && mRng.Chance(0.1f))
                {
                    start(mArc, 0.002f, 0.03f);
                    mArc.index = int(mRng.Pick(uint32_t(n.arcs.size())));
                    note(events, "arc-anim");
                }
                if (mSegment.frames == 0 && !n.segmentBoosts.empty() && mRng.Chance(0.1f))
                {
                    start(mSegment, 0.002f, 0.03f);
                    mSegment.index = int(mRng.Pick(uint32_t(n.segmentBoosts.size())));
                    note(events, "segment-anim");
                }
                if (mIntensity.frames == 0 && mRng.Chance(0.08f))
                {
                    start(mIntensity, 0.005f, 0.08f);
                    note(events, "intensity-anim");
                }
                if (mMove.frames == 0 && mRng.Chance(0.06f))
                {
                    start(mMove, 0.0f, 0.0f);
                    mMove.velocity = glm::vec2(mRng.Uniform(-12.0f, 12.0f), mRng.Uniform(-12.0f, 12.0f));
                    // Whole and fractional px both: a fraction moves every
                    // edge off the pixel grid.
                    if (mRng.Chance(0.5f))
                    {
                        mMove.velocity = glm::floor(mMove.velocity);
                    }
                    note(events, "move-anim");
                }
                if (mSize.frames == 0 && mRng.Chance(0.06f))
                {
                    start(mSize, 0.5f, 10.0f);
                    note(events, "size-anim");
                }
                if (mBloom.frames == 0 && mRng.Chance(0.05f))
                {
                    start(mBloom, 0.01f, 0.08f);
                    note(events, "bloom-anim");
                }
                if (mGlow.frames == 0 && mRng.Chance(0.05f))
                {
                    start(mGlow, 0.1f, 2.0f);
                    note(events, "glow-anim");
                }
            }

            void stepAnims()
            {
                NeonRectConfig &n = mConfig.neon.rects[0];
                RectGeometry &g = ToolShapes::Sh(mConfig, 0).geometry;
                if (mArc.frames > 0 && mArc.index < int(n.arcs.size()))
                {
                    Arc &a = n.arcs[size_t(mArc.index)];
                    if (mArc.index % 2 == 0)
                    {
                        a.length = std::min(std::max(a.length + mArc.rate, 0.0f), 1.0f);
                    }
                    else
                    {
                        a.start = wrap(a.start + mArc.rate);
                    }
                }
                if (mSegment.frames > 0 && mSegment.index < int(n.segmentBoosts.size()))
                {
                    SegmentBoost &s = n.segmentBoosts[size_t(mSegment.index)];
                    s.position = wrap(s.position + mSegment.rate);
                    if (mSegment.index % 2 == 1)
                    {
                        s.length = std::min(std::max(s.length + mSegment.rate * 0.5f, 0.01f), 0.4f);
                    }
                }
                if (mIntensity.frames > 0)
                {
                    n.intensity = std::min(std::max(n.intensity + mIntensity.rate, 0.2f), 3.0f);
                }
                if (mMove.frames > 0)
                {
                    g.position += mMove.velocity;
                }
                if (mSize.frames > 0)
                {
                    g.width = std::min(std::max(g.width + mSize.rate, 24.0f), float(mViewport.x));
                    g.height = std::min(std::max(g.height + mSize.rate * 0.6f, 16.0f), float(mViewport.y));
                }
                if (mBloom.frames > 0)
                {
                    n.bloomStrength = std::min(std::max(n.bloomStrength + mBloom.rate, 0.0f), 1.5f);
                }
                if (mGlow.frames > 0)
                {
                    n.glowRadius = std::min(std::max(n.glowRadius + mGlow.rate, 0.5f), 40.0f);
                }
                for (Anim *a : {&mArc, &mSegment, &mIntensity, &mMove, &mSize, &mBloom, &mGlow})
                {
                    a->frames = std::max(a->frames - 1, 0);
                }
            }

            /// The discrete changes: each at its own small chance.
            void discrete(std::string &events)
            {
                NeonRectConfig &n = mConfig.neon.rects[0];
                RectGeometry &g = ToolShapes::Sh(mConfig, 0).geometry;
                if (mRng.Chance(0.05f))
                {
                    n.hueRotationRate = n.hueRotationRate != 0.0f ? 0.0f : (mRng.Chance(0.5f) ? 0.5f : -0.3f);
                    note(events, n.hueRotationRate != 0.0f ? "hue-on" : "hue-off");
                }
                if (mRng.Chance(0.04f))
                {
                    mConfig.neon.resolutionScale = SCALES[mRng.Pick(SCALE_COUNT)];
                    note(events, "scale");
                }
                if (mRng.Chance(0.03f))
                {
                    pickViewport();
                    note(events, "viewport");
                }
                if (mRng.Chance(0.025f))
                {
                    n.enable = !n.enable;
                    note(events, n.enable ? "enable" : "disable");
                }
                if (!n.enable && mRng.Chance(0.3f))
                {
                    n.enable = true;
                    note(events, "enable");
                }
                if (mRng.Chance(0.02f) || (mConfig.debug.opaqueOnly && mRng.Chance(0.3f)))
                {
                    mConfig.debug.opaqueOnly = !mConfig.debug.opaqueOnly;
                    note(events, "opaque-only");
                }
                if (mRng.Chance(0.03f))
                {
                    ToolShapes::Sh(mConfig, 0).glowSide = GlowSide(mRng.Pick(3));
                    note(events, "glow-side");
                }
                if (mRng.Chance(0.03f))
                {
                    n.insideCutoff = Cutoff{mRng.Chance(0.6f), mRng.Uniform(2.0f, 60.0f), mRng.Uniform(0.0f, 16.0f)};
                    note(events, "inside-cutoff");
                }
                if (mRng.Chance(0.03f))
                {
                    n.outsideCutoff = Cutoff{mRng.Chance(0.6f), mRng.Uniform(2.0f, 60.0f), mRng.Uniform(0.0f, 16.0f)};
                    note(events, "outside-cutoff");
                }
                if (mRng.Chance(0.02f))
                {
                    n.opaqueMode = OpaqueMode(mRng.Pick(5));
                    n.opaqueInsideCutoff = Cutoff{mRng.Chance(0.5f), mRng.Uniform(0.0f, 40.0f), mRng.Uniform(0.0f, 8.0f)};
                    n.opaqueOutsideCutoff = Cutoff{mRng.Chance(0.5f), mRng.Uniform(0.0f, 40.0f), mRng.Uniform(0.0f, 8.0f)};
                    note(events, "opaque-mode");
                }
                if (mRng.Chance(0.03f))
                {
                    n.colorStops = randomStops();
                    note(events, "color-stops");
                }
                if (mRng.Chance(0.015f))
                {
                    n.colorTransitionDuration = n.colorTransitionDuration > 0.0f ? 0.0f : 0.25f;
                    note(events, "transition");
                }
                if (mRng.Chance(0.015f))
                {
                    n.blendSpace = BlendSpace(mRng.Pick(3));
                    note(events, "blend-space");
                }
                if (mRng.Chance(0.03f))
                {
                    const uint32_t kind = mRng.Pick(4);
                    if (kind == 0)
                    {
                        randomArcs();
                    }
                    else if (kind == 1 && !n.arcs.empty())
                    {
                        n.arcs.erase(n.arcs.begin() + long(mRng.Pick(uint32_t(n.arcs.size()))));
                    }
                    else if (kind == 2)
                    {
                        n.arcs = {Arc{}}; // the default: one arc, the whole ring
                    }
                    else if (!n.arcs.empty())
                    {
                        n.arcs[mRng.Pick(uint32_t(n.arcs.size()))].intensity = mRng.Uniform(0.3f, 2.0f);
                    }
                    note(events, "arcs");
                }
                if (mRng.Chance(0.035f))
                {
                    if (n.segmentBoosts.empty() || mRng.Chance(0.6f))
                    {
                        addSegment();
                    }
                    else
                    {
                        n.segmentBoosts.erase(n.segmentBoosts.begin() +
                                              long(mRng.Pick(uint32_t(n.segmentBoosts.size()))));
                    }
                    note(events, "segments");
                }
                if (mRng.Chance(0.015f))
                {
                    // The preserved-pool event: the pool is gone (B6c), so the event
                    // only DRAWS, the same random numbers as before, so every other
                    // event of every sequence is unchanged and digests taken across
                    // the B6 commits compare. mShadowPreserved stands in for the
                    // pool's size, which decides whether the second draw is made.
                    const bool add = mShadowPreserved == 0 || mRng.Chance(0.5f);
                    if (add)
                    {
                        mRng.Uniform(0.0f, 1.0f);
                        mRng.Uniform(0.02f, 0.2f);
                        mRng.Uniform(0.3f, 1.5f);
                        ++mShadowPreserved;
                    }
                    else
                    {
                        --mShadowPreserved;
                    }
                    note(events, "preserved");
                }
                // One field per change from here on, as far as it goes: a gate
                // that misses one field is hidden on any frame another field
                // it does read moved with it.
                if (mRng.Chance(0.02f))
                {
                    n.lineWidth = mRng.Uniform(0.75f, 10.0f);
                    note(events, "line-width");
                }
                if (mRng.Chance(0.02f))
                {
                    n.filamentFalloff = mRng.Uniform(0.5f, 3.0f);
                    note(events, "filament-falloff");
                }
                if (mRng.Chance(0.015f))
                {
                    ToolShapes::Sh(mConfig, 0).glowSideSoftness = mRng.Chance(0.3f) ? 0.0f : mRng.Uniform(0.5f, 8.0f);
                    note(events, "side-softness");
                }
                if (mRng.Chance(0.015f))
                {
                    Cutoff &cut = mRng.Chance(0.5f) ? n.insideCutoff : n.outsideCutoff;
                    if (mRng.Chance(0.5f))
                    {
                        cut.size = mRng.Uniform(2.0f, 60.0f);
                    }
                    else
                    {
                        cut.softness = mRng.Uniform(0.0f, 16.0f);
                    }
                    note(events, "cutoff-field");
                }
                if (mRng.Chance(0.015f))
                {
                    Cutoff &cut = mRng.Chance(0.5f) ? n.opaqueInsideCutoff : n.opaqueOutsideCutoff;
                    const uint32_t which = mRng.Pick(3);
                    if (which == 0)
                    {
                        cut.enable = !cut.enable;
                    }
                    else if (which == 1)
                    {
                        cut.size = mRng.Uniform(0.0f, 40.0f);
                    }
                    else
                    {
                        cut.softness = mRng.Uniform(0.0f, 8.0f);
                    }
                    note(events, "opaque-cutoff-field");
                }
                if (mRng.Chance(0.02f) && !n.segmentBoosts.empty())
                {
                    SegmentBoost &seg = n.segmentBoosts[mRng.Pick(uint32_t(n.segmentBoosts.size()))];
                    const uint32_t which = mRng.Pick(4);
                    if (which == 0)
                    {
                        seg.boost = mRng.Uniform(0.3f, 2.0f);
                    }
                    else if (which == 1)
                    {
                        seg.length = mRng.Uniform(0.02f, 0.3f);
                    }
                    else if (which == 2)
                    {
                        seg.colorStops = mRng.Chance(0.3f) ? std::vector<ColorStop>() : randomStops();
                    }
                    else
                    {
                        seg.blendSpace = BlendSpace(mRng.Pick(3));
                    }
                    note(events, "segment-field");
                }
                if (mRng.Chance(0.02f) && !n.arcs.empty())
                {
                    Arc &arc = n.arcs[mRng.Pick(uint32_t(n.arcs.size()))];
                    const uint32_t which = mRng.Pick(4);
                    if (which == 0)
                    {
                        arc.start = mRng.Uniform(0.0f, 1.0f);
                    }
                    else if (which == 1)
                    {
                        arc.length = mRng.Chance(0.2f) ? 1.0f : mRng.Uniform(0.0f, 1.0f);
                    }
                    else if (which == 2)
                    {
                        arc.colorStops = mRng.Chance(0.3f) ? std::vector<ColorStop>() : randomStops();
                    }
                    else
                    {
                        arc.blendSpace = BlendSpace(mRng.Pick(3));
                    }
                    note(events, "arc-field");
                }
                if (mRng.Chance(0.015f))
                {
                    if (mRng.Chance(0.5f))
                    {
                        g.width = std::floor(mRng.Uniform(0.1f, 0.85f) * float(mViewport.x));
                    }
                    else
                    {
                        g.height = std::floor(mRng.Uniform(0.1f, 0.85f) * float(mViewport.y));
                    }
                    note(events, "rect-size");
                }
                if (mRng.Chance(0.015f))
                {
                    // A jump, often to a frame edge, where the viewport clips
                    // the buffers' regions.
                    g.position.x = mRng.Chance(0.5f) ? mRng.Uniform(-0.5f, 0.2f) * g.width
                                                     : float(mViewport.x) - mRng.Uniform(0.2f, 1.2f) * g.width;
                    note(events, "rect-jump");
                }
                if (mRng.Chance(0.01f))
                {
                    n.intensity = mRng.Uniform(0.2f, 3.0f);
                    note(events, "intensity");
                }
                if (mRng.Chance(0.01f))
                {
                    n.bloomStrength = mRng.Uniform(0.0f, 1.5f);
                    note(events, "bloom");
                }
                if (mRng.Chance(0.01f))
                {
                    n.glowRadius = mRng.Uniform(0.5f, 40.0f);
                    note(events, "glow-radius");
                }
                if (mRng.Chance(0.02f))
                {
                    g.cornerRadius = mRng.Chance(0.2f) ? 0.0f : mRng.Uniform(0.0f, 0.5f) * std::min(g.width, g.height);
                    note(events, "corner");
                }
                if (mRng.Chance(0.01f))
                {
                    g.winding = g.winding == Winding::CLOCKWISE ? Winding::COUNTER_CLOCKWISE : Winding::CLOCKWISE;
                    note(events, "winding");
                }
                if (mRng.Chance(0.015f))
                {
                    static const int SAMPLES[] = {NEON_MAX_LOOP_SAMPLES, 96, 64, 32};
                    n.numSamples = SAMPLES[mRng.Pick(4)];
                    note(events, "samples");
                }
                if (mRng.Chance(0.01f))
                {
                    n.gradientLutSize = mRng.Chance(0.5f) ? 256 : 64;
                    note(events, "lut-size");
                }
                if (mRng.Chance(0.015f))
                {
                    randomRect();
                    note(events, "rect");
                }
            }

            void advance(std::string &events)
            {
                startAnims(events);
                stepAnims();
                discrete(events);
                if (events.empty())
                {
                    note(events, "-");
                }
            }

        private:
            Random mRng;
            Config mConfig;
            ExtraRects mExtras;
            glm::ivec2 mViewport{0};
            int mHold = 0;
            size_t mShadowPreserved = 0; ///< What the pool's size would be (see the preserved event).
            Anim mArc, mSegment, mIntensity, mMove, mSize, mBloom, mGlow;
        };

        /// The buffer as 8-bit RGBA, top row first - for --dump.
        RGBA BufferPixels(const BufferProbe &probe)
        {
            RGBA out(probe.GetData().size());
            const int w = probe.GetTexels().x;
            const int h = probe.GetTexels().y;
            for (int row = 0; row < h; ++row)
            {
                for (int x = 0; x < w; ++x)
                {
                    for (int k = 0; k < 4; ++k)
                    {
                        const float c = probe.GetData()[(size_t(h - 1 - row) * w + x) * 4 + k];
                        out[(size_t(row) * w + x) * 4 + k] =
                            static_cast<unsigned char>(std::lround(std::min(std::max(c, 0.0f), 1.0f) * 255.0f));
                    }
                }
            }
            return out;
        }

        /// How a run is held to `forced`.
        typedef enum class Bound
        {
            EXACT,  ///< Byte for byte, the frame and every buffer texel.
            NORMAL, ///< NORMAL_TOLERANCE, INTENSITY_TOLERANCE where the intensity moved.
        } Bound;

        const int PASS_KIND_SLOTS = 16;

        /// One effect of the comparison.
        typedef struct Run
        {
            std::string name;
            uint32_t bypass = 0;
            Bound bound = Bound::EXACT;
            std::unique_ptr<EdgeLightingEffect> effect;
            std::shared_ptr<BufferProbe> probe;
            RGBA frame;
            uint64_t digest = FNV_OFFSET; ///< --digest: this sequence's frames and shared buffers.
            uint64_t totalDigest = FNV_OFFSET; ///< --digest: every sequence's.
            // Over the whole check.
            int worstFrame = 0;
            int worstBuffer = 0;
            int worstStillFrame = 0; ///< worstFrame over the frames whose intensity held.
            int failures = 0;
            /// The run this one is held to: 0 (forced) for all but `field-rebake`,
            /// which is held to `normal` (see FIELD_REBAKE below).
            size_t against = 0;
            /// Frames whose intensity moved are not compared (the reused field's
            /// gain I / I0 is not a fresh bake's, by design).
            bool skipIntensityMoved = false;
            /// Takes the scripted `Step::shortcutBypass` on top of its own bypass.
            bool takesShortcuts = false;
            /// Draws are recorded and counted (PassRecorder) for the skip checks.
            bool record = false;
            int passCounts[PASS_KIND_SLOTS] = {};  ///< This frame's draws by PassKind.
            long zeroChecked = 0;                   ///< Frames held to "nothing offscreen".
            long coverChecked = 0;                  ///< Frames held to "no coverage bake".
            long hueCoverChecked = 0;               ///< ... of them with a hue rotating.
            long changedWithDraws = 0;              ///< Changed frames that drew something: the counter sees draws.
            int skipFailures = 0;
        } Run;

        /// Folds the run's frame and its shared buffer (ready flag, size, every
        /// float's bits) into the run's digest.
        void HashRunFrame(Run &run)
        {
            HashBytes(run.digest, run.frame.data(), run.frame.size());
            const unsigned char ready = run.probe->IsReady() ? 1 : 0;
            HashBytes(run.digest, &ready, 1);
            if (ready)
            {
                const glm::ivec2 texels = run.probe->GetTexels();
                HashBytes(run.digest, &texels, sizeof(texels));
                HashBytes(run.digest, run.probe->GetData().data(), run.probe->GetData().size() * sizeof(float));
            }
        }

        void CreateRun(Run &run)
        {
            run.effect.reset(new EdgeLightingEffect());
            CreateEffect(*run.effect);
            for (const std::shared_ptr<BaseRenderer> &r : run.effect->GetRenderers())
            {
                if (const std::shared_ptr<NeonRenderer> neon = std::dynamic_pointer_cast<NeonRenderer>(r))
                {
                    neon->SetBypass(run.bypass);
                }
            }
            run.probe = std::make_shared<BufferProbe>();
            run.effect->AddRenderer(run.probe);
        }

        /// Largest per-channel difference, and how many pixels differ at all.
        int FrameDifference(const RGBA &a, const RGBA &b, long &differing)
        {
            int worst = 0;
            differing = 0;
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

        /// The shared buffers against each other, in 8-bit levels rounded
        /// up, so any texel that differs at all reads at least 1. -1 when one
        /// is ready and the other not, or their sizes differ.
        int BufferDifference(const BufferProbe &a, const BufferProbe &b, long &differing)
        {
            differing = 0;
            if (a.IsReady() != b.IsReady() || a.GetTexels() != b.GetTexels())
            {
                return -1;
            }
            int worst = 0;
            for (size_t i = 0; i < a.GetData().size(); i += 4)
            {
                float d = 0.0f;
                for (size_t k = 0; k < 4; ++k)
                {
                    d = std::max(d, std::fabs(a.GetData()[i + k] - b.GetData()[i + k]));
                }
                worst = std::max(worst, int(std::ceil(d * 255.0f)));
                differing += d != 0.0f;
            }
            return worst;
        }

        std::string BypassName(uint32_t bit)
        {
            switch (NeonBypass(bit))
            {
                case NeonBypass::EMISSION:
                {
                    return "emission";
                }
                case NeonBypass::GLOW_COVER:
                {
                    return "glow-cover";
                }
                case NeonBypass::OFFSCREEN:
                {
                    return "offscreen";
                }
                case NeonBypass::CLEAR:
                {
                    return "clear";
                }
                case NeonBypass::REBUILD:
                {
                    return "rebuild";
                }
                case NeonBypass::COMBINE:
                {
                    return "combine";
                }
                case NeonBypass::GATHER:
                {
                    return "gather";
                }
                case NeonBypass::GLOW_FIELD:
                {
                    return "glow-field";
                }
                case NeonBypass::RING_FIELD:
                {
                    return "ring-field";
                }
                case NeonBypass::TILE_REUSE:
                {
                    return "tile-reuse";
                }
                case NeonBypass::RESOLVE_WINDOWS:
                {
                    return "resolve-windows";
                }
                case NeonBypass::FIELD_REBAKE:
                {
                    return "field-rebake";
                }
                default:
                {
                    return "?";
                }
            }
        }

        int ExtraCount(const Config &config)
        {
#ifdef NEON_SCALE_CHECK_INSTANCES
            return int(config.neon.rects.size()) - 1;
#else
            (void)config;
            return 0;
#endif
        }

        /// A hand-written sequence for `sequence --scripted`: the shapes of
        /// change a pass's reuse key has to see that the random generator
        /// reaches only by luck. Each is a list of frames drawn through every
        /// run like a random sequence, so `exact` must match `forced` byte for
        /// byte on all of them.
        typedef struct ScriptedCase
        {
            std::string name;
            std::vector<Step> steps;
        } ScriptedCase;

        /// Appends @p count frames of @p config to @p steps, the first one
        /// carrying @p event. Frames after the first are `hold`s.
        void Push(std::vector<Step> &steps, const Config &config, const glm::ivec2 &viewport, int count,
                  const char *event, uint32_t shortcutBypass = 0)
        {
            for (int i = 0; i < count; ++i)
            {
                Step step;
                step.config = config;
                step.viewport = viewport;
                step.events = i == 0 ? event : "hold";
                step.shortcutBypass = shortcutBypass;
                // The generator's rule: the frame on which rect 0's intensity
                // changed is judged against the wider bound.
                step.intensityMoved = !steps.empty() && !config.neon.rects.empty() &&
                                      !steps.back().config.neon.rects.empty() &&
                                      steps.back().config.neon.rects[0].intensity != config.neon.rects[0].intensity;
                steps.push_back(step);
            }
        }

        /// Scripted cases for inputs no random sequence drives (I126):
        /// the E1 shape inputs, which only a config with several shapes
        /// reaches, and the glow coverage table's idle release, which needs
        /// 300 frames of frame time (GLOW_COVER_RELEASE_SECONDS, 5 s, at the
        /// harness's 1/60 step). Appended AFTER every other scripted case, and
        /// only under --scripted, so the random sequences and their digests
        /// are unchanged.
        void AppendE1AndReleaseCases(std::vector<ScriptedCase> &cases, const std::function<Config(int, float)> &scene,
                                     const glm::ivec2 &VP)
        {
#ifndef EL_TOOLS_PRE_SHAPES
            for (const float scale : {0.5f, 1.0f})
            {
                const std::string tag = std::string("@") + (scale == 1.0f ? "1.0" : "0.5");
                // The arcs scene (partly lit ring, tables, gather, field all in play).
                // Under a rotating hue for the second half, so the fields serve it.
                // (a) Shape::enable off and on under a held rect: the rect, its
                // shape and the layer must each decide the drawn count.
                {
                    ScriptedCase c;
                    c.name = "shape-enable-toggle" + tag;
                    Config a = scene(9, scale);
                    Push(c.steps, a, VP, 6, "held");
                    Config off = a;
                    ToolShapes::Sh(off, 0).enable = false;
                    Push(c.steps, off, VP, 6, "shape disabled");
                    Push(c.steps, a, VP, 6, "shape enabled again, same config");
                    Config hue = a;
                    hue.neon.rects[0].hueRotationRate = 0.5f;
                    Push(c.steps, hue, VP, 8, "hue rotating");
                    Config hueOff = hue;
                    ToolShapes::Sh(hueOff, 0).enable = false;
                    Push(c.steps, hueOff, VP, 6, "shape disabled under a rotating hue");
                    Push(c.steps, hue, VP, 8, "shape enabled again");
                    cases.push_back(std::move(c));
                }
                // (b) A rect's shapeId rebound to another shape and back.
                {
                    ScriptedCase c;
                    c.name = "shape-rebind" + tag;
                    Config a = scene(9, scale);
                    Shape other = a.shapes[0];
                    other.id = a.shapes[0].id + 1;
                    other.geometry.position = glm::vec2(520.0f, 260.0f);
                    other.geometry.width = 520.0f;
                    other.geometry.height = 280.0f;
                    other.geometry.cornerRadius = 40.0f;
                    other.glowSide = GlowSide::OUTSIDE;
                    a.shapes.push_back(other);
                    Push(c.steps, a, VP, 6, "rect on shape 1, shape 2 unused");
                    Config b = a;
                    b.neon.rects[0].shapeId = other.id;
                    Push(c.steps, b, VP, 6, "rect rebound to shape 2");
                    Push(c.steps, a, VP, 6, "rebound to shape 1");
                    Config moved = a;
                    moved.shapes[1].geometry.position += glm::vec2(80.0f, 40.0f);
                    Push(c.steps, moved, VP, 6, "the unused shape moved: nothing drawn changes");
                    cases.push_back(std::move(c));
                }
                // (c) A dangling shapeId (and 0): both resolve to the first shape.
                {
                    ScriptedCase c;
                    c.name = "shape-dangling" + tag;
                    Config a = scene(9, scale);
                    Push(c.steps, a, VP, 6, "shape id 1");
                    Config dangling = a;
                    dangling.neon.rects[0].shapeId = 4242;
                    Push(c.steps, dangling, VP, 6, "dangling shape id");
                    Config zero = a;
                    zero.neon.rects[0].shapeId = 0;
                    Push(c.steps, zero, VP, 6, "shape id 0");
                    Push(c.steps, a, VP, 6, "shape id 1 again");
                    cases.push_back(std::move(c));
                }
                // (d) Two rects on ONE shape, moved together: both instances see
                // the same outline change on the same frame.
                {
                    ScriptedCase c;
                    c.name = "two-rects-one-shape" + tag;
                    Config a = scene(9, scale);
                    NeonRectConfig second = scene(10, scale).neon.rects[0];
                    second.shapeId = a.shapes[0].id;
                    a.neon.rects.push_back(second);
                    Push(c.steps, a, VP, 6, "two rects, one shape");
                    Config m = a;
                    for (int f = 0; f < 8; ++f)
                    {
                        m.shapes[0].geometry.position += glm::vec2(6.0f, 3.5f);
                        Push(c.steps, m, VP, 1, "the shared shape moves");
                    }
                    Push(c.steps, m, VP, 6, "held after the move");
                    Config disabled = m;
                    disabled.shapes[0].enable = false;
                    Push(c.steps, disabled, VP, 4, "the shared shape disabled: both rects hidden");
                    Push(c.steps, m, VP, 6, "enabled again");
                    cases.push_back(std::move(c));
                }
            }
            // The coverage table's idle release. A partly lit ring bakes the
            // table; a uniformly lit one (one full arc, no segments) never reads
            // it, so 320 held frames (5.33 s) pass GLOW_COVER_RELEASE_SECONDS and
            // release it; a partly lit ring then reallocates it and re-bakes
            // every piece. Under a rotating hue during the uniform stretch the
            // field and emission run as well.
            {
                ScriptedCase c;
                c.name = "coverage-release-320";
                Config partial = scene(9, 0.5f);
                partial.neon.rects[0].segmentBoosts.clear();
                partial.neon.rects[0].arcs.assign(1, Arc{});
                partial.neon.rects[0].arcs[0].start = 0.1f;
                partial.neon.rects[0].arcs[0].length = 0.35f;
                Push(c.steps, partial, VP, 4, "partly lit ring: the table is baked");
                Config uniform = partial;
                uniform.neon.rects[0].arcs[0].start = 0.0f;
                uniform.neon.rects[0].arcs[0].length = 1.0f;
                Push(c.steps, uniform, VP, 320, "uniformly lit ring, held past the idle release");
                Config again = partial;
                again.neon.rects[0].arcs[0].start = 0.55f;
                Push(c.steps, again, VP, 8, "partly lit again: the table is reallocated and re-baked");
                Config hue = again;
                hue.neon.rects[0].hueRotationRate = 0.5f;
                Push(c.steps, hue, VP, 6, "hue rotating over the new table");
                cases.push_back(std::move(c));
            }
#else
            (void)cases;
            (void)scene;
            (void)VP;
#endif
        }

        /// The scripted cases: five shapes of change the reuse keys have to
        /// see - an input that moves by a path with no config change, a rect
        /// removed and added back, a viewport change and back, an intensity
        /// move that stops, a resolution scale change - on the arcs scene and
        /// the segments scene, at the scales a host uses.
        std::vector<ScriptedCase> BuildScriptedCases()
        {
            std::vector<ScriptedCase> cases;
            const glm::ivec2 VP(1280, 720);
            const glm::ivec2 VP_SMALL(960, 540);
            auto scene = [](int index, float scale)
            {
                Config c = BaseConfig();
                SCENES[index].apply(c);
                c.neon.resolutionScale = scale;
                return c;
            };
            for (const float scale : {0.5f, 1.0f})
            {
                for (const int sceneIndex : {0, 9, 10})
                {
                    const std::string tag = std::string(SCENES[sceneIndex].id) + "@" + (scale == 1.0f ? "1.0" : "0.5");
                    // (a) An input changed by a path with no config change: the
                    // colour cross-fade re-bakes the gradient LUT every frame
                    // of the fade, and a rotating hue moves the phase, while
                    // the config holds still.
                    {
                        ScriptedCase c;
                        c.name = "transition-" + tag;
                        Config a = scene(sceneIndex, scale);
                        a.neon.rects[0].colorTransitionDuration = 0.4f;
                        Push(c.steps, a, VP, 6, "start");
                        Config b = a;
                        b.neon.rects[0].colorStops = {Stop(0.0f, 1.0f, 0.2f, 0.2f), Stop(0.5f, 0.2f, 1.0f, 0.3f)};
                        Push(c.steps, b, VP, 40, "stops changed, then the fade runs on a held config");
                        cases.push_back(std::move(c));
                    }
                    {
                        ScriptedCase c;
                        c.name = "hue-then-stop-" + tag;
                        Config a = scene(sceneIndex, scale);
                        a.neon.rects[0].hueRotationRate = 0.5f;
                        Push(c.steps, a, VP, 14, "hue rotating");
                        a.neon.rects[0].hueRotationRate = 0.0f;
                        Push(c.steps, a, VP, 14, "hue stopped");
                        Config moved = a;
                        moved.neon.rects[0].bloomStrength = 0.9f;
                        Push(c.steps, moved, VP, 6, "bloom after the stop");
                        cases.push_back(std::move(c));
                    }
                    // An unrelated layer moving on every frame under a held neon.
                    {
                        ScriptedCase c;
                        c.name = "flare-under-held-neon-" + tag;
                        Config a = scene(sceneIndex, scale);
                        a.lensFlare.enable = true;
                        for (int f = 0; f < 24; ++f)
                        {
                            a.lensFlare.perimeterPosition = 0.02f * float(f);
                            Push(c.steps, a, VP, 1, "flare moves");
                        }
                        a.neon.rects[0].lineWidth += 2.0f;
                        Push(c.steps, a, VP, 4, "line width");
                        cases.push_back(std::move(c));
                    }
                    // (b) A rect removed and added back, and the layer switched
                    // off and on (which releases the reduced buffer).
                    {
                        ScriptedCase c;
                        c.name = "rect-readd-" + tag;
                        Config a = scene(sceneIndex, scale);
                        Push(c.steps, a, VP, 5, "one rect");
                        Config two = a;
                        ToolShapes::AddRectOnShape(two, a.neon.rects[0], ToolShapes::ShapeAt(a, 0));
                        ToolShapes::Sh(two, 1).geometry.position = glm::vec2(640.0f, 300.0f);
                        ToolShapes::Sh(two, 1).geometry.width = 400.0f;
                        ToolShapes::Sh(two, 1).geometry.height = 240.0f;
                        Push(c.steps, two, VP, 5, "rect 1 added");
                        Push(c.steps, a, VP, 5, "rect 1 removed");
                        Push(c.steps, two, VP, 5, "rect 1 added back, same config");
                        Config first = two;
                        first.neon.rects.erase(first.neon.rects.begin());
                        Push(c.steps, first, VP, 5, "rect 0 removed");
                        Push(c.steps, two, VP, 5, "rect 0 added back");
                        cases.push_back(std::move(c));
                    }
                    {
                        ScriptedCase c;
                        c.name = "layer-off-on-" + tag;
                        Config a = scene(sceneIndex, scale);
                        Push(c.steps, a, VP, 6, "on");
                        Config off = a;
                        off.neon.enable = false;
                        Push(c.steps, off, VP, 4, "layer off");
                        Push(c.steps, a, VP, 6, "layer on, same config");
                        Config oo = a;
                        oo.debug.opaqueOnly = true;
                        Push(c.steps, oo, VP, 3, "opaque only");
                        Push(c.steps, a, VP, 6, "opaque only off");
                        cases.push_back(std::move(c));
                    }
                    // (c) A viewport change and back.
                    {
                        ScriptedCase c;
                        c.name = "viewport-there-and-back-" + tag;
                        Config a = scene(sceneIndex, scale);
                        Push(c.steps, a, VP, 6, "1280x720");
                        Push(c.steps, a, VP_SMALL, 6, "960x540");
                        Push(c.steps, a, VP, 6, "back to 1280x720");
                        cases.push_back(std::move(c));
                    }
                    // Inputs only one key names: the rect moved with nothing
                    // else (the gather's centre, the shading's transform), a
                    // feather changed alone (no mesh moves), the sample count,
                    // a segment added and removed (the gather's attachments).
                    {
                        ScriptedCase c;
                        c.name = "rect-move-" + tag;
                        Config a = scene(sceneIndex, scale);
                        Push(c.steps, a, VP, 6, "still");
                        Config b = a;
                        ToolShapes::Sh(b, 0).geometry.position += glm::vec2(97.0f, 61.0f);
                        Push(c.steps, b, VP, 6, "rect moved");
                        Push(c.steps, a, VP, 6, "rect moved back");
                        cases.push_back(std::move(c));
                    }
                    {
                        ScriptedCase c;
                        c.name = "feather-only-" + tag;
                        Config a = scene(sceneIndex, scale);
                        ToolShapes::Sh(a, 0).glowSide = GlowSide::OUTSIDE;
                        Push(c.steps, a, VP, 6, "one-sided glow");
                        Config b = a;
                        ToolShapes::Sh(b, 0).glowSideSoftness = 9.0f;
                        Push(c.steps, b, VP, 6, "side softness");
                        Config d = b;
                        d.neon.rects[0].outsideCutoff.softness = 7.0f;
                        d.neon.rects[0].outsideCutoff.size = 60.0f;
                        Push(c.steps, d, VP, 6, "outside cutoff");
                        Config e = d;
                        e.neon.rects[0].outsideCutoff.softness = 2.0f;
                        Push(c.steps, e, VP, 6, "outside cutoff softness alone");
                        Push(c.steps, a, VP, 6, "back");
                        cases.push_back(std::move(c));
                    }
                    {
                        ScriptedCase c;
                        c.name = "samples-and-segment-" + tag;
                        Config a = scene(sceneIndex, scale);
                        Push(c.steps, a, VP, 6, "still");
                        Config b = a;
                        b.neon.rects[0].numSamples = 256;
                        Push(c.steps, b, VP, 6, "numSamples 256");
                        Config d = a;
                        SegmentBoost seg;
                        seg.position = 0.3f;
                        seg.length = 0.12f;
                        seg.boost = 1.5f;
                        d.neon.rects[0].segmentBoosts.push_back(seg);
                        Push(c.steps, d, VP, 6, "segment added");
                        Push(c.steps, a, VP, 6, "segment removed");
                        cases.push_back(std::move(c));
                    }
                    // The fields' schedule under a rotating hue: a config the
                    // field reads changes (bloom) and must make the next bake
                    // wait; one it does not read (the opaque fill) must not.
                    {
                        ScriptedCase c;
                        c.name = "field-schedule-" + tag;
                        Config a = scene(sceneIndex, scale);
                        a.neon.rects[0].hueRotationRate = 0.5f;
                        Push(c.steps, a, VP, 12, "hue rotating, field settled");
                        Config b = a;
                        b.neon.rects[0].bloomStrength = 0.8f;
                        Push(c.steps, b, VP, 12, "bloom changed");
                        Config d = b;
                        d.neon.rects[0].opaqueMode = OpaqueMode::INSIDE;
                        d.neon.rects[0].opaqueColor = glm::vec4(0.1f, 0.1f, 0.2f, 1.0f);
                        Push(c.steps, d, VP, 12, "opaque fill switched on");
                        Config e = d;
                        e.neon.rects[0].colorStops = {Stop(0.0f, 0.9f, 0.3f, 0.2f), Stop(0.5f, 0.2f, 0.4f, 1.0f)};
                        Push(c.steps, e, VP, 12, "stops changed");
                        cases.push_back(std::move(c));
                    }
                    // The sample count alone, under a rotating hue with the field
                    // settled: the gather's walk depends on it, so the field's
                    // key has to see it. Then back, and the sample block's
                    // contents (not the count) moved by the segment's length.
                    {
                        ScriptedCase c;
                        c.name = "num-samples-hue-" + tag;
                        Config a = scene(sceneIndex, scale);
                        a.neon.rects[0].hueRotationRate = 0.5f;
                        // A partial arc: with the default full ring every sample
                        // is lit and the count changes nothing the field holds.
                        a.neon.rects[0].arcs.assign(1, DefaultArc());
                        a.neon.rects[0].arcs[0].start = 0.1f;
                        a.neon.rects[0].arcs[0].length = 0.12f;
                        SegmentBoost seg;
                        seg.position = 0.6f;
                        seg.length = 0.03f;
                        seg.boost = 6.0f;
                        seg.id = 1;
                        a.neon.rects[0].segmentBoosts.assign(1, seg);
                        Push(c.steps, a, VP, 12, "hue rotating, field settled");
                        Config b = a;
                        b.neon.rects[0].numSamples = 1;
                        Push(c.steps, b, VP, 12, "numSamples only");
                        Config d = b;
                        d.neon.rects[0].numSamples = 2;
                        Push(c.steps, d, VP, 12, "numSamples again");
                        cases.push_back(std::move(c));
                    }
                    // Inputs that only the glow quad's mesh stamp shadows in pass
                    // 1b's key (makeShadeKey): the cutoffs' softness one at a
                    // time, and the filament's falloff under a wide glow. Held
                    // (no hue), so pass 1b is skipped unless the key sees them.
                    {
                        ScriptedCase c;
                        c.name = "cutoff-softness-" + tag;
                        Config a = scene(sceneIndex, scale);
                        a.neon.rects[0].insideCutoff.enable = true;
                        a.neon.rects[0].insideCutoff.size = 40.0f;
                        a.neon.rects[0].outsideCutoff.enable = true;
                        a.neon.rects[0].outsideCutoff.size = 40.0f;
                        Push(c.steps, a, VP, 8, "cutoffs on, held");
                        Config b = a;
                        b.neon.rects[0].insideCutoff.softness = 20.0f;
                        Push(c.steps, b, VP, 8, "inside softness only");
                        Config d = b;
                        d.neon.rects[0].outsideCutoff.softness = 24.0f;
                        Push(c.steps, d, VP, 8, "outside softness only");
                        cases.push_back(std::move(c));
                    }
                    {
                        ScriptedCase c;
                        c.name = "falloff-wide-glow-" + tag;
                        Config a = scene(sceneIndex, scale);
                        a.neon.rects[0].glowRadius = 60.0f;
                        Push(c.steps, a, VP, 8, "wide glow, held");
                        Config b = a;
                        b.neon.rects[0].filamentFalloff = 3.0f;
                        Push(c.steps, b, VP, 8, "filament falloff only");
                        Config d = b;
                        d.neon.rects[0].filamentFalloff = 0.5f;
                        Push(c.steps, d, VP, 8, "filament falloff again");
                        cases.push_back(std::move(c));
                    }
                    // The shortcut bypasses switched on and off mid-sequence, on
                    // frames with and without a config change (NeonBypass says a
                    // geometry rebuild is what applies one), under a held neon.
                    {
                        ScriptedCase c;
                        c.name = "shortcut-toggle-" + tag;
                        Config a = scene(sceneIndex, scale);
                        a.neon.rects[0].glowRadius = 3.0f;
                        const uint32_t hole = static_cast<uint32_t>(NeonBypass::GLOW_HOLE);
                        const uint32_t corner = static_cast<uint32_t>(NeonBypass::CORNER_SKIP);
                        Push(c.steps, a, VP, 6, "held, shortcuts on", 0);
                        Push(c.steps, a, VP, 6, "hole bypassed, no config change", hole);
                        Config b = a;
                        b.neon.rects[0].bloomStrength = 0.7f;
                        Push(c.steps, b, VP, 6, "bloom changed under the bypass", hole);
                        Push(c.steps, b, VP, 6, "hole and corner skip bypassed, no change", hole | corner);
                        Config d = b;
                        d.neon.rects[0].bloomStrength = 0.9f;
                        Push(c.steps, d, VP, 6, "bloom changed, bypasses on", hole | corner);
                        Push(c.steps, d, VP, 6, "bypasses off, no change", 0);
                        Config e = d;
                        e.neon.rects[0].bloomStrength = 1.1f;
                        Push(c.steps, e, VP, 6, "bloom changed, bypasses off", 0);
                        cases.push_back(std::move(c));
                    }
                    // A width-only viewport change under a rect that straddles
                    // the right edge: the gather's buffer is clipped to the
                    // viewport, so a held gather may not serve a wider one.
                    {
                        ScriptedCase c;
                        c.name = "viewport-width-straddle-" + tag;
                        Config a = scene(sceneIndex, scale);
                        ToolShapes::Sh(a, 0).geometry.position.x = 700.0f;
                        ToolShapes::Sh(a, 0).geometry.width = 600.0f;
                        Push(c.steps, a, glm::ivec2(1000, 720), 8, "narrow viewport, rect past its right edge");
                        Push(c.steps, a, glm::ivec2(1280, 720), 8, "viewport widened, config held");
                        Push(c.steps, a, glm::ivec2(1000, 720), 6, "narrowed again");
                        Push(c.steps, a, glm::ivec2(1500, 720), 6, "widened further");
                        cases.push_back(std::move(c));
                    }
                    // (d) An intensity-only move, then a stop, then a change.
                    {
                        ScriptedCase c;
                        c.name = "intensity-then-stop-" + tag;
                        Config a = scene(sceneIndex, scale);
                        a.neon.rects[0].hueRotationRate = 0.5f;
                        Push(c.steps, a, VP, 6, "hue rotating, settled");
                        for (int f = 0; f < 10; ++f)
                        {
                            a.neon.rects[0].intensity = 1.0f + 0.04f * float(f);
                            Push(c.steps, a, VP, 1, "intensity moves");
                        }
                        Push(c.steps, a, VP, 6, "intensity stopped");
                        Config moved = a;
                        moved.neon.rects[0].glowRadius += 6.0f;
                        Push(c.steps, moved, VP, 6, "glow radius after the stop");
                        Config still = moved;
                        still.neon.rects[0].hueRotationRate = 0.0f;
                        Push(c.steps, still, VP, 6, "hue stopped");
                        for (int f = 0; f < 6; ++f)
                        {
                            still.neon.rects[0].intensity -= 0.05f;
                            Push(c.steps, still, VP, 1, "intensity moves on a still hue");
                        }
                        Push(c.steps, still, VP, 6, "stop");
                        Push(c.steps, scene(sceneIndex, scale), VP, 4, "back to the scene");
                        cases.push_back(std::move(c));
                    }
                }
                // (e) A resolution scale change and back.
                {
                    ScriptedCase c;
                    c.name = std::string("scale-change-from-") + (scale == 1.0f ? "1.0" : "0.5");
                    Config a = scene(9, scale);
                    Push(c.steps, a, VP, 6, "scale");
                    Config other = a;
                    other.neon.resolutionScale = scale == 1.0f ? 0.5f : 1.0f;
                    Push(c.steps, other, VP, 6, "other scale");
                    Push(c.steps, a, VP, 6, "back");
                    other.neon.resolutionScale = 0.35f;
                    Push(c.steps, other, VP, 6, "0.35");
                    cases.push_back(std::move(c));
                }
            }
            AppendE1AndReleaseCases(cases, scene, VP);
            return cases;
        }

        using NeonTools::PassKind;

        /// One frame of @p effect with every draw recorded (readback off), as
        /// RenderOnce draws it; @p counts gets the draws by PassKind.
        RGBA RenderOnceCounted(EdgeLightingEffect &effect, int width, int height, int (&counts)[PASS_KIND_SLOTS])
        {
            OffscreenCapture capture;
            capture.Begin(width, height);
            glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            NeonTools::PassRecorder::Begin();
            effect.Render(width, height);
            NeonTools::PassRecorder::End();
            for (int &c : counts)
            {
                c = 0;
            }
            for (const NeonTools::DrawRecord &d : NeonTools::PassRecorder::GetDraws())
            {
                const int slot = int(d.kind);
                if (slot >= 0 && slot < PASS_KIND_SLOTS)
                {
                    ++counts[slot];
                }
            }
            CaptureUtil::Image image;
            capture.Read(image);
            capture.End();
            CheckFootprint("RenderOnceCounted");
            return image.pixels;
        }

        int Count(const int (&counts)[PASS_KIND_SLOTS], PassKind kind)
        {
            return counts[int(kind)];
        }

        /// The offscreen draws of a frame: every pass that writes a buffer of
        /// the neon's own, the crossing tiles included. @p withGather false leaves the gather out (the
        /// `exact` run bypasses the gather's reuse, by design).
        int OffscreenTotal(const int (&counts)[PASS_KIND_SLOTS], bool withGather)
        {
            int n = 0;
            for (const PassKind kind : {PassKind::P0, PassKind::P0B, PassKind::P0S, PassKind::P0F, PassKind::P1B,
                                        PassKind::P1F, PassKind::P1C, PassKind::PCOMBINE, PassKind::PRESOLVE, PassKind::PTILE})
            {
                n += Count(counts, kind);
            }
            return n + (withGather ? Count(counts, PassKind::P1A) : 0);
        }

        int CoverBakes(const int (&counts)[PASS_KIND_SLOTS])
        {
            return Count(counts, PassKind::P0B) + Count(counts, PassKind::P0S) + Count(counts, PassKind::P0F);
        }

        std::string DescribeCounts(const int (&counts)[PASS_KIND_SLOTS])
        {
            std::string out;
            for (int k = 0; k < PASS_KIND_SLOTS; ++k)
            {
                if (counts[k] > 0)
                {
                    out += std::string(out.empty() ? "" : " ") + NeonTools::PassKindName(PassKind(k)) + "x" +
                           std::to_string(counts[k]);
                }
            }
            return out.empty() ? "none" : out;
        }

        /// Whether rect @p rect draws at all: the layer, the rect and (E1) the
        /// shape it is drawn on all enabled, and the neon not in opaque-only.
        bool RectDrawn(const Config &config, const NeonRectConfig &rect)
        {
            if (!config.neon.enable || config.debug.opaqueOnly || !rect.enable)
            {
                return false;
            }
#ifndef EL_TOOLS_PRE_SHAPES
            return ToolShapes::ShapeOf(config, rect).enable;
#else
            return true;
#endif
        }

        bool AnyRect(const Config &config, bool (*test)(const NeonRectConfig &))
        {
            for (const NeonRectConfig &rect : config.neon.rects)
            {
                if (RectDrawn(config, rect) && test(rect))
                {
                    return true;
                }
            }
            return false;
        }

        bool NeonDrawn(const Config &config)
        {
            return AnyRect(config, [](const NeonRectConfig &) { return true; });
        }

        bool HueRotating(const Config &config)
        {
            return AnyRect(config, [](const NeonRectConfig &r) { return r.hueRotationRate != 0.0f; });
        }

        /// The longest colour cross-fade @p config can START, seconds (0: none).
        /// A fade re-bakes the gradient ring on every frame it runs, on a config
        /// that holds - and it outlives the config that began it (a duration set
        /// back to 0 does not end a fade in flight), so a held frame is free of
        /// the fade only that long after the last config that could start one.
        float LongestFade(const Config &config)
        {
            float longest = 0.0f;
            for (const NeonRectConfig &rect : config.neon.rects)
            {
                longest = std::max(longest, rect.colorTransitionDuration);
            }
            return longest;
        }

        bool SameFrame(const Step &a, const Step &b)
        {
            return a.viewport == b.viewport && a.shortcutBypass == b.shortcutBypass && a.config == b.config;
        }

#ifdef NEON_SCALE_CHECK_INSTANCES
        /// The offscreen passes of one frame, by name: the passes a rect
        /// that moved nothing must not draw.
        int OffscreenDraws(const std::vector<NeonTools::DrawRecord> &draws)
        {
            int n = 0;
            for (const NeonTools::DrawRecord &d : draws)
            {
                switch (d.kind)
                {
                    case NeonTools::PassKind::P0:
                    case NeonTools::PassKind::P0B:
                    case NeonTools::PassKind::P0S:
                    case NeonTools::PassKind::P0F:
                    case NeonTools::PassKind::P1A:
                    case NeonTools::PassKind::P1B:
                    case NeonTools::PassKind::P1F:
                    case NeonTools::PassKind::P1C:
                    {
                        ++n;
                        break;
                    }
                    default:
                    {
                        break;
                    }
                }
            }
            return n;
        }

        /// One frame of @p effect with every draw recorded.
        std::vector<NeonTools::DrawRecord> RecordedDraws(EdgeLightingEffect &effect)
        {
            OffscreenCapture capture;
            capture.Begin(FRAME_WIDTH, FRAME_HEIGHT);
            glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            NeonTools::PassRecorder::Begin();
            effect.Render(FRAME_WIDTH, FRAME_HEIGHT);
            NeonTools::PassRecorder::End();
            capture.End();
            CheckFootprint("RecordedDraws");
            return NeonTools::PassRecorder::GetDraws();
        }

        int CountKind(const std::vector<NeonTools::DrawRecord> &draws, NeonTools::PassKind kind)
        {
            return int(std::count_if(draws.begin(), draws.end(),
                                     [kind](const NeonTools::DrawRecord &d) { return d.kind == kind; }));
        }

        bool Contains(const glm::ivec4 &outer, const glm::ivec4 &inner)
        {
            return inner.x >= outer.x && inner.y >= outer.y && inner.z <= outer.z && inner.w <= outer.w;
        }

        /// The window the sum drew the LAST rect's buffer in: the sum adds the
        /// windows in rect order, each under a viewport that is the window
        /// itself. Zero when no window was drawn.
        glm::ivec4 LastSummedWindow(const std::vector<NeonTools::DrawRecord> &draws)
        {
            glm::ivec4 window(0);
            for (const NeonTools::DrawRecord &d : draws)
            {
                if (d.kind == NeonTools::PassKind::PCOMBINE)
                {
                    window = glm::ivec4(d.viewport.x, d.viewport.y, d.viewport.x + d.viewport.z,
                                        d.viewport.y + d.viewport.w);
                }
            }
            return window;
        }

        /// Per-rect isolation, asserted from the draws themselves: a still rect
        /// 0 under a moving rect 1 draws NONE of the offscreen passes (emission,
        /// coverage tables, gather, shading, field bakes) that a renderer holding
        /// rect 1 alone does not - the two effects' counts per frame must be
        /// equal, and the sum's resolve writes only inside rect 1's old and new
        /// windows: what rect 0 alone covers keeps its texels. A control frame,
        /// where rect 0 moves too, must draw more and resolve further, or
        /// neither check could see what it is there to see. Returns the
        /// failures.
        int RectIsolationCheck()
        {
            NeonTools::PassRecorder::Install();
            NeonTools::PassRecorder::SetReadback(false);
            auto rect = [](int scene, float x, float y, float w, float h)
            {
                Config c = BaseConfig();
                SCENES[scene].apply(c);
                ToolShapes::Sh(c, 0).geometry.position = glm::vec2(x, y);
                ToolShapes::Sh(c, 0).geometry.width = w;
                ToolShapes::Sh(c, 0).geometry.height = h;
                c.neon.resolutionScale = 0.5f;
                return c;
            };
            Config still = rect(9, 120.0f, 100.0f, 560.0f, 320.0f); // the arcs scene: tables, gather, all of it
            Config mover = rect(10, 420.0f, 260.0f, 520.0f, 300.0f); // the segments scene
            EdgeLightingEffect both;
            CreateEffect(both);
            EdgeLightingEffect alone;
            CreateEffect(alone);
            int failures = 0;
            int compared = 0;
            int control = 0;
            const int FRAMES = 20;
            const int FIRST_COMPARED = 8;
            const int CONTROL_FRAME = 16;
            glm::ivec4 previousWindow(0);
            for (int f = 0; f < FRAMES; ++f)
            {
                ToolShapes::Sh(mover, 0).geometry.position += glm::vec2(3.7f, 1.3f);
                SegmentBoost &seg = mover.neon.rects[0].segmentBoosts[0];
                seg.position = seg.position + 0.013f - std::floor(seg.position + 0.013f);
                Config first = still;
                if (f >= CONTROL_FRAME)
                {
                    first.neon.rects[0].arcs[0].length = 0.2f + 0.01f * float(f);
                }
                Config multi = first;
                ToolShapes::AddRectOnShape(multi, mover.neon.rects[0], ToolShapes::ShapeAt(mover, 0));
                both.SetConfig(multi);
                both.Update(DT);
                alone.SetConfig(mover);
                alone.Update(DT);
                const std::vector<NeonTools::DrawRecord> draws = RecordedDraws(both);
                const int a = OffscreenDraws(draws);
                const int b = OffscreenDraws(RecordedDraws(alone));
                const glm::ivec4 window = LastSummedWindow(draws);
                const glm::ivec4 moved(glm::min(glm::ivec2(window), glm::ivec2(previousWindow)),
                                       glm::max(glm::ivec2(window.z, window.w),
                                                glm::ivec2(previousWindow.z, previousWindow.w)));
                previousWindow = window;
                if (f < FIRST_COMPARED)
                {
                    continue;
                }
                int resolves = 0;
                int outside = 0;
                for (const NeonTools::DrawRecord &d : draws)
                {
                    if (d.kind == NeonTools::PassKind::PRESOLVE)
                    {
                        ++resolves;
                        outside += Contains(moved, d.clip) ? 0 : 1;
                    }
                }
                if (resolves == 0 || (f < CONTROL_FRAME ? outside > 0 : outside == 0))
                {
                    ++failures;
                    std::printf("  isolation%s frame %d: %d resolve draw(s), %d reaching outside rect 1's windows "
                                "(%d %d %d %d)\n",
                                f < CONTROL_FRAME ? "" : " control", f, resolves, outside, moved.x, moved.y, moved.z,
                                moved.w);
                }
                if (f < CONTROL_FRAME)
                {
                    ++compared;
                    if (a != b || b == 0)
                    {
                        ++failures;
                        std::printf("  isolation frame %d: %d offscreen draws with a still rect 0, %d for rect 1 alone%s\n",
                                    f, a, b, b == 0 ? " (rect 1 drew nothing: the check sees nothing)" : "");
                    }
                }
                else
                {
                    ++control;
                    if (a <= b)
                    {
                        ++failures;
                        std::printf("  isolation control frame %d: rect 0 moved but drew %d offscreen passes against %d - the count cannot see it\n",
                                    f, a, b);
                    }
                }
            }
            NeonTools::PassRecorder::Release();
            std::printf("rect isolation: %d frame(s) with only rect 1 moving compared with rect 1 alone, "
                        "%d control frame(s) with rect 0 moving too; %d failure(s)\n",
                        compared, control, failures);
            return failures;
        }

        /// A still rect's crossing tiles are redrawn only for what it reads:
        /// rect 1 crosses rect 0 and holds still, so every tile is its own
        /// (rect 0, the lowest, has none) and animating rect 0's intensity and
        /// hue - which rect 1's light does not read - must draw no tile. Three
        /// rects too: rect 2 animating leaves rect 1's tiles alone. A control
        /// frame animating the tiled rect itself must draw tiles. Returns the
        /// failures.
        int TileIsolationCheck()
        {
            NeonTools::PassRecorder::Install();
            NeonTools::PassRecorder::SetReadback(false);
            auto rect = [](int scene, float x, float y, float w, float h)
            {
                Config c = BaseConfig();
                SCENES[scene].apply(c);
                ToolShapes::Sh(c, 0).geometry.position = glm::vec2(x, y);
                ToolShapes::Sh(c, 0).geometry.width = w;
                ToolShapes::Sh(c, 0).geometry.height = h;
                c.neon.resolutionScale = 0.5f;
                c.neon.rects[0].hueRotationRate = 0.0f;
                return c;
            };
            const Config first = rect(9, 120.0f, 100.0f, 560.0f, 320.0f);
            const Config second = rect(10, 420.0f, 260.0f, 520.0f, 300.0f);
            // Beside them: crosses neither, so its tiles are none.
            const Config apart = rect(9, 40.0f, 460.0f, 200.0f, 90.0f);
            int failures = 0;
            int compared = 0;
            int control = 0;
            const int FRAMES = 24;
            const int FIRST_COMPARED = 8;
            const int CONTROL_FRAME = 18;
            for (const bool three : {false, true})
            {
                EdgeLightingEffect effect;
                CreateEffect(effect);
                for (int f = 0; f < FRAMES; ++f)
                {
                    Config multi = first;
                    ToolShapes::AddRectOnShape(multi, second.neon.rects[0], ToolShapes::ShapeAt(second, 0));
                    if (three)
                    {
                        ToolShapes::AddRectOnShape(multi, apart.neon.rects[0], ToolShapes::ShapeAt(apart, 0));
                    }
                    // The animated rect: the one that is not the tiled rect 1.
                    NeonRectConfig &animated = multi.neon.rects[three ? 2 : 0];
                    animated.intensity *= 1.0f - 0.02f * float(f);
                    animated.hueRotationRate = 0.25f;
                    if (f >= CONTROL_FRAME)
                    {
                        multi.neon.rects[1].intensity *= 1.0f - 0.02f * float(f);
                    }
                    effect.SetConfig(multi);
                    effect.Update(DT);
                    const std::vector<NeonTools::DrawRecord> draws = RecordedDraws(effect);
                    if (f < FIRST_COMPARED)
                    {
                        continue;
                    }
                    const int tiles = CountKind(draws, NeonTools::PassKind::PTILE);
                    const bool isControl = f >= CONTROL_FRAME;
                    ++(isControl ? control : compared);
                    if (isControl ? tiles == 0 : (tiles != 0 || CountKind(draws, NeonTools::PassKind::PRESOLVE) == 0))
                    {
                        ++failures;
                        std::printf("  tiles%s, %d rects, frame %d: %d tile draw(s), %d resolve(s)\n",
                                    isControl ? " control" : "", three ? 3 : 2, f, tiles,
                                    CountKind(draws, NeonTools::PassKind::PRESOLVE));
                    }
                }
            }
            NeonTools::PassRecorder::Release();
            std::printf("tile isolation: %d frame(s) animating a rect the tiled one does not read, %d control "
                        "frame(s) animating the tiled one; %d failure(s)\n",
                        compared, control, failures);
            return failures;
        }
#endif

        /// The config's state in one line, for a failure report.
        std::string Describe(const Step &s)
        {
            const NeonRectConfig &n = s.config.neon.rects[0];
            const RectGeometry &g = ToolShapes::Sh(s.config, 0).geometry;
            char line[512];
            std::snprintf(line, sizeof(line),
                          "%dx%d rect %.1fx%.1f@(%.1f,%.1f) r%.1f scale %.3f hue %.2f int %.3f bloom %.3f glow %.2f "
                          "line %.2f side %d cut %d/%d opaque %d arcs %zu segs %zu%s%s extras %d",
                          s.viewport.x, s.viewport.y, g.width, g.height, g.position.x, g.position.y, g.cornerRadius,
                          s.config.neon.resolutionScale, n.hueRotationRate, n.intensity, n.bloomStrength, n.glowRadius,
                          n.lineWidth, int(ToolShapes::Sh(s.config, 0).glowSide), int(n.insideCutoff.enable), int(n.outsideCutoff.enable),
                          int(n.opaqueMode), n.arcs.size(), n.segmentBoosts.size(),
                          n.enable ? "" : " DISABLED", s.config.debug.opaqueOnly ? " opaqueOnly" : "",
                          ExtraCount(s.config));
            return line;
        }
    }

    int SequenceCheck(int argc, char **argv)
    {
        int sequences = 16;
        int frames = 90;
        uint32_t seed = 1;
        int only = -1;
        // Three, not the cap: the recorded digests are of up to four rects, and
        // --extras raises it to the cap.
        int extras = std::min(3, MAX_NEON_RECTS - 1);
        bool isolate = false;
        bool digest = false;
        bool scripted = false;
        std::string dumpDir;
        for (int i = 2; i < argc; ++i)
        {
            if (std::strcmp(argv[i], "--sequences") == 0 && i + 1 < argc)
            {
                sequences = std::max(1, std::atoi(argv[++i]));
            }
            else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc)
            {
                frames = std::max(1, std::atoi(argv[++i]));
            }
            else if (std::strcmp(argv[i], "--seed") == 0 && i + 1 < argc)
            {
                seed = uint32_t(std::strtoul(argv[++i], nullptr, 10));
            }
            else if (std::strcmp(argv[i], "--only") == 0 && i + 1 < argc)
            {
                only = std::atoi(argv[++i]);
            }
            else if (std::strcmp(argv[i], "--extras") == 0 && i + 1 < argc)
            {
                extras = std::min(std::max(std::atoi(argv[++i]), 0), MAX_NEON_RECTS - 1);
            }
            else if (std::strcmp(argv[i], "--digest") == 0)
            {
                digest = true;
            }
            else if (std::strcmp(argv[i], "--scripted") == 0)
            {
                scripted = true;
            }
            else if (std::strcmp(argv[i], "--isolate") == 0)
            {
                isolate = true;
            }
            else if (std::strcmp(argv[i], "--dump") == 0 && i + 1 < argc)
            {
                dumpDir = argv[++i];
            }
        }

        const GLSession gl;
        std::printf("%s\n", RendererName().c_str());
        NeonTools::PassRecorder::Install();
        NeonTools::PassRecorder::SetReadback(false);

        // --scripted: the hand-written cases in place of the random ones.
        std::vector<ScriptedCase> scriptedCases;
        if (scripted)
        {
            scriptedCases = BuildScriptedCases();
            sequences = int(scriptedCases.size());
        }

        // forced first: every other run is compared against it.
        std::vector<Run> runs;
        auto addRun = [&](const std::string &name, uint32_t bypass, Bound bound)
        {
            Run run;
            run.name = name;
            run.bypass = bypass;
            run.bound = bound;
            runs.push_back(std::move(run));
        };
        addRun("forced", uint32_t(NeonBypass::ALL), Bound::EXACT);
        addRun("exact", uint32_t(NeonBypass::APPROXIMATE), Bound::EXACT);
        addRun("normal", uint32_t(NeonBypass::NONE), Bound::NORMAL);
        // `field-rebake`: the shipped renderer with every reused field baked
        // afresh before its composite (NeonBypass::FIELD_REBAKE, in none of the
        // bypass groups, so the other runs and their digests are untouched).
        // Held to `normal` BYTE FOR BYTE, not to `forced` within 2 levels: a
        // field key missing an input is a stale field, and that is exactly a
        // frame where the reused bake and a fresh one differ. Frames whose
        // intensity moved are skipped - the reused field is composited with
        // gain I / I0 there (I56), which a fresh bake at I does not equal by
        // design; every other frame of the reused field has gain 1.
        addRun("field-rebake", uint32_t(NeonBypass::FIELD_REBAKE), Bound::EXACT);
        runs.back().against = 2;
        runs.back().skipIntensityMoved = true;
        runs.back().takesShortcuts = true;
        runs[1].record = true; // `exact`: the exact skips active
        runs[2].record = true; // `normal`: as shipped
        runs[2].takesShortcuts = true;
        // The isolating runs: `normal` and `exact` each with ONE more skip
        // bypassed. A failure of either main run that one of these does not
        // share names its skip. Not "only that skip active": the skips depend
        // on each other - the gather's key holds the emission table's
        // version, and the offscreen reuse needs that table current - so a
        // skip alone among bypassed ones is never reached.
        const size_t firstIsolating = 4;
        if (isolate)
        {
            for (uint32_t bit = 1; bit <= uint32_t(NeonBypass::ALL); bit <<= 1)
            {
                // ALL has gaps: the bits between are not skips.
                if ((bit & uint32_t(NeonBypass::ALL)) != 0)
                {
                    addRun("normal-no-" + BypassName(bit), bit, Bound::NORMAL);
                }
            }
            for (uint32_t bit = 1; bit <= uint32_t(NeonBypass::ALL); bit <<= 1)
            {
                if ((bit & uint32_t(NeonBypass::EXACT)) == 0)
                {
                    continue;
                }
                addRun("exact-no-" + BypassName(bit), uint32_t(NeonBypass::APPROXIMATE) | bit, Bound::EXACT);
            }
        }

        std::printf("%d sequence(s) of %d frames, seed %u; runs:", only >= 0 ? 1 : sequences, frames, seed);
        if (extras > 0)
        {
            std::printf(" [up to %d extra rect(s)]", extras);
        }
        for (const Run &run : runs)
        {
            std::printf(" %s (bypass 0x%03x)", run.name.c_str(), run.bypass);
        }
        std::printf("\n");

        // The skip checks (I126): a key that always misses draws a correct
        // frame, so no pixel comparison sees it. Asserted from the draws of
        // `exact` and `normal` (PassRecorder, readback off):
        //  - NOTHING MOVED: the config, the viewport and the shortcut bypass are
        //    those of the two frames before (held >= 2), no drawn rect rotates
        //    its hue or can run a colour fade (the two time inputs) - then the
        //    frame draws NO offscreen pass. The allowance is exactly one frame:
        //    the frame after a change is the LazyBake settle frame (the
        //    schedule's `settled` is set by that frame's Decide, so the ring's
        //    field is baked - P1F, and composited, P2r - on the NEXT frame,
        //    held == 1), which is why held >= 2 and not 1. `exact` leaves the
        //    gather out of the count: its GATHER skip is bypassed by design.
        //    A colour cross-fade is a time input too (it re-bakes the gradient
        //    ring, and with it the emission table, every frame it runs, and
        //    outlives the config that began it): frames up to the longest
        //    duration after any config that could start one are not counted.
        //    (The first version of this check read the config's own duration
        //    alone and tripped on a fade left running after the duration was
        //    set back to 0.)
        //  - COVERAGE: on any held frame (held >= 1), hue or not, the three
        //    coverage bakes (P0b, P0s, P0f) draw nothing: the table is a
        //    function of the arcs, segments and shape, never of time. The frames
        //    under a rotating hue are counted apart (the emission table and the
        //    gather may redraw there).
        // Control: frames where the config CHANGED must draw something, or the
        // counter would be blind. All three counts are required above 0.
        auto skipChecks = [&](int sequenceIndex, int frameIndex, int heldFrames, bool fading, const Step &step)
        {
            if (!NeonDrawn(step.config))
            {
                return;
            }
            const bool hue = HueRotating(step.config);
            for (size_t r = 1; r <= 2; ++r)
            {
                Run &run = runs[r];
                const bool shipped = r == 2;
                auto fail = [&](const char *what, int total)
                {
                    ++run.skipFailures;
                    if (run.skipFailures <= REPORT_LIMIT)
                    {
                        std::printf("  %-18s seq %d frame %3d: %s (%d); held %d frame(s); draws: %s\n      events: %s\n"
                                    "      config: %s\n",
                                    run.name.c_str(), sequenceIndex, frameIndex, what, total, heldFrames,
                                    DescribeCounts(run.passCounts).c_str(), step.events.c_str(),
                                    Describe(step).c_str());
                    }
                };
                if (heldFrames == 0)
                {
                    run.changedWithDraws += OffscreenTotal(run.passCounts, true) > 0;
                    continue;
                }
                ++run.coverChecked;
                run.hueCoverChecked += hue;
                if (CoverBakes(run.passCounts) > 0)
                {
                    fail("a held frame re-baked the glow coverage table", CoverBakes(run.passCounts));
                }
                if (heldFrames >= 2 && !hue && !fading)
                {
                    ++run.zeroChecked;
                    const int total = OffscreenTotal(run.passCounts, shipped);
                    if (total > 0)
                    {
                        fail("a frame where nothing moved drew offscreen passes", total);
                    }
                }
            }
        };

        long framesDrawn = 0;
        long intensityFrames = 0;
        long extraFrames = 0;
        int mostRects = 1;
        for (int k = 0; k < sequences; ++k)
        {
            if (only >= 0 && k != only)
            {
                continue;
            }
            // Fresh effects per sequence: each starts from a renderer that has
            // drawn nothing, as a host's does.
            for (Run &run : runs)
            {
                CreateRun(run);
                run.digest = FNV_OFFSET;
            }
            SequenceGenerator generator(seed + uint32_t(k), extras, k % (extras + 1));
            Step previous;
            bool havePrevious = false;
            int held = 0; ///< Frames immediately before this one that drew this very config.
            int fadeUntil = -1; ///< The last frame a colour fade started so far can still run on.
            const int sequenceFrames = scripted ? int(scriptedCases[size_t(k)].steps.size()) : frames;
            if (scripted)
            {
                std::printf("case %2d: %s\n", k, scriptedCases[size_t(k)].name.c_str());
            }
            for (int f = 0; f < sequenceFrames; ++f)
            {
                const Step step = scripted ? scriptedCases[size_t(k)].steps[size_t(f)] : generator.Next();
                held = havePrevious && SameFrame(step, previous) ? held + 1 : 0;
                previous = step;
                havePrevious = true;
                // A fade begun on this frame can run for its duration (and the
                // frame it lands on): no held frame up to then is "nothing moved".
                if (LongestFade(step.config) > 0.0f)
                {
                    fadeUntil = std::max(fadeUntil, f + int(std::ceil(LongestFade(step.config) / DT)) + 2);
                }
                ++framesDrawn;
                intensityFrames += step.intensityMoved;
                extraFrames += ExtraCount(step.config) > 0;
                mostRects = std::max(mostRects, ExtraCount(step.config) + 1);
                for (Run &run : runs)
                {
                    if (scripted && run.takesShortcuts)
                    {
                        for (const std::shared_ptr<BaseRenderer> &r : run.effect->GetRenderers())
                        {
                            if (const std::shared_ptr<NeonRenderer> neon = std::dynamic_pointer_cast<NeonRenderer>(r))
                            {
                                neon->SetBypass(step.shortcutBypass | run.bypass);
                            }
                        }
                    }
                    run.effect->SetConfig(step.config);
                    run.effect->Update(DT);
                    run.frame = run.record
                                    ? RenderOnceCounted(*run.effect, step.viewport.x, step.viewport.y, run.passCounts)
                                    : RenderOnce(*run.effect, step.viewport.x, step.viewport.y);
                    if (digest)
                    {
                        HashRunFrame(run);
                    }
                }

                skipChecks(k, f, held, f <= fadeUntil, step);
                // Which runs are out of bounds on this frame.
                std::vector<bool> failed(runs.size(), false);
                for (size_t r = 1; r < runs.size(); ++r)
                {
                    Run &run = runs[r];
                    const Run &reference = runs[run.against];
                    if (run.skipIntensityMoved && step.intensityMoved)
                    {
                        continue;
                    }
                    long framePixels = 0;
                    long bufferTexels = 0;
                    const int frameDiff = FrameDifference(run.frame, reference.frame, framePixels);
                    const int bufferDiff = BufferDifference(*run.probe, *reference.probe, bufferTexels);
                    run.worstFrame = std::max(run.worstFrame, frameDiff);
                    run.worstBuffer = std::max(run.worstBuffer, bufferDiff);
                    if (!step.intensityMoved)
                    {
                        run.worstStillFrame = std::max(run.worstStillFrame, frameDiff);
                    }
                    int tolerance = 0;
                    if (run.bound == Bound::NORMAL)
                    {
                        tolerance = step.intensityMoved ? INTENSITY_TOLERANCE : NORMAL_TOLERANCE;
                    }
                    const bool bad = frameDiff > tolerance || bufferDiff > tolerance || bufferDiff < 0;
                    if (!bad)
                    {
                        continue;
                    }
                    failed[r] = true;
                    ++run.failures;
                    if (run.failures <= REPORT_LIMIT)
                    {
                        std::printf("  %-18s seq %d frame %3d: frame max %d (%ld px), buffer %s%d (%ld texels), "
                                    "bound %d\n      events: %s\n      config: %s\n",
                                    run.name.c_str(), k, f, frameDiff, framePixels,
                                    bufferDiff < 0 ? "READY/SIZE MISMATCH " : "", bufferDiff, bufferTexels,
                                    tolerance, step.events.c_str(), Describe(step).c_str());
                    }
                    if (!dumpDir.empty() && run.failures <= REPORT_LIMIT)
                    {
                        char name[256];
                        std::snprintf(name, sizeof(name), "%s/seq%02d_f%03d_", dumpDir.c_str(), k, f);
                        WritePNG4(std::string(name) + run.name + ".png", run.frame, step.viewport.x,
                                  step.viewport.y);
                        WritePNG4(std::string(name) + reference.name + ".png", reference.frame, step.viewport.x,
                                  step.viewport.y);
                        // And both shared buffers, over transparent black.
                        if (run.probe->IsReady())
                        {
                            WritePNG4(std::string(name) + run.name + "_buffer.png", BufferPixels(*run.probe),
                                      run.probe->GetTexels().x, run.probe->GetTexels().y);
                        }
                        if (reference.probe->IsReady())
                        {
                            WritePNG4(std::string(name) + reference.name + "_buffer.png", BufferPixels(*reference.probe),
                                      reference.probe->GetTexels().x, reference.probe->GetTexels().y);
                        }
                    }
                }
                // Attribution: the isolating runs of a failed main run's class
                // that this frame passes - bypassing that skip cleared it.
                if (isolate && ((failed[1] && runs[1].failures <= REPORT_LIMIT) ||
                                (failed[2] && runs[2].failures <= REPORT_LIMIT)))
                {
                    std::string cleared;
                    for (size_t r = firstIsolating; r < runs.size(); ++r)
                    {
                        const bool exactClass = runs[r].bound == Bound::EXACT;
                        if (!failed[r] && ((exactClass && failed[1]) || (!exactClass && failed[2])))
                        {
                            cleared += " " + runs[r].name;
                        }
                    }
                    std::printf("      cleared by:%s\n", cleared.empty() ? " (none - more than one skip)" : cleared.c_str());
                }
            }
            if (digest)
            {
                // One line per run, so two builds' outputs compare with grep + diff.
                for (Run &run : runs)
                {
                    std::printf("DIGEST seq %d %s %016llx\n", k, run.name.c_str(),
                                static_cast<unsigned long long>(run.digest));
                    HashBytes(run.totalDigest, &run.digest, sizeof(run.digest));
                }
            }
            std::printf("sequence %2d done\n", k);
            std::fflush(stdout);
        }

        std::printf("\n%ld frames, %ld with the intensity moving, %ld with extra rects (most rects at once: %d)\n", framesDrawn,
                    intensityFrames, extraFrames, mostRects);
        std::printf("%-20s %8s %10s %10s %8s %s\n", "run", "bound", "frame max", "(int held)", "buffer", "failures");
        if (digest)
        {
            for (const Run &run : runs)
            {
                std::printf("DIGEST total %s %016llx\n", run.name.c_str(),
                            static_cast<unsigned long long>(run.totalDigest));
            }
        }
        int failures = 0;
        for (size_t r = 1; r < runs.size(); ++r)
        {
            const Run &run = runs[r];
            std::printf("%-20s %8s %10d %10d %8d %d%s\n", run.name.c_str(),
                        run.bound == Bound::EXACT ? "exact" : "2 / 6", run.worstFrame, run.worstStillFrame,
                        run.worstBuffer, run.failures, run.failures ? "!" : "");
            // The isolated runs say which skip a failure comes from; only the
            // two main runs decide the exit code.
            if (r < firstIsolating)
            {
                failures += run.failures;
            }
        }
        // The skip checks' account. Vacuity: with a whole run to judge (not a
        // replay of a few frames) each count must be above 0.
        int skipFailures = 0;
        for (size_t r = 1; r <= 2; ++r)
        {
            const Run &run = runs[r];
            std::printf("skip checks, %-6s: %ld frame(s) with nothing moved checked for offscreen draws, %ld held frame(s) "
                        "(%ld under a rotating hue) checked for coverage bakes, %ld changed frame(s) drew passes (the "
                        "counter's control); %d failure(s)\n",
                        run.name.c_str(), run.zeroChecked, run.coverChecked, run.hueCoverChecked, run.changedWithDraws,
                        run.skipFailures);
            skipFailures += run.skipFailures;
            if (framesDrawn >= 50 && (run.zeroChecked == 0 || run.coverChecked == 0 || run.hueCoverChecked == 0 ||
                                       run.changedWithDraws == 0))
            {
                std::printf("  %s: a skip check judged nothing - the assertion would pass vacuously\n", run.name.c_str());
                ++skipFailures;
            }
        }
        failures += skipFailures;
        NeonTools::PassRecorder::Release();
        int isolationFailures = 0;
#ifdef NEON_SCALE_CHECK_INSTANCES
        if (only < 0)
        {
            isolationFailures = RectIsolationCheck() + TileIsolationCheck();
            failures += isolationFailures;
        }
#endif
        if (failures)
        {
            std::printf("FAIL: %d frame(s) out of bounds. Replay one with --only K (add --isolate to name the skip). "
                        "See tools/neon-scale-check/README.md.\n",
                        failures);
            return 1;
        }
        std::printf("PASS\n");
        return 0;
    }
}
