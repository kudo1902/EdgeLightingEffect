#include "presets-cases.h"
#include "config-shapes.h"

#include "presets-cases-common.h"
#include "scenes.h"

#include "animation/animation-group.h"
#include "animation/animation.h"
#include "animation/easing-function.h"
#include "animation/field-bound-animation.h"
#include "animation/modulator.h"
#include "util/light-ids.h"
#include "animation/animation-recipes.h"

#include <algorithm>
#include <cmath>
#include <memory>

namespace NeonScaleCheck
{
    namespace
    {
        using namespace EdgeLighting;
        typedef EasingFunction::Curve CurveFn;

        // ---------------------------------------------------------------
        // Preset factories: ONE construction per function. B5c swapped the
        // subclass for its recipe here and nowhere else.
        // ---------------------------------------------------------------

        AnimationPtr MakeIntensityPulseDefault() { return MakeIntensityPulse(); }
        AnimationPtr MakeIntensityPulseCustom() { return MakeIntensityPulse(0.5f, 0.2f, 1.5f); }
        AnimationPtr MakeIntensityStrobeDefault() { return MakeIntensityStrobe(); }
        AnimationPtr MakeIntensityStrobeCustom() { return MakeIntensityStrobe(0.2f, 0.1f, 1.2f); }
        AnimationPtr MakeIntensityFadeInDefault() { return MakeIntensityFadeIn(); }
        AnimationPtr MakeIntensityFadeInCustom() { return MakeIntensityFadeIn(1.8f, 1.5f, EasingFunction::InOutSine); }
        AnimationPtr MakeIntensityFadeOutDefault() { return MakeIntensityFadeOut(); }
        AnimationPtr MakeIntensityFadeOutCustom() { return MakeIntensityFadeOut(1.4f, 1.2f, EasingFunction::Linear); }
        AnimationPtr MakeGlowRadiusBreathDefault() { return MakeGlowRadiusBreath(); }
        AnimationPtr MakeGlowRadiusBreathCustom() { return MakeGlowRadiusBreath(1.0f, 6.0f, 30.0f); }
        AnimationPtr MakeBloomPulseDefault() { return MakeBloomPulse(); }
        AnimationPtr MakeBloomPulseCustom() { return MakeBloomPulse(0.8f, 0.2f, 1.2f); }
        AnimationPtr MakeHueReverseDefault() { return MakeHueRotationReverse(); }
        AnimationPtr MakeHueReverseCustom() { return MakeHueRotationReverse(0.9f, 1.0f); }
        AnimationPtr MakeHueEaseReverseDefault() { return MakeHueRotationEaseReverse(); }
        AnimationPtr MakeHueEaseReverseCustom() { return MakeHueRotationEaseReverse(1.2f, 1.5f); }
        AnimationPtr MakeSegmentTravelDefault() { return MakeSegmentTravel(); }
        AnimationPtr MakeSegmentTravelCustom() { return MakeSegmentTravel(1.0f, 0.3f, 2.5f, 3); }
        AnimationPtr MakeSegmentBounceDefault() { return MakeSegmentBounce(); }
        AnimationPtr MakeSegmentBounceCustom() { return MakeSegmentBounce(1.0f, 0.3f, 2.0f, 2); }
        AnimationPtr MakeOutlineTracerDefault() { return MakeOutlineTracer(); }
        AnimationPtr MakeOutlineTracerCustom() { return MakeOutlineTracer(1.0f, EasingFunction::Linear, 1.4f); }
        AnimationPtr MakeOutlineCollapseDefault() { return MakeOutlineCollapse(); }
        AnimationPtr MakeOutlineCollapseCustom() { return MakeOutlineCollapse(1.0f, EasingFunction::OutCubic); }
        AnimationPtr MakeArcWipeDefault() { return MakeArcWipe(); }
        AnimationPtr MakeArcWipeCustom() { return MakeArcWipe(1.0f, 0.2f, 0.7f, 0.4f, EasingFunction::OutCubic); }
        AnimationPtr MakeArcWipeLoop()
        {
            auto a = MakeArcWipe(1.0f, 0.1f, 0.1f, 0.5f, EasingFunction::InOutQuad);
            a->SetPlaybackMode(PlaybackMode::LOOP);
            return a;
        }
        AnimationPtr MakeIntensityCurveDefault()
        {
            return MakeIntensityCurve(std::make_shared<Oscillator>(1.3f, 0.3f, 1.4f));
        }
        AnimationPtr MakeIntensityCurveTimed()
        {
            return MakeIntensityCurve(std::make_shared<Ease>(0.2f, 1.6f, 1.0f, EasingFunction::OutCubic), 1.0f);
        }
        AnimationPtr MakeGlowRadiusCurveDefault()
        {
            return MakeGlowRadiusCurve(std::make_shared<Oscillator>(0.7f, 5.0f, 25.0f, 0.25f, Waveform::TRIANGLE));
        }
        AnimationPtr MakeGlowRadiusCurveTimed()
        {
            return MakeGlowRadiusCurve(std::make_shared<Ease>(4.0f, 30.0f, 1.0f, EasingFunction::InCubic), 1.0f);
        }
        AnimationPtr MakeBloomCurveDefault()
        {
            return MakeBloomStrengthCurve(std::make_shared<Oscillator>(0.9f, 0.1f, 1.1f));
        }
        AnimationPtr MakeBloomCurveTimed()
        {
            return MakeBloomStrengthCurve(std::make_shared<Ease>(0.1f, 1.2f, 1.0f, EasingFunction::InOutCubic), 1.0f);
        }
        AnimationPtr MakeHueRateCurveDefault()
        {
            return MakeHueRotationRateCurve(std::make_shared<Oscillator>(0.25f, -0.8f, 0.8f));
        }
        AnimationPtr MakeHueRateCurveTimed()
        {
            return MakeHueRotationRateCurve(std::make_shared<Ease>(0.0f, 1.0f, 1.0f, EasingFunction::Linear), 1.0f);
        }

        /// The demo's own EdgeExpand (demo/src/animation-presets.h), copied:
        /// it is demo code, which the tool cannot include.
        class EdgeExpand : public Animation
        {
        public:
            EdgeExpand(float duration = 1.5f, EasingFunction::Curve curve = EasingFunction::OutCubic)
                : Animation(duration), mCurve(curve) {}

            void ApplyAt(Config &cfg, double elapsed, ChannelComposer *) const override
            {
                float dur = GetDuration();
                float p = dur > 0.0f ? std::min(std::max(static_cast<float>(elapsed) / dur, 0.0f), 1.0f) : 1.0f;
                if (mCurve)
                {
                    p = mCurve(p);
                }
                NeonRectConfig *rect = cfg.GetNeonRect(GetNeonTarget());
                if (!rect)
                {
                    return;
                }
                const RectGeometry geometry = ToolShapes::ShapeOf(cfg, *rect).geometry;
                const float w = geometry.width;
                const float h = geometry.height;
                const float r = std::min(std::max(geometry.cornerRadius, 0.0f), 0.5f * std::min(w, h));
                const float arcPx = 1.5707963f * r;
                const float perimeter = std::max(2.0f * (w + h - 4.0f * r) + 4.0f * arcPx, 1e-3f);
                const float ws = std::max(w - 2.0f * r, 0.0f) / perimeter;
                const float hs = std::max(h - 2.0f * r, 0.0f) / perimeter;
                const float arcLen = arcPx / perimeter;
                const float centres[4] = {0.5f * ws, ws + arcLen + 0.5f * hs, ws + hs + 2.0f * arcLen + 0.5f * ws,
                                          2.0f * ws + hs + 3.0f * arcLen + 0.5f * hs};
                const float lengths[4] = {ws + arcLen, hs + arcLen, ws + arcLen, hs + arcLen};
                const bool ccw = geometry.winding == Winding::COUNTER_CLOCKWISE;
                if (rect->arcs.empty())
                {
                    LightIds::Add(rect->arcs, Arc{}, MAX_ARCS);
                }
                const Arc proto = rect->arcs[0];
                rect->arcs.resize(std::min<size_t>(rect->arcs.size(), 4));
                for (; rect->arcs.size() < 4;)
                {
                    LightIds::Add(rect->arcs, proto, MAX_ARCS);
                }
                for (int i = 0; i < 4; ++i)
                {
                    const float c = ccw ? 1.0f - centres[i] : centres[i];
                    const float len = p * lengths[i];
                    float start = c - 0.5f * len;
                    start -= std::floor(start);
                    Arc &a = rect->arcs[i];
                    a.start = start;
                    a.length = len;
                }
            }

            void CaptureBaseline(const Config &cfg) override { mSavedArcs = cfg.GetNeonRectOrDefault(GetNeonTarget()).arcs; }

        protected:
            void RestoreBaseline(Config &cfg) const override
            {
                if (NeonRectConfig *rect = cfg.GetNeonRect(GetNeonTarget()))
                {
                    rect->arcs = mSavedArcs;
                }
            }

        private:
            EasingFunction::Curve mCurve;
            std::vector<Arc> mSavedArcs;
        };

        AnimationPtr MakeEdgeExpand() { return std::make_shared<EdgeExpand>(1.5f, EasingFunction::OutCubic); }

        // The demo's presets that are neither a single library class nor
        // EdgeExpand, constructed as CreateAnimation does.
        AnimationPtr MakeDemoHeartbeat()
        {
            auto seq = std::make_shared<Sequence>();
            seq->Append(std::make_shared<Ease>(0.30f, 1.00f, 0.08f, EasingFunction::OutCubic), 0.08f);
            seq->Append(std::make_shared<Ease>(1.00f, 0.45f, 0.10f, EasingFunction::InCubic), 0.10f);
            seq->Append(std::make_shared<Ease>(0.45f, 1.00f, 0.08f, EasingFunction::OutCubic), 0.08f);
            seq->Append(std::make_shared<Ease>(1.00f, 0.30f, 0.20f, EasingFunction::InCubic), 0.20f);
            seq->Append(std::make_shared<Constant>(0.30f), 0.54f);
            seq->SetLoop(true);
            return MakeIntensityCurve(seq);
        }
        AnimationPtr MakeDemoShimmer()
        {
            auto group = std::make_shared<AnimationGroup>();
            group->Add(MakeIntensityPulse(0.5f, 0.65f, 1.0f));
            group->Add(MakeGlowRadiusBreath(0.5f, 5.0f, 10.0f));
            return group;
        }
        AnimationPtr MakeDemoAurora()
        {
            auto group = std::make_shared<AnimationGroup>();
            group->Add(MakeIntensityPulse(10.0f, 0.75f, 1.00f));
            group->Add(MakeGlowRadiusBreath(1.0f / 0.15f, 8.0f, 24.0f));
            group->Add(MakeBloomPulse(5.0f, 0.20f, 0.70f));
            return group;
        }
        AnimationPtr MakeDemoLensOrbit()
        {
            auto anim = std::make_shared<FieldBoundAnimation>();
            anim->Bind(FieldId::LENS_FLARE_PERIMETER_POSITION,
                           std::make_shared<Oscillator>(1.0f / 6.0f, 0.0f, 1.0f, 0.0f, Waveform::SAWTOOTH));
            return anim;
        }
        AnimationPtr MakeDemoLensBounce()
        {
            auto anim = std::make_shared<FieldBoundAnimation>();
            anim->Bind(FieldId::LENS_FLARE_PERIMETER_POSITION,
                           std::make_shared<Oscillator>(1.0f / 5.0f, 0.0f, 1.0f, 0.0f, Waveform::TRIANGLE));
            return anim;
        }
        AnimationPtr MakeDemoLensPulse()
        {
            auto anim = std::make_shared<FieldBoundAnimation>();
            anim->Bind(FieldId::LENS_FLARE_INTENSITY, std::make_shared<Oscillator>(1.0f / 2.0f, 0.5f, 1.4f));
            return anim;
        }
        AnimationPtr MakeDemoLensSweep()
        {
            auto anim = std::make_shared<FieldBoundAnimation>();
            anim->Bind(FieldId::LENS_FLARE_PERIMETER_POSITION,
                           std::make_shared<Oscillator>(1.0f / 8.0f, 0.0f, 1.0f, 0.0f, Waveform::SAWTOOTH));
            anim->Bind(FieldId::LENS_FLARE_INTENSITY, std::make_shared<Oscillator>(1.0f / 2.5f, 0.6f, 1.3f));
            anim->Bind(FieldId::LENS_FLARE_SIZE, std::make_shared<Oscillator>(1.0f / 3.5f, 0.85f, 1.4f));
            return anim;
        }

        // FieldBoundAnimation cases.
        AnimationPtr MakeFieldScalar()
        {
            return std::make_shared<FieldBoundAnimation>(FieldId::NEON_RECT_INTENSITY,
                                                         std::make_shared<Oscillator>(0.8f, 0.3f, 1.6f));
        }
        AnimationPtr MakeFieldTwoLocked()
        {
            auto a = std::make_shared<FieldBoundAnimation>(1.5f, PlaybackMode::LOOP);
            a->Bind(FieldId::NEON_RECT_GLOW_RADIUS, std::make_shared<Oscillator>(1.0f / 1.5f, 6.0f, 26.0f));
            a->Bind(FieldId::NEON_RECT_BLOOM_STRENGTH, std::make_shared<Oscillator>(2.0f / 1.5f, 0.1f, 1.0f));
            return a;
        }
        AnimationPtr MakeFieldSegment()
        {
            auto a = std::make_shared<FieldBoundAnimation>();
            a->Bind(FieldId::NEON_RECT_SEGMENT_POSITION, FieldIndex{0, 1, 0}, std::make_shared<Oscillator>(0.4f, 0.0f, 1.0f, 0.0f, Waveform::SAWTOOTH));
            a->Bind(FieldId::NEON_RECT_SEGMENT_BOOST, FieldIndex{0, 1, 0}, std::make_shared<Oscillator>(1.1f, 1.0f, 5.0f));
            a->Bind(FieldId::NEON_RECT_SEGMENT_LENGTH, FieldIndex{0, 2, 0}, std::make_shared<Oscillator>(0.6f, 0.02f, 0.2f));
            return a;
        }
        AnimationPtr MakeFieldSegmentPastCount()
        {
            auto a = std::make_shared<FieldBoundAnimation>();
            a->Bind(FieldId::NEON_RECT_SEGMENT_POSITION, FieldIndex{0, 4, 0}, std::make_shared<Constant>(0.5f));
            a->Bind(FieldId::NEON_RECT_SEGMENT_BOOST, FieldIndex{0, 4, 0}, std::make_shared<Constant>(3.0f));
            a->Bind(FieldId::NEON_RECT_SEGMENT_LENGTH, FieldIndex{0, 4, 0}, std::make_shared<Constant>(0.1f));
            return a;
        }
        AnimationPtr MakeFieldArc()
        {
            auto a = std::make_shared<FieldBoundAnimation>();
            a->Bind(FieldId::NEON_RECT_ARC_START, FieldIndex{0, 1, 0}, std::make_shared<Oscillator>(0.3f, 0.0f, 1.0f, 0.0f, Waveform::SAWTOOTH));
            a->Bind(FieldId::NEON_RECT_ARC_LENGTH, FieldIndex{0, 2, 0}, std::make_shared<Oscillator>(0.7f, 0.05f, 0.5f));
            a->Bind(FieldId::NEON_RECT_ARC_INTENSITY, FieldIndex{0, 3, 0}, std::make_shared<Oscillator>(1.3f, 0.2f, 1.5f));
            return a;
        }
        AnimationPtr MakeFieldStops()
        {
            auto a = std::make_shared<FieldBoundAnimation>();
            a->Bind(FieldId::NEON_RECT_SEGMENT_STOP_COLOR, FieldIndex{0, 1, 0}, 0, std::make_shared<Oscillator>(0.9f, 0.0f, 1.0f));
            a->Bind(FieldId::NEON_RECT_SEGMENT_STOP_POSITION, FieldIndex{0, 1, 1}, std::make_shared<Oscillator>(0.5f, 0.3f, 0.9f));
            a->Bind(FieldId::NEON_RECT_ARC_STOP_COLOR, FieldIndex{0, 1, 1}, 1, std::make_shared<Oscillator>(0.7f, 0.1f, 1.0f));
            a->Bind(FieldId::NEON_RECT_ARC_STOP_COLOR, FieldIndex{0, 1, 0}, 3, std::make_shared<Oscillator>(1.1f, 0.4f, 1.0f));
            return a;
        }
        AnimationPtr MakeFieldSegmentById()
        {
            auto a = std::make_shared<FieldBoundAnimation>();
            a->Bind(FieldId::NEON_RECT_SEGMENT_POSITION, FieldIndex{0, 7, 0}, std::make_shared<Oscillator>(0.5f, 0.0f, 1.0f, 0.0f, Waveform::SAWTOOTH));
            a->Bind(FieldId::NEON_RECT_SEGMENT_BOOST, FieldIndex{0, 7, 0}, std::make_shared<Oscillator>(1.0f, 1.0f, 4.0f));
            a->Bind(FieldId::NEON_RECT_SEGMENT_STOP_COLOR, FieldIndex{0, 7, 0}, 2, std::make_shared<Oscillator>(0.8f, 0.0f, 1.0f));
            a->Bind(FieldId::NEON_RECT_SEGMENT_BOOST, FieldIndex{0, 99, 0}, std::make_shared<Constant>(9.0f)); // no such id
            return a;
        }
        AnimationPtr MakeFieldSpotlight()
        {
            auto a = std::make_shared<FieldBoundAnimation>();
            a->Bind(FieldId::SPOTLIGHT_LAMP_ANGLE, FieldIndex{0, 0, 0}, std::make_shared<Oscillator>(0.25f, 20.0f, 160.0f));
            a->Bind(FieldId::SPOTLIGHT_LAMP_INTENSITY, FieldIndex{0, 0, 0}, std::make_shared<Oscillator>(0.9f, 0.4f, 1.3f));
            a->Bind(FieldId::SPOTLIGHT_LAMP_POSITION, FieldIndex{0, 1, 0}, 0, std::make_shared<Oscillator>(0.2f, 100.0f, 380.0f));
            a->Bind(FieldId::SPOTLIGHT_LAMP_TINT, FieldIndex{0, 1, 0}, 0, std::make_shared<Oscillator>(0.6f, 0.3f, 1.0f));
            a->Bind(FieldId::SPOTLIGHT_LAMP_BEAM_ANGLE, FieldIndex{0, 1, 0}, std::make_shared<Oscillator>(0.4f, 10.0f, 40.0f));
            a->Bind(FieldId::SPOTLIGHT_LAMP_ANGLE, FieldIndex{0, 5, 0}, std::make_shared<Constant>(45.0f)); // no such lamp
            return a;
        }
        AnimationPtr MakeFieldOneShot()
        {
            auto a = std::make_shared<FieldBoundAnimation>(0.8f, PlaybackMode::ONE_SHOT);
            a->Bind(FieldId::NEON_RECT_INTENSITY, std::make_shared<Ease>(0.2f, 1.7f, 0.8f, EasingFunction::OutCubic));
            a->Bind(FieldId::NEON_RECT_LINE_WIDTH, std::make_shared<Ease>(1.0f, 6.0f, 0.8f, EasingFunction::Linear));
            return a;
        }
        AnimationPtr MakeFieldHueRate()
        {
            auto a = std::make_shared<FieldBoundAnimation>();
            a->Bind(FieldId::NEON_RECT_HUE_ROTATION_RATE, std::make_shared<Oscillator>(0.3f, -0.6f, 0.9f));
            a->Bind(FieldId::NEON_RECT_FILAMENT_FALLOFF, std::make_shared<Oscillator>(0.5f, 1.0f, 3.0f));
            return a;
        }
        AnimationPtr MakeGroupMixed()
        {
            auto group = std::make_shared<AnimationGroup>();
            group->Add(MakeIntensityPulseCustom());
            group->Add(MakeFieldSegment());
            group->Add(MakeArcWipeCustom());
            return group;
        }

        // ---------------------------------------------------------------
        // Start configs.
        // ---------------------------------------------------------------

        Config StartTwoRects()
        {
            Config c = StartBase();
            const NeonRectConfig first = c.neon.rects[0]; // not a reference into the vector assign refills
            c.neon.rects.assign(1, first);
            ToolShapes::ShapeData shape1 = ToolShapes::ShapeAt(c, 0);
            shape1.geometry.width = 200.0f;
            shape1.geometry.height = 110.0f;
            shape1.geometry.position = glm::vec2(200.0f, 120.0f);
            ToolShapes::AddRectOnShape(c, first, shape1); // shape id 2, rect 1 on it
            NeonRectConfig &r1 = c.neon.rects[1];
            r1.intensity = 1.2f;
            r1.glowRadius = 18.0f;
            LightIds::Add(r1.segmentBoosts, MakeSegment(0.4f, 0.1f, false), MAX_SEGMENT_BOOSTS);
            return c;
        }

        Config StartFlare()
        {
            Config c = StartBase();
            c.lensFlare.enable = true;
            return c;
        }

        Config StartSpot()
        {
            Config c = StartBase();
            c.spotlight.lamps.assign(2, SpotLight());
            c.spotlight.lamps[0].position = glm::vec2(60.0f, 30.0f);
            c.spotlight.lamps[0].angle = 60.0f;
            c.spotlight.lamps[1].position = glm::vec2(420.0f, 40.0f);
            c.spotlight.lamps[1].angle = 120.0f;
            return c;
        }

        Config StartSegmentById()
        {
            Config c = StartBase();
            SegmentBoost s = MakeSegment(0.2f, 0.1f, true);
            s.id = 7;
            c.neon.rects[0].segmentBoosts.push_back(s);
            return c;
        }

        /// A case of one animation made by @p make, on @p start.
        template <AnimationPtr (*MAKE)()>
        PresetCase One(const Config &start)
        {
            return Simple(start, {MAKE()});
        }

        // ---------------------------------------------------------------
        // Composition cases: the library's behaviour today.
        // ---------------------------------------------------------------

        PresetCase PausedCase()
        {
            PresetCase c = Simple(StartSegments(2), {MakeSegmentTravelCustom(), MakeIntensityPulseCustom()});
            c.hook = [](int frame, EdgeLightingEffect &, const std::vector<AnimationPtr> &anims) {
                if (frame == 30)
                {
                    anims[0]->Pause();
                }
                if (frame == 50)
                {
                    anims[1]->Pause();
                }
                if (frame == 70)
                {
                    anims[0]->Play();
                    anims[1]->Play();
                }
            };
            return c;
        }

        PresetCase SeekCase()
        {
            PresetCase c = Simple(StartArcs(1), {MakeOutlineTracerCustom(), MakeIntensityPulseCustom(), MakeIntensityFadeInCustom()});
            c.hook = [](int frame, EdgeLightingEffect &, const std::vector<AnimationPtr> &anims) {
                if (frame == 20)
                {
                    anims[0]->SetElapsed(0.7);
                    anims[1]->SetProgress(0.3f);
                }
                if (frame == 60)
                {
                    anims[0]->SetProgress(0.1f);
                    anims[1]->SetElapsed(0.0);
                    anims[2]->SetProgress(0.5f);
                }
                if (frame == 90)
                {
                    anims[2]->SetElapsed(-1.0);
                    anims[0]->SetProgress(2.0f);
                }
            };
            return c;
        }

        PresetCase SpeedCase(float speed)
        {
            PresetCase c = Simple(StartSegments(1), {MakeIntensityPulseCustom(), MakeSegmentTravelCustom(), MakeOutlineTracerCustom()});
            for (const AnimationPtr &a : c.animations)
            {
                a->SetSpeed(speed);
            }
            return c;
        }

        PresetCase DurationChangeCase()
        {
            PresetCase c = Simple(StartArcs(1), {MakeIntensityPulseDefault(), MakeIntensityFadeInCustom(), MakeArcWipeCustom(),
                                                 MakeSegmentTravelDefault(), MakeOutlineTracerCustom()});
            c.hook = [](int frame, EdgeLightingEffect &, const std::vector<AnimationPtr> &anims) {
                if (frame == 25)
                {
                    anims[0]->SetDuration(0.5f);
                    anims[1]->SetDuration(0.7f);
                    anims[2]->SetDuration(2.0f);
                    anims[3]->SetDuration(1.0f);
                    anims[4]->SetDuration(3.0f);
                }
            };
            return c;
        }

        PresetCase TargetCase(int target)
        {
            const Config start = StartTwoRects();
            auto group = std::make_shared<AnimationGroup>();
            group->Add(MakeIntensityPulseCustom());
            group->Add(MakeSegmentTravelCustom());
            group->Add(MakeOutlineTracerCustom());
            group->Add(MakeFieldTwoLocked());
            group->SetNeonTarget(target);
            return Simple(start, {group});
        }

        PresetCase TargetMixedCase()
        {
            auto a = MakeEdgeExpand();
            a->SetNeonTarget(1);
            auto b = MakeFieldSegment();
            b->SetNeonTarget(1);
            auto c = MakeIntensityStrobeCustom();
            c->SetNeonTarget(0);
            auto d = MakeBloomPulseCustom();
            d->SetNeonTarget(7);
            return Simple(StartTwoRects(), {a, b, c, d});
        }

        PresetCase IrregularCase()
        {
            PresetCase c = Simple(StartSegments(1), {MakeIntensityPulseCustom(), MakeSegmentTravelCustom(), MakeArcWipeCustom(),
                                                     MakeFieldTwoLocked(), MakeHueReverseCustom()});
            c.dts = {1.0f / 60.0f, 1.0f / 30.0f, 0.004f, 0.05f, 0.0f, 1.0f / 144.0f, 0.0333f, 0.012f, 0.1f, 1.0f / 90.0f};
            return c;
        }

        PresetCase LateAttachCase()
        {
            PresetCase c = Simple(StartBase(), {MakeIntensityPulseCustom(), MakeGlowRadiusBreathCustom(), MakeBloomPulseCustom()});
            c.playAtStart = false;
            c.hook = [](int frame, EdgeLightingEffect &effect, const std::vector<AnimationPtr> &anims) {
                if (frame == 30)
                {
                    anims[0]->Play();
                }
                if (frame == 50)
                {
                    anims[1]->Play();
                    effect.Detach(anims[0]);
                }
                if (frame == 80)
                {
                    anims[2]->Play();
                    anims[1]->Stop();
                }
            };
            return c;
        }

        PresetCase RestartCase()
        {
            auto a = MakeOutlineTracer(0.6f, EasingFunction::OutCubic, 1.0f);
            a->SetPlaybackMode(PlaybackMode::ONE_SHOT);
            PresetCase c = Simple(StartArcs(2), {a});
            c.hook = [](int frame, EdgeLightingEffect &, const std::vector<AnimationPtr> &anims) {
                if (frame == 50 || frame == 90)
                {
                    anims[0]->Play(); // from STOPPED: restarts at 0
                }
            };
            return c;
        }

        std::vector<PresetCaseEntry> BuildTable()
        {
            std::vector<PresetCaseEntry> t;

            // The 17 recipes of animation-recipes.h (once classes), default and non-default.
            t.push_back({"lib.IntensityPulse.default", []() { return One<MakeIntensityPulseDefault>(StartBase()); }});
            t.push_back({"lib.IntensityPulse.custom", []() { return One<MakeIntensityPulseCustom>(StartBase()); }});
            t.push_back({"lib.IntensityStrobe.default", []() { return One<MakeIntensityStrobeDefault>(StartBase()); }});
            t.push_back({"lib.IntensityStrobe.custom", []() { return One<MakeIntensityStrobeCustom>(StartBase()); }});
            t.push_back({"lib.IntensityFadeIn.default", []() { return One<MakeIntensityFadeInDefault>(StartBase()); }});
            t.push_back({"lib.IntensityFadeIn.custom", []() { return One<MakeIntensityFadeInCustom>(StartBase()); }});
            t.push_back({"lib.IntensityFadeOut.default", []() { return One<MakeIntensityFadeOutDefault>(StartBase()); }});
            t.push_back({"lib.IntensityFadeOut.custom", []() { return One<MakeIntensityFadeOutCustom>(StartBase()); }});
            t.push_back({"lib.GlowRadiusBreath.default", []() { return One<MakeGlowRadiusBreathDefault>(StartBase()); }});
            t.push_back({"lib.GlowRadiusBreath.custom", []() { return One<MakeGlowRadiusBreathCustom>(StartBase()); }});
            t.push_back({"lib.BloomPulse.default", []() { return One<MakeBloomPulseDefault>(StartBase()); }});
            t.push_back({"lib.BloomPulse.custom", []() { return One<MakeBloomPulseCustom>(StartBase()); }});
            t.push_back({"lib.HueRotationReverse.default", []() { return One<MakeHueReverseDefault>(StartBase()); }});
            t.push_back({"lib.HueRotationReverse.custom", []() { return One<MakeHueReverseCustom>(StartBase()); }});
            t.push_back({"lib.HueRotationEaseReverse.default", []() { return One<MakeHueEaseReverseDefault>(StartBase()); }});
            t.push_back({"lib.HueRotationEaseReverse.custom", []() { return One<MakeHueEaseReverseCustom>(StartBase()); }});
            t.push_back({"lib.IntensityCurve.default", []() { return One<MakeIntensityCurveDefault>(StartBase()); }});
            t.push_back({"lib.IntensityCurve.timed", []() { return One<MakeIntensityCurveTimed>(StartBase()); }});
            t.push_back({"lib.GlowRadiusCurve.default", []() { return One<MakeGlowRadiusCurveDefault>(StartBase()); }});
            t.push_back({"lib.GlowRadiusCurve.timed", []() { return One<MakeGlowRadiusCurveTimed>(StartBase()); }});
            t.push_back({"lib.BloomStrengthCurve.default", []() { return One<MakeBloomCurveDefault>(StartBase()); }});
            t.push_back({"lib.BloomStrengthCurve.timed", []() { return One<MakeBloomCurveTimed>(StartBase()); }});
            t.push_back({"lib.HueRotationRateCurve.default", []() { return One<MakeHueRateCurveDefault>(StartBase()); }});
            t.push_back({"lib.HueRotationRateCurve.timed", []() { return One<MakeHueRateCurveTimed>(StartBase()); }});

            // Structural presets, from configs with fewer and with more elements than they need.
            t.push_back({"lib.SegmentTravel.default.0seg", []() { return One<MakeSegmentTravelDefault>(StartBase()); }});
            t.push_back({"lib.SegmentTravel.default.3seg", []() { return One<MakeSegmentTravelDefault>(StartSegments(3, true)); }});
            t.push_back({"lib.SegmentTravel.custom.index2.1seg", []() { return One<MakeSegmentTravelCustom>(StartSegments(1)); }});
            t.push_back({"lib.SegmentTravel.custom.index2.4seg", []() { return One<MakeSegmentTravelCustom>(StartSegments(4)); }});
            t.push_back({"lib.SegmentBounce.default.0seg", []() { return One<MakeSegmentBounceDefault>(StartBase()); }});
            t.push_back({"lib.SegmentBounce.default.3seg", []() { return One<MakeSegmentBounceDefault>(StartSegments(3)); }});
            t.push_back({"lib.SegmentBounce.custom.index1.0seg", []() { return One<MakeSegmentBounceCustom>(StartBase()); }});
            t.push_back({"lib.OutlineTracer.default.0arc", []() { return One<MakeOutlineTracerDefault>(StartArcs(0)); }});
            t.push_back({"lib.OutlineTracer.default.1arc", []() { return One<MakeOutlineTracerDefault>(StartArcs(1)); }});
            t.push_back({"lib.OutlineTracer.custom.3arc", []() { return One<MakeOutlineTracerCustom>(StartArcs(3, true)); }});
            t.push_back({"lib.OutlineCollapse.default.0arc", []() { return One<MakeOutlineCollapseDefault>(StartArcs(0)); }});
            t.push_back({"lib.OutlineCollapse.default.1arc", []() { return One<MakeOutlineCollapseDefault>(StartArcs(1)); }});
            t.push_back({"lib.OutlineCollapse.custom.3arc", []() { return One<MakeOutlineCollapseCustom>(StartArcs(3)); }});
            t.push_back({"lib.ArcWipe.default.0arc", []() { return One<MakeArcWipeDefault>(StartArcs(0)); }});
            t.push_back({"lib.ArcWipe.default.1arc", []() { return One<MakeArcWipeDefault>(StartArcs(1)); }});
            t.push_back({"lib.ArcWipe.custom.3arc", []() { return One<MakeArcWipeCustom>(StartArcs(3, true)); }});
            t.push_back({"lib.ArcWipe.loop.2arc", []() { return One<MakeArcWipeLoop>(StartArcs(2)); }});

            // The demo's presets (demo/src/animation-presets.h).
            t.push_back({"demo.EdgeExpand.0arc", []() { return One<MakeEdgeExpand>(StartArcs(0)); }});
            t.push_back({"demo.EdgeExpand.1arc", []() { return One<MakeEdgeExpand>(StartArcs(1)); }});
            t.push_back({"demo.EdgeExpand.6arc", []() { return One<MakeEdgeExpand>(StartArcs(6)); }});
            t.push_back({"demo.EdgeExpand.ccw", []() {
                             Config c = StartArcs(1);
                             ToolShapes::Sh(c, 0).geometry.winding = Winding::COUNTER_CLOCKWISE;
                             return One<MakeEdgeExpand>(c);
                         }});
            t.push_back({"demo.Heartbeat", []() { return One<MakeDemoHeartbeat>(StartBase()); }});
            t.push_back({"demo.Shimmer", []() { return One<MakeDemoShimmer>(StartBase()); }});
            t.push_back({"demo.Aurora", []() { return One<MakeDemoAurora>(StartBase()); }});
            t.push_back({"demo.Breathing", []() { return Simple(StartBase(), {MakeIntensityPulse(1.0f / 0.6f, 0.4f, 1.0f)}); }});
            t.push_back({"demo.Strobe", []() { return Simple(StartBase(), {MakeIntensityStrobe(1.0f / 6.0f, 0.0f, 1.0f)}); }});
            t.push_back({"demo.ReverseSweep", []() { return Simple(StartBase(), {MakeHueRotationEaseReverse(0.8f, 6.0f)}); }});
            t.push_back({"demo.FadeIn", []() { return Simple(StartBase(), {MakeIntensityFadeIn(1.0f, 1.5f, EasingFunction::OutCubic)}); }});
            t.push_back({"demo.SegmentTravel", []() { return Simple(StartSegments(1), {MakeSegmentTravel(3.0f, 0.15f, 4.0f)}); }});
            t.push_back({"demo.SegmentBounce", []() { return Simple(StartSegments(1), {MakeSegmentBounce(4.0f, 0.20f, 3.5f)}); }});
            t.push_back({"demo.Comet", []() { return Simple(StartSegments(1), {MakeSegmentTravel(0.6f, 0.05f, 6.0f)}); }});
            t.push_back({"demo.OutlineTracer", []() { return Simple(StartArcs(1), {MakeOutlineTracer(2.0f, EasingFunction::OutCubic)}); }});
            t.push_back({"demo.OutlineTracerWrap", []() { return Simple(StartArcs(1), {MakeOutlineTracer(2.0f, EasingFunction::OutCubic, 1.1f)}); }});
            t.push_back({"demo.OutlineCollapse", []() { return Simple(StartArcs(1), {MakeOutlineCollapse(2.0f, EasingFunction::InCubic)}); }});
            t.push_back({"demo.ArcWipe", []() { return Simple(StartArcs(1), {MakeArcWipe(3.0f, 0.0f, 0.0f, 0.5f, EasingFunction::Linear)}); }});
            t.push_back({"demo.FadeOut", []() { return Simple(StartBase(), {MakeIntensityFadeOut(1.0f, 2.0f, EasingFunction::InCubic)}); }});
            t.push_back({"demo.HueReverse", []() { return Simple(StartBase(), {MakeHueRotationReverse(0.4f, 6.0f)}); }});
            t.push_back({"demo.LensSunOrbit", []() { return One<MakeDemoLensOrbit>(StartFlare()); }});
            t.push_back({"demo.LensSunBounce", []() { return One<MakeDemoLensBounce>(StartFlare()); }});
            t.push_back({"demo.LensFlarePulse", []() { return One<MakeDemoLensPulse>(StartFlare()); }});
            t.push_back({"demo.LensSunSweep", []() { return One<MakeDemoLensSweep>(StartFlare()); }});

            // FieldBoundAnimation and AnimationGroup.
            t.push_back({"field.scalar", []() { return One<MakeFieldScalar>(StartBase()); }});
            t.push_back({"field.two_locked", []() { return One<MakeFieldTwoLocked>(StartBase()); }});
            t.push_back({"field.segment.3seg", []() { return One<MakeFieldSegment>(StartSegments(3)); }});
            t.push_back({"field.segment.0seg", []() { return One<MakeFieldSegment>(StartBase()); }});
            t.push_back({"field.segment.past_count", []() { return One<MakeFieldSegmentPastCount>(StartSegments(1)); }});
            t.push_back({"field.arc.3arc", []() { return One<MakeFieldArc>(StartArcs(3)); }});
            t.push_back({"field.arc.1arc", []() { return One<MakeFieldArc>(StartArcs(1)); }});
            t.push_back({"field.stops", []() {
                             Config c = StartSegments(1, true);
                             c.neon.rects[0].arcs.clear();
                             LightIds::Add(c.neon.rects[0].arcs, MakeArc(0.0f, 0.5f, true), MAX_ARCS);
                             return One<MakeFieldStops>(c);
                         }});
            t.push_back({"field.stops.no_stops", []() { return One<MakeFieldStops>(StartSegments(1)); }});
            t.push_back({"field.segment_by_id", []() { return One<MakeFieldSegmentById>(StartSegmentById()); }});
            t.push_back({"field.spotlight", []() { return One<MakeFieldSpotlight>(StartSpot()); }});
            t.push_back({"field.one_shot", []() { return One<MakeFieldOneShot>(StartBase()); }});
            t.push_back({"field.hue_rate", []() { return One<MakeFieldHueRate>(StartBase()); }});
            t.push_back({"group.mixed", []() { return One<MakeGroupMixed>(StartSegments(2)); }});

            // Composition as the library does it today.
            t.push_back({"compose.same_field.pulse_then_strobe", []() {
                             return Simple(StartBase(), {MakeIntensityPulseCustom(), MakeIntensityStrobeCustom()});
                         }});
            t.push_back({"compose.same_field.strobe_then_pulse", []() {
                             return Simple(StartBase(), {MakeIntensityStrobeCustom(), MakeIntensityPulseCustom()});
                         }});
            t.push_back({"compose.same_field.preset_then_field", []() {
                             return Simple(StartBase(), {MakeIntensityCurveDefault(), MakeFieldScalar(), MakeIntensityFadeInCustom()});
                         }});
            t.push_back({"compose.same_field.group_then_single", []() {
                             return Simple(StartBase(), {MakeDemoShimmer(), MakeIntensityPulseDefault()});
                         }});
            t.push_back({"compose.same_arcs.tracer_then_wipe", []() {
                             return Simple(StartArcs(2), {MakeOutlineTracerCustom(), MakeArcWipeCustom()});
                         }});
            t.push_back({"compose.same_segments.travel_then_bounce", []() {
                             return Simple(StartSegments(1), {MakeSegmentTravelCustom(), MakeSegmentBounceDefault()});
                         }});
            t.push_back({"compose.different_fields", []() {
                             return Simple(StartSegments(1), {MakeIntensityPulseCustom(), MakeGlowRadiusBreathCustom(), MakeBloomPulseCustom(),
                                                              MakeHueReverseCustom(), MakeSegmentTravelDefault()});
                         }});
            // A group holding ADD and MULTIPLY children BEFORE an OVERRIDE of the same
            // channel: the manager's composer must reach them through the group.
            t.push_back({"compose.group.add_multiply", []() {
                             auto addChild = std::make_shared<FieldBoundAnimation>();
                             addChild->Bind(FieldId::NEON_RECT_INTENSITY, std::make_shared<Oscillator>(0.9f, 0.1f, 0.4f), ComposeMode::ADD);
                             addChild->Bind(FieldId::NEON_RECT_GLOW_RADIUS, std::make_shared<Oscillator>(0.6f, 1.2f, 2.0f), ComposeMode::MULTIPLY);
                             auto group = std::make_shared<AnimationGroup>();
                             group->Add(addChild);
                             group->Add(MakeIntensityPulseCustom());
                             group->Add(MakeGlowRadiusBreathCustom());
                             return Simple(StartBase(), {group});
                         }});
            t.push_back({"compose.arcs_and_segments", []() {
                             return Simple(StartBase(), {MakeArcWipeLoop(), MakeSegmentBounceCustom(), MakeFieldTwoLocked()});
                         }});

            t.push_back({"endaction.structural.expand.restore", []() {
                             return StructuralEndAction(std::make_shared<EdgeExpand>(0.8f, EasingFunction::OutCubic), EndAction::RESTORE, StartArcs(2));
                         }});
            AppendRestoreCases(t);

            t.push_back({"playback.pause_resume", PausedCase});
            t.push_back({"playback.seek", SeekCase});
            t.push_back({"playback.speed_2", []() { return SpeedCase(2.0f); }});
            t.push_back({"playback.speed_half", []() { return SpeedCase(0.5f); }});
            t.push_back({"playback.speed_0", []() { return SpeedCase(0.0f); }});
            t.push_back({"playback.set_duration_midflight", DurationChangeCase});
            t.push_back({"playback.late_play_detach", LateAttachCase});
            t.push_back({"playback.restart_oneshot", RestartCase});
            t.push_back({"playback.irregular_dt", IrregularCase});

            t.push_back({"target.rect1", []() { return TargetCase(1); }});
            t.push_back({"target.rect0", []() { return TargetCase(0); }});
            t.push_back({"target.past_group", []() { return TargetCase(5); }});
            t.push_back({"target.negative", []() { return TargetCase(-1); }});
            t.push_back({"target.mixed", TargetMixedCase});
            return t;
        }
    }

    const std::vector<PresetCaseEntry> &GetPresetCases()
    {
        static const std::vector<PresetCaseEntry> table = BuildTable();
        return table;
    }
}
