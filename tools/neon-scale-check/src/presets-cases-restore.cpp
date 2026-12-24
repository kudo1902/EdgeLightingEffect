#include "presets-cases-common.h"
#include "util/light-ids.h"

#include "animation/animation-group.h"
#include "animation/animation-recipes.h"
#include "animation/field-bound-animation.h"
#include "animation/modulator.h"

namespace NeonScaleCheck
{
    namespace
    {
        using namespace EdgeLighting;

        PresetCase EndActionCase(EndAction action, bool oneShot)
        {
            auto a = MakeIntensityPulse(0.5f, 0.2f, 1.4f);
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

        // REVIEW (B5c): the host edits the BASE mid-run and after the stop, which is
        // when a RESTORE can be told from a no-op: the effect rebuilds the active
        // config from the base every frame, so with an unmoved base a restore and
        // nothing look the same. Since I93 a stopped RESTORE under the effect writes
        // nothing, so these cases show the host-edited base after the stop (before it
        // they showed the capture-time snapshot).
        PresetCase MovedBase(std::vector<AnimationPtr> anims, EndAction action, const Config &start, bool arcs)
        {
            for (auto &a : anims)
            {
                a->SetEndAction(action);
                a->SetPlaybackMode(PlaybackMode::ONE_SHOT);
            }
            PresetCase c = Simple(start, anims);
            c.hook = [arcs](int frame, EdgeLightingEffect &effect, const std::vector<AnimationPtr> &) {
                if (frame == 20 || frame == 80)
                {
                    Config cfg = effect.GetConfig();
                    NeonRectConfig &r = cfg.neon.rects[0];
                    if (arcs)
                    {
                        LightIds::Add(r.arcs, MakeArc(0.05f * static_cast<float>(frame), 0.1f, true), MAX_ARCS);
                        r.arcs[0].intensity = 0.5f + 0.005f * static_cast<float>(frame);
                    }
                    else
                    {
                        LightIds::Add(r.segmentBoosts, MakeSegment(0.01f * static_cast<float>(frame), 0.05f, true), MAX_SEGMENT_BOOSTS);
                        r.segmentBoosts[0].boost = 1.0f + 0.01f * static_cast<float>(frame);
                    }
                    r.intensity = 0.3f + 0.002f * static_cast<float>(frame);
                    effect.SetConfig(cfg);
                }
            };
            return c;
        }
    } // namespace

    void AppendRestoreCases(std::vector<PresetCaseEntry> &t)
    {
            t.push_back({"endaction.oneshot.hold_current", []() { return EndActionCase(EndAction::HOLD_CURRENT, true); }});
            t.push_back({"endaction.oneshot.hold_end", []() { return EndActionCase(EndAction::HOLD_END, true); }});
            t.push_back({"endaction.oneshot.hold_start", []() { return EndActionCase(EndAction::HOLD_START, true); }});
            t.push_back({"endaction.oneshot.restore", []() { return EndActionCase(EndAction::RESTORE, true); }});
            t.push_back({"endaction.loop_stop.hold_current", []() { return EndActionCase(EndAction::HOLD_CURRENT, false); }});
            t.push_back({"endaction.loop_stop.hold_end", []() { return EndActionCase(EndAction::HOLD_END, false); }});
            t.push_back({"endaction.loop_stop.hold_start", []() { return EndActionCase(EndAction::HOLD_START, false); }});
            t.push_back({"endaction.loop_stop.restore", []() { return EndActionCase(EndAction::RESTORE, false); }});
            t.push_back({"endaction.structural.arcwipe.restore", []() {
                             return StructuralEndAction(MakeArcWipe(0.8f, 0.2f, 0.6f, 0.3f), EndAction::RESTORE, StartArcs(1));
                         }});
            t.push_back({"endaction.structural.arcwipe.hold_end", []() {
                             return StructuralEndAction(MakeArcWipe(0.8f, 0.2f, 0.6f, 0.3f), EndAction::HOLD_END, StartArcs(0));
                         }});
            t.push_back({"endaction.structural.tracer.hold_start", []() {
                             return StructuralEndAction(MakeOutlineTracer(0.8f), EndAction::HOLD_START, StartArcs(3));
                         }});
            t.push_back({"endaction.structural.collapse.restore", []() {
                             return StructuralEndAction(MakeOutlineCollapse(0.8f), EndAction::RESTORE, StartArcs(2, true));
                         }});
            t.push_back({"endaction.structural.travel.restore", []() {
                             return StructuralEndAction(MakeSegmentTravel(0.8f, 0.2f, 3.0f, 3), EndAction::RESTORE, StartSegments(1));
                         }});
            t.push_back({"endaction.structural.travel.hold_end", []() {
                             return StructuralEndAction(MakeSegmentTravel(0.8f, 0.2f, 3.0f, 3), EndAction::HOLD_END, StartBase());
                         }});
            t.push_back({"endaction.field.restore", []() {
                             auto a = std::make_shared<FieldBoundAnimation>(0.5f, PlaybackMode::ONE_SHOT);
                             a->Bind(FieldId::NEON_RECT_INTENSITY, std::make_shared<Ease>(0.1f, 1.6f, 0.5f));
                             a->Bind(FieldId::NEON_RECT_GLOW_RADIUS, std::make_shared<Constant>(30.0f));
                             a->Bind(FieldId::NEON_RECT_SEGMENT_BOOST, FieldIndex{0, 3, 0}, std::make_shared<Constant>(4.0f));
                             a->SetEndAction(EndAction::RESTORE);
                             return Simple(StartSegments(1), {a});
                         }});
            // B5b cases: these record the RESTORE semantics B5b introduced ON PURPOSE
            // (one saved float per OVERRIDE binding, not a whole-vector snapshot), so
            // they have no pre-B5 baseline. B5c compares against b5b-base, which holds them.
            // I93: under the effect a stopped RESTORE now writes nothing, so
            // restore_after_arcwipe shows the still-running wipe after the RESTORE stops.
            t.push_back({"endaction.field.restore_after_arcwipe", []() {
                             auto wipe = MakeArcWipe(0.8f, 0.2f, 0.6f, 0.3f);
                             auto a = std::make_shared<FieldBoundAnimation>(0.5f, PlaybackMode::ONE_SHOT);
                             a->Bind(FieldId::NEON_RECT_ARC_LENGTH, FieldIndex{0, 1, 0}, std::make_shared<Ease>(0.1f, 0.9f, 0.5f));
                             a->SetEndAction(EndAction::RESTORE);
                             return Simple(StartArcs(1), {wipe, a});
                         }});
            t.push_back({"endaction.field.restore_arc_appended", []() {
                             auto a = std::make_shared<FieldBoundAnimation>(0.5f, PlaybackMode::ONE_SHOT);
                             a->Bind(FieldId::NEON_RECT_ARC_LENGTH, FieldIndex{0, 1, 0}, std::make_shared<Ease>(0.1f, 0.9f, 0.5f));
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
                             auto a = MakeIntensityFadeOut(1.0f, 0.5f, EasingFunction::Linear);
                             auto b = MakeOutlineTracer(0.9f);
                             g->Add(a);
                             g->Add(b);
                             g->SetEndAction(EndAction::HOLD_END);
                             return Simple(StartArcs(1), {g});
                         }});

            // The moved-base cases: each also runs against the subclasses at a76e863.
            t.push_back({"rv.arcwipe.restore.0arc", []() { return MovedBase({MakeArcWipe(0.8f, 0.2f, 0.6f, 0.3f)}, EndAction::RESTORE, StartArcs(0), true); }});
            t.push_back({"rv.arcwipe.restore.2arc", []() { return MovedBase({MakeArcWipe(0.8f, 0.2f, 0.6f, 0.3f)}, EndAction::RESTORE, StartArcs(2, true), true); }});
            t.push_back({"rv.tracer.restore.1arc", []() { return MovedBase({MakeOutlineTracer(0.8f)}, EndAction::RESTORE, StartArcs(1), true); }});
            t.push_back({"rv.collapse.restore.3arc", []() { return MovedBase({MakeOutlineCollapse(0.8f)}, EndAction::RESTORE, StartArcs(3), true); }});
            t.push_back({"rv.travel.restore.1seg", []() { return MovedBase({MakeSegmentTravel(0.8f, 0.2f, 3.0f, 3)}, EndAction::RESTORE, StartSegments(1), false); }});
            t.push_back({"rv.travel.restore.0seg", []() { return MovedBase({MakeSegmentTravel(0.8f, 0.2f, 3.0f, 3)}, EndAction::RESTORE, StartBase(), false); }});
            t.push_back({"rv.bounce.restore.3seg", []() { return MovedBase({MakeSegmentBounce(0.8f, 0.2f, 3.0f, 2)}, EndAction::RESTORE, StartSegments(3, true), false); }});
            t.push_back({"rv.two_travel.restore", []() { return MovedBase({MakeSegmentTravel(0.8f, 0.2f, 3.0f, 3), MakeSegmentBounce(0.5f, 0.1f, 2.0f, 5)}, EndAction::RESTORE, StartSegments(1), false); }});
            t.push_back({"rv.pulse.restore", []() { return MovedBase({MakeIntensityPulse(0.5f, 0.2f, 1.4f)}, EndAction::RESTORE, StartBase(), false); }});
            t.push_back({"rv.travel.hold_end", []() { return MovedBase({MakeSegmentTravel(0.8f, 0.2f, 3.0f, 3)}, EndAction::HOLD_END, StartSegments(1), false); }});
            t.push_back({"rv.arcwipe.hold_current", []() { return MovedBase({MakeArcWipe(0.8f, 0.2f, 0.6f, 0.3f)}, EndAction::HOLD_CURRENT, StartArcs(1), true); }});
    }
}
