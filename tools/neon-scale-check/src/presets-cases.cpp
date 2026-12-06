#include "presets-cases.h"

#include "scenes.h"

#include "animation/animation.h"
#include "animation/easing-function.h"
#include "animation/field-bound-animation.h"
#include "animation/modulator.h"
#include "animation/neon-animations.h"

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
        // Preset factories: ONE construction per function. B5c swaps the
        // subclass for its recipe here and nowhere else.
        // ---------------------------------------------------------------

        AnimationPtr MakeIntensityPulseDefault() { return std::make_shared<IntensityPulse>(); }
        AnimationPtr MakeIntensityPulseCustom() { return std::make_shared<IntensityPulse>(0.5f, 0.2f, 1.5f); }
        AnimationPtr MakeIntensityStrobeDefault() { return std::make_shared<IntensityStrobe>(); }
        AnimationPtr MakeIntensityStrobeCustom() { return std::make_shared<IntensityStrobe>(0.2f, 0.1f, 1.2f); }
        AnimationPtr MakeIntensityFadeInDefault() { return std::make_shared<IntensityFadeIn>(); }
        AnimationPtr MakeIntensityFadeInCustom() { return std::make_shared<IntensityFadeIn>(1.8f, 1.5f, EasingFunction::InOutSine); }
        AnimationPtr MakeIntensityFadeOutDefault() { return std::make_shared<IntensityFadeOut>(); }
        AnimationPtr MakeIntensityFadeOutCustom() { return std::make_shared<IntensityFadeOut>(1.4f, 1.2f, EasingFunction::Linear); }
        AnimationPtr MakeGlowRadiusBreathDefault() { return std::make_shared<GlowRadiusBreath>(); }
        AnimationPtr MakeGlowRadiusBreathCustom() { return std::make_shared<GlowRadiusBreath>(1.0f, 6.0f, 30.0f); }
        AnimationPtr MakeBloomPulseDefault() { return std::make_shared<BloomPulse>(); }
        AnimationPtr MakeBloomPulseCustom() { return std::make_shared<BloomPulse>(0.8f, 0.2f, 1.2f); }
        AnimationPtr MakeHueReverseDefault() { return std::make_shared<HueRotationReverse>(); }
        AnimationPtr MakeHueReverseCustom() { return std::make_shared<HueRotationReverse>(0.9f, 1.0f); }
        AnimationPtr MakeHueEaseReverseDefault() { return std::make_shared<HueRotationEaseReverse>(); }
        AnimationPtr MakeHueEaseReverseCustom() { return std::make_shared<HueRotationEaseReverse>(1.2f, 1.5f); }
        AnimationPtr MakeSegmentTravelDefault() { return std::make_shared<SegmentTravel>(); }
        AnimationPtr MakeSegmentTravelCustom() { return std::make_shared<SegmentTravel>(1.0f, 0.3f, 2.5f, 2); }
        AnimationPtr MakeSegmentBounceDefault() { return std::make_shared<SegmentBounce>(); }
        AnimationPtr MakeSegmentBounceCustom() { return std::make_shared<SegmentBounce>(1.0f, 0.3f, 2.0f, 1); }
        AnimationPtr MakeOutlineTracerDefault() { return std::make_shared<OutlineTracer>(); }
        AnimationPtr MakeOutlineTracerCustom() { return std::make_shared<OutlineTracer>(1.0f, EasingFunction::Linear, 1.4f); }
        AnimationPtr MakeOutlineCollapseDefault() { return std::make_shared<OutlineCollapse>(); }
        AnimationPtr MakeOutlineCollapseCustom() { return std::make_shared<OutlineCollapse>(1.0f, EasingFunction::OutCubic); }
        AnimationPtr MakeArcWipeDefault() { return std::make_shared<ArcWipe>(); }
        AnimationPtr MakeArcWipeCustom() { return std::make_shared<ArcWipe>(1.0f, 0.2f, 0.7f, 0.4f, EasingFunction::OutCubic); }
        AnimationPtr MakeArcWipeLoop()
        {
            auto a = std::make_shared<ArcWipe>(1.0f, 0.1f, 0.1f, 0.5f, EasingFunction::InOutQuad);
            a->SetPlaybackMode(PlaybackMode::LOOP);
            return a;
        }
        AnimationPtr MakeIntensityCurveDefault()
        {
            return std::make_shared<IntensityCurve>(std::make_shared<Oscillator>(1.3f, 0.3f, 1.4f));
        }
        AnimationPtr MakeIntensityCurveTimed()
        {
            return std::make_shared<IntensityCurve>(std::make_shared<Ease>(0.2f, 1.6f, 1.0f, EasingFunction::OutCubic), 1.0f);
        }
        AnimationPtr MakeGlowRadiusCurveDefault()
        {
            return std::make_shared<GlowRadiusCurve>(std::make_shared<Oscillator>(0.7f, 5.0f, 25.0f, 0.25f, Waveform::TRIANGLE));
        }
        AnimationPtr MakeGlowRadiusCurveTimed()
        {
            return std::make_shared<GlowRadiusCurve>(std::make_shared<Ease>(4.0f, 30.0f, 1.0f, EasingFunction::InCubic), 1.0f);
        }
        AnimationPtr MakeBloomCurveDefault()
        {
            return std::make_shared<BloomStrengthCurve>(std::make_shared<Oscillator>(0.9f, 0.1f, 1.1f));
        }
        AnimationPtr MakeBloomCurveTimed()
        {
            return std::make_shared<BloomStrengthCurve>(std::make_shared<Ease>(0.1f, 1.2f, 1.0f, EasingFunction::InOutCubic), 1.0f);
        }
        AnimationPtr MakeHueRateCurveDefault()
        {
            return std::make_shared<HueRotationRateCurve>(std::make_shared<Oscillator>(0.25f, -0.8f, 0.8f));
        }
        AnimationPtr MakeHueRateCurveTimed()
        {
            return std::make_shared<HueRotationRateCurve>(std::make_shared<Ease>(0.0f, 1.0f, 1.0f, EasingFunction::Linear), 1.0f);
        }

        /// The demo's own EdgeExpand (demo/src/animation-presets.h), copied:
        /// it is demo code, which the tool cannot include.
        class EdgeExpand : public Animation
        {
        public:
            EdgeExpand(float duration = 1.5f, EasingFunction::Curve curve = EasingFunction::OutCubic)
                : Animation(duration), mCurve(curve) {}

            void ApplyAt(Config &cfg, double elapsed) const override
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
                const float w = rect->geometry.width;
                const float h = rect->geometry.height;
                const float r = std::min(std::max(rect->geometry.cornerRadius, 0.0f), 0.5f * std::min(w, h));
                const float arcPx = 1.5707963f * r;
                const float perimeter = std::max(2.0f * (w + h - 4.0f * r) + 4.0f * arcPx, 1e-3f);
                const float ws = std::max(w - 2.0f * r, 0.0f) / perimeter;
                const float hs = std::max(h - 2.0f * r, 0.0f) / perimeter;
                const float arcLen = arcPx / perimeter;
                const float centres[4] = {0.5f * ws, ws + arcLen + 0.5f * hs, ws + hs + 2.0f * arcLen + 0.5f * ws,
                                          2.0f * ws + hs + 3.0f * arcLen + 0.5f * hs};
                const float lengths[4] = {ws + arcLen, hs + arcLen, ws + arcLen, hs + arcLen};
                const bool ccw = rect->geometry.winding == Winding::COUNTER_CLOCKWISE;
                if (rect->arcs.empty())
                {
                    rect->arcs.push_back(Arc{});
                }
                const Arc proto = rect->arcs[0];
                rect->arcs.resize(4, proto);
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
            return std::make_shared<IntensityCurve>(seq);
        }
        AnimationPtr MakeDemoShimmer()
        {
            auto group = std::make_shared<AnimationGroup>();
            group->Add(std::make_shared<IntensityPulse>(0.5f, 0.65f, 1.0f));
            group->Add(std::make_shared<GlowRadiusBreath>(0.5f, 5.0f, 10.0f));
            return group;
        }
        AnimationPtr MakeDemoAurora()
        {
            auto group = std::make_shared<AnimationGroup>();
            group->Add(std::make_shared<IntensityPulse>(10.0f, 0.75f, 1.00f));
            group->Add(std::make_shared<GlowRadiusBreath>(1.0f / 0.15f, 8.0f, 24.0f));
            group->Add(std::make_shared<BloomPulse>(5.0f, 0.20f, 0.70f));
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
            a->Bind(FieldId::NEON_RECT_SEGMENT_POSITION, FieldIndex{0, 0, 0}, std::make_shared<Oscillator>(0.4f, 0.0f, 1.0f, 0.0f, Waveform::SAWTOOTH));
            a->Bind(FieldId::NEON_RECT_SEGMENT_BOOST, FieldIndex{0, 0, 0}, std::make_shared<Oscillator>(1.1f, 1.0f, 5.0f));
            a->Bind(FieldId::NEON_RECT_SEGMENT_LENGTH, FieldIndex{0, 1, 0}, std::make_shared<Oscillator>(0.6f, 0.02f, 0.2f));
            return a;
        }
        AnimationPtr MakeFieldSegmentPastCount()
        {
            auto a = std::make_shared<FieldBoundAnimation>();
            a->Bind(FieldId::NEON_RECT_SEGMENT_POSITION, FieldIndex{0, 3, 0}, std::make_shared<Constant>(0.5f));
            a->Bind(FieldId::NEON_RECT_SEGMENT_BOOST, FieldIndex{0, 3, 0}, std::make_shared<Constant>(3.0f));
            a->Bind(FieldId::NEON_RECT_SEGMENT_LENGTH, FieldIndex{0, 3, 0}, std::make_shared<Constant>(0.1f));
            return a;
        }
        AnimationPtr MakeFieldArc()
        {
            auto a = std::make_shared<FieldBoundAnimation>();
            a->Bind(FieldId::NEON_RECT_ARC_START, FieldIndex{0, 0, 0}, std::make_shared<Oscillator>(0.3f, 0.0f, 1.0f, 0.0f, Waveform::SAWTOOTH));
            a->Bind(FieldId::NEON_RECT_ARC_LENGTH, FieldIndex{0, 1, 0}, std::make_shared<Oscillator>(0.7f, 0.05f, 0.5f));
            a->Bind(FieldId::NEON_RECT_ARC_INTENSITY, FieldIndex{0, 2, 0}, std::make_shared<Oscillator>(1.3f, 0.2f, 1.5f));
            return a;
        }
        AnimationPtr MakeFieldStops()
        {
            auto a = std::make_shared<FieldBoundAnimation>();
            a->Bind(FieldId::NEON_RECT_SEGMENT_STOP_COLOR, FieldIndex{0, 0, 0}, 0, std::make_shared<Oscillator>(0.9f, 0.0f, 1.0f));
            a->Bind(FieldId::NEON_RECT_SEGMENT_STOP_POSITION, FieldIndex{0, 0, 1}, std::make_shared<Oscillator>(0.5f, 0.3f, 0.9f));
            a->Bind(FieldId::NEON_RECT_ARC_STOP_COLOR, FieldIndex{0, 0, 1}, 1, std::make_shared<Oscillator>(0.7f, 0.1f, 1.0f));
            a->Bind(FieldId::NEON_RECT_ARC_STOP_COLOR, FieldIndex{0, 0, 0}, 3, std::make_shared<Oscillator>(1.1f, 0.4f, 1.0f));
            return a;
        }
        AnimationPtr MakeFieldPreserved()
        {
            auto a = std::make_shared<FieldBoundAnimation>();
            a->Bind(FieldId::NEON_RECT_PRESERVED_POSITION, FieldIndex{0, 7, 0}, std::make_shared<Oscillator>(0.5f, 0.0f, 1.0f, 0.0f, Waveform::SAWTOOTH));
            a->Bind(FieldId::NEON_RECT_PRESERVED_BOOST, FieldIndex{0, 7, 0}, std::make_shared<Oscillator>(1.0f, 1.0f, 4.0f));
            a->Bind(FieldId::NEON_RECT_PRESERVED_STOP_COLOR, FieldIndex{0, 7, 0}, 2, std::make_shared<Oscillator>(0.8f, 0.0f, 1.0f));
            a->Bind(FieldId::NEON_RECT_PRESERVED_BOOST, FieldIndex{0, 99, 0}, std::make_shared<Constant>(9.0f)); // no such id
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

        /// A 300 x 160 rect in the 480 x 270 frame, the hue turning.
        Config StartBase()
        {
            Config c = BaseConfig();
            NeonRectConfig &r = c.neon.rects[0];
            r.geometry.width = 300.0f;
            r.geometry.height = 160.0f;
            r.geometry.position = glm::vec2(90.0f, 55.0f);
            r.hueRotationRate = 0.2f;
            r.intensity = 0.8f;
            return c;
        }

        Arc MakeArc(float start, float length, bool stops)
        {
            Arc a;
            a.start = start;
            a.length = length;
            if (stops)
            {
                a.colorStops = {Stop(0.0f, 0.2f, 0.9f, 1.0f), Stop(1.0f, 1.0f, 0.3f, 0.6f)};
            }
            return a;
        }

        SegmentBoost MakeSegment(float position, float length, bool stops)
        {
            SegmentBoost s;
            s.position = position;
            s.length = length;
            s.boost = 2.0f;
            if (stops)
            {
                s.colorStops = {Stop(0.0f, 1.0f, 1.0f, 0.2f), Stop(1.0f, 0.3f, 1.0f, 0.8f)};
            }
            return s;
        }

        Config StartArcs(int n, bool stops = false)
        {
            Config c = StartBase();
            c.neon.rects[0].arcs.clear();
            for (int i = 0; i < n; ++i)
            {
                c.neon.rects[0].arcs.push_back(MakeArc(0.1f + 0.3f * static_cast<float>(i), 0.2f, stops));
            }
            return c;
        }

        Config StartSegments(int n, bool stops = false)
        {
            Config c = StartBase();
            for (int i = 0; i < n; ++i)
            {
                c.neon.rects[0].segmentBoosts.push_back(MakeSegment(0.15f + 0.3f * static_cast<float>(i), 0.08f, stops));
            }
            return c;
        }

        Config StartTwoRects()
        {
            Config c = StartBase();
            const NeonRectConfig first = c.neon.rects[0]; // not a reference into the vector assign refills
            c.neon.rects.assign(2, first);
            NeonRectConfig &r1 = c.neon.rects[1];
            r1.geometry.width = 200.0f;
            r1.geometry.height = 110.0f;
            r1.geometry.position = glm::vec2(200.0f, 120.0f);
            r1.intensity = 1.2f;
            r1.glowRadius = 18.0f;
            r1.segmentBoosts.push_back(MakeSegment(0.4f, 0.1f, false));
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

        Config StartPreserved()
        {
            Config c = StartBase();
            PreservedSegment p;
            p.id = 7;
            p.segment = MakeSegment(0.2f, 0.1f, true);
            c.neon.rects[0].preservedSegmentBoosts.push_back(p);
            return c;
        }

        PresetCase Simple(const Config &start, std::vector<AnimationPtr> animations)
        {
            PresetCase c;
            c.start = start;
            c.animations = std::move(animations);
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

        PresetCase EndActionCase(EndAction action, bool oneShot)
        {
            auto a = std::make_shared<IntensityPulse>(0.5f, 0.2f, 1.4f);
            a->SetEndAction(action);
            PresetCase c = Simple(StartBase(), {a});
            if (oneShot)
            {
                a->SetPlaybackMode(PlaybackMode::ONE_SHOT);
            }
            else
            {
                c.hook = [](int frame, EdgeLightingEffect &, const std::vector<AnimationPtr> &anims) {
                    if (frame == 40)
                    {
                        anims[0]->Stop();
                    }
                };
            }
            return c;
        }

        PresetCase StructuralEndAction(AnimationPtr anim, EndAction action, const Config &start)
        {
            anim->SetEndAction(action);
            anim->SetPlaybackMode(PlaybackMode::ONE_SHOT);
            return Simple(start, {anim});
        }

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
            auto a = std::make_shared<OutlineTracer>(0.6f, EasingFunction::OutCubic, 1.0f);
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

            // The 17 classes of neon-animations.h, default and non-default.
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
                             c.neon.rects[0].geometry.winding = Winding::COUNTER_CLOCKWISE;
                             return One<MakeEdgeExpand>(c);
                         }});
            t.push_back({"demo.Heartbeat", []() { return One<MakeDemoHeartbeat>(StartBase()); }});
            t.push_back({"demo.Shimmer", []() { return One<MakeDemoShimmer>(StartBase()); }});
            t.push_back({"demo.Aurora", []() { return One<MakeDemoAurora>(StartBase()); }});
            t.push_back({"demo.Breathing", []() { return Simple(StartBase(), {std::make_shared<IntensityPulse>(1.0f / 0.6f, 0.4f, 1.0f)}); }});
            t.push_back({"demo.Strobe", []() { return Simple(StartBase(), {std::make_shared<IntensityStrobe>(1.0f / 6.0f, 0.0f, 1.0f)}); }});
            t.push_back({"demo.ReverseSweep", []() { return Simple(StartBase(), {std::make_shared<HueRotationEaseReverse>(0.8f, 6.0f)}); }});
            t.push_back({"demo.FadeIn", []() { return Simple(StartBase(), {std::make_shared<IntensityFadeIn>(1.0f, 1.5f, EasingFunction::OutCubic)}); }});
            t.push_back({"demo.SegmentTravel", []() { return Simple(StartSegments(1), {std::make_shared<SegmentTravel>(3.0f, 0.15f, 4.0f)}); }});
            t.push_back({"demo.SegmentBounce", []() { return Simple(StartSegments(1), {std::make_shared<SegmentBounce>(4.0f, 0.20f, 3.5f)}); }});
            t.push_back({"demo.Comet", []() { return Simple(StartSegments(1), {std::make_shared<SegmentTravel>(0.6f, 0.05f, 6.0f)}); }});
            t.push_back({"demo.OutlineTracer", []() { return Simple(StartArcs(1), {std::make_shared<OutlineTracer>(2.0f, EasingFunction::OutCubic)}); }});
            t.push_back({"demo.OutlineTracerWrap", []() { return Simple(StartArcs(1), {std::make_shared<OutlineTracer>(2.0f, EasingFunction::OutCubic, 1.1f)}); }});
            t.push_back({"demo.OutlineCollapse", []() { return Simple(StartArcs(1), {std::make_shared<OutlineCollapse>(2.0f, EasingFunction::InCubic)}); }});
            t.push_back({"demo.ArcWipe", []() { return Simple(StartArcs(1), {std::make_shared<ArcWipe>(3.0f, 0.0f, 0.0f, 0.5f, EasingFunction::Linear)}); }});
            t.push_back({"demo.FadeOut", []() { return Simple(StartBase(), {std::make_shared<IntensityFadeOut>(1.0f, 2.0f, EasingFunction::InCubic)}); }});
            t.push_back({"demo.HueReverse", []() { return Simple(StartBase(), {std::make_shared<HueRotationReverse>(0.4f, 6.0f)}); }});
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
                             c.neon.rects[0].arcs = {MakeArc(0.0f, 0.5f, true)};
                             return One<MakeFieldStops>(c);
                         }});
            t.push_back({"field.stops.no_stops", []() { return One<MakeFieldStops>(StartSegments(1)); }});
            t.push_back({"field.preserved", []() { return One<MakeFieldPreserved>(StartPreserved()); }});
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
            t.push_back({"compose.arcs_and_segments", []() {
                             return Simple(StartBase(), {MakeArcWipeLoop(), MakeSegmentBounceCustom(), MakeFieldTwoLocked()});
                         }});

            t.push_back({"endaction.oneshot.hold_current", []() { return EndActionCase(EndAction::HOLD_CURRENT, true); }});
            t.push_back({"endaction.oneshot.hold_end", []() { return EndActionCase(EndAction::HOLD_END, true); }});
            t.push_back({"endaction.oneshot.hold_start", []() { return EndActionCase(EndAction::HOLD_START, true); }});
            t.push_back({"endaction.oneshot.restore", []() { return EndActionCase(EndAction::RESTORE, true); }});
            t.push_back({"endaction.loop_stop.hold_current", []() { return EndActionCase(EndAction::HOLD_CURRENT, false); }});
            t.push_back({"endaction.loop_stop.hold_end", []() { return EndActionCase(EndAction::HOLD_END, false); }});
            t.push_back({"endaction.loop_stop.hold_start", []() { return EndActionCase(EndAction::HOLD_START, false); }});
            t.push_back({"endaction.loop_stop.restore", []() { return EndActionCase(EndAction::RESTORE, false); }});
            t.push_back({"endaction.structural.arcwipe.restore", []() {
                             return StructuralEndAction(std::make_shared<ArcWipe>(0.8f, 0.2f, 0.6f, 0.3f), EndAction::RESTORE, StartArcs(1));
                         }});
            t.push_back({"endaction.structural.arcwipe.hold_end", []() {
                             return StructuralEndAction(std::make_shared<ArcWipe>(0.8f, 0.2f, 0.6f, 0.3f), EndAction::HOLD_END, StartArcs(0));
                         }});
            t.push_back({"endaction.structural.tracer.hold_start", []() {
                             return StructuralEndAction(std::make_shared<OutlineTracer>(0.8f), EndAction::HOLD_START, StartArcs(3));
                         }});
            t.push_back({"endaction.structural.collapse.restore", []() {
                             return StructuralEndAction(std::make_shared<OutlineCollapse>(0.8f), EndAction::RESTORE, StartArcs(2, true));
                         }});
            t.push_back({"endaction.structural.travel.restore", []() {
                             return StructuralEndAction(std::make_shared<SegmentTravel>(0.8f, 0.2f, 3.0f, 2), EndAction::RESTORE, StartSegments(1));
                         }});
            t.push_back({"endaction.structural.travel.hold_end", []() {
                             return StructuralEndAction(std::make_shared<SegmentTravel>(0.8f, 0.2f, 3.0f, 2), EndAction::HOLD_END, StartBase());
                         }});
            t.push_back({"endaction.structural.expand.restore", []() {
                             return StructuralEndAction(std::make_shared<EdgeExpand>(0.8f, EasingFunction::OutCubic), EndAction::RESTORE, StartArcs(2));
                         }});
            t.push_back({"endaction.field.restore", []() {
                             auto a = std::make_shared<FieldBoundAnimation>(0.5f, PlaybackMode::ONE_SHOT);
                             a->Bind(FieldId::NEON_RECT_INTENSITY, std::make_shared<Ease>(0.1f, 1.6f, 0.5f));
                             a->Bind(FieldId::NEON_RECT_GLOW_RADIUS, std::make_shared<Constant>(30.0f));
                             a->Bind(FieldId::NEON_RECT_SEGMENT_BOOST, FieldIndex{0, 2, 0}, std::make_shared<Constant>(4.0f));
                             a->SetEndAction(EndAction::RESTORE);
                             return Simple(StartSegments(1), {a});
                         }});
            // B5b cases: these record the RESTORE semantics B5b introduced ON PURPOSE
            // (one saved float per OVERRIDE binding, not a whole-vector snapshot), so
            // they have no pre-B5 baseline. B5c compares against b5b-base, which holds them.
            t.push_back({"endaction.field.restore_after_arcwipe", []() {
                             auto wipe = std::make_shared<ArcWipe>(0.8f, 0.2f, 0.6f, 0.3f);
                             auto a = std::make_shared<FieldBoundAnimation>(0.5f, PlaybackMode::ONE_SHOT);
                             a->Bind(FieldId::NEON_RECT_ARC_LENGTH, FieldIndex{0, 0, 0}, std::make_shared<Ease>(0.1f, 0.9f, 0.5f));
                             a->SetEndAction(EndAction::RESTORE);
                             return Simple(StartArcs(1), {wipe, a});
                         }});
            t.push_back({"endaction.field.restore_arc_appended", []() {
                             auto a = std::make_shared<FieldBoundAnimation>(0.5f, PlaybackMode::ONE_SHOT);
                             a->Bind(FieldId::NEON_RECT_ARC_LENGTH, FieldIndex{0, 0, 0}, std::make_shared<Ease>(0.1f, 0.9f, 0.5f));
                             a->SetEndAction(EndAction::RESTORE);
                             PresetCase c = Simple(StartArcs(1), {a});
                             c.hook = [](int frame, EdgeLightingEffect &effect, const std::vector<AnimationPtr> &) {
                                 if (frame == 15)
                                 {
                                     Config cfg = effect.GetConfig();
                                     Arc extra;
                                     extra.start = 0.5f;
                                     extra.length = 0.3f;
                                     cfg.neon.rects[0].arcs.push_back(extra);
                                     effect.SetConfig(cfg);
                                 }
                             };
                             return c;
                         }});
            t.push_back({"endaction.field.hold_end", []() {
                             auto a = std::make_shared<FieldBoundAnimation>(0.5f, PlaybackMode::ONE_SHOT);
                             a->Bind(FieldId::NEON_RECT_INTENSITY, std::make_shared<Ease>(0.1f, 1.6f, 0.5f));
                             a->SetEndAction(EndAction::HOLD_END);
                             return Simple(StartBase(), {a});
                         }});
            t.push_back({"endaction.group.oneshot", []() {
                             auto g = std::make_shared<AnimationGroup>();
                             auto a = std::make_shared<IntensityFadeOut>(1.0f, 0.5f, EasingFunction::Linear);
                             auto b = std::make_shared<OutlineTracer>(0.9f);
                             g->Add(a);
                             g->Add(b);
                             g->SetEndAction(EndAction::HOLD_END);
                             return Simple(StartArcs(1), {g});
                         }});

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
