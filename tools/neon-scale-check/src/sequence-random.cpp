#include "sequence-steps.h"

#include "config-shapes.h"
#include "scenes.h"

#include <algorithm>
#include <cmath>
#include <random>
#include <string>
#include <vector>

namespace NeonScaleCheck
{
    namespace
    {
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

        /// A config animated by one field over a stretch of frames.
        typedef struct Anim
        {
            int frames = 0; ///< Left to run; 0 when idle.
            float rate = 0.0f;
            int index = 0;
            glm::vec2 velocity{0.0f};
        } Anim;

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
                Shape shape;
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
                config.shapes.resize(1);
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
                RectGeometry &g = c.shapes[0].geometry;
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
                return Extra{c.neon.rects[0], c.shapes[0]};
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
                mExtras.Advance(mViewport, step.config, step.events, step.intensityMoved);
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
                RectGeometry &g = mConfig.shapes[0].geometry;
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
                RectGeometry &g = mConfig.shapes[0].geometry;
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
                RectGeometry &g = mConfig.shapes[0].geometry;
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
                    mConfig.shapes[0].glowSide = GlowSide(mRng.Pick(3));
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
                    mConfig.shapes[0].glowSideSoftness = mRng.Chance(0.3f) ? 0.0f : mRng.Uniform(0.5f, 8.0f);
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
    }

    std::vector<Step> BuildRandomSequence(uint32_t seed, int maxExtras, int initialExtras, int frames)
    {
        SequenceGenerator generator(seed, maxExtras, initialExtras);
        std::vector<Step> steps;
        for (int i = 0; i < frames; ++i)
        {
            steps.push_back(generator.Next());
        }
        return steps;
    }
}
