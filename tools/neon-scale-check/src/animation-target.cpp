#include "modes.h"
#include "config-shapes.h"

#include "animation/animation-group.h"
#include "animation/animation.h"
#include "animation/field-bound-animation.h"
#include "animation/modulator.h"
#include "animation/animation-recipes.h"
#include "config/config.h"

#include <cstdio>
#include <cstring>
#include <memory>

namespace NeonScaleCheck
{
    namespace
    {
        using namespace EdgeLighting;

        int gFailures = 0;
        bool gVerbose = false;

        void Expect(bool ok, const char *what)
        {
            if (!ok)
            {
                ++gFailures;
            }
            if (!ok || gVerbose)
            {
                std::printf("  %s: %s\n", ok ? "ok  " : "FAIL", what);
            }
        }

        /// Three rects with different intensities, one segment and one arc each.
        Config ThreeRects()
        {
            Config c;
            c.neon.rects.assign(3, NeonRectConfig());
            for (size_t i = 0; i < 3; ++i)
            {
                NeonRectConfig &r = c.neon.rects[i];
                r.intensity = 1.0f + static_cast<float>(i);
                r.glowRadius = 20.0f + static_cast<float>(i);
                r.segmentBoosts.assign(1, SegmentBoost());
                r.segmentBoosts[0].boost = 1.0f;
                r.segmentBoosts[0].id = 1;
                r.arcs.assign(1, Arc());
                r.arcs[0].id = 1;
            }
            return c;
        }

        /// True when exactly the rects in @p written changed from @p before,
        /// the rest being equal to it.
        bool OnlyWritten(const Config &before, const Config &after, unsigned written)
        {
            if (before.neon.rects.size() != after.neon.rects.size())
            {
                return false;
            }
            for (size_t i = 0; i < before.neon.rects.size(); ++i)
            {
                const bool changed = !(before.neon.rects[i] == after.neon.rects[i]);
                const bool expected = (written & (1u << i)) != 0;
                if (changed != expected)
                {
                    return false;
                }
            }
            return true;
        }

        AnimationPtr Pulse(int target)
        {
            auto a = MakeIntensityPulse(1.0f, 7.0f, 9.0f);
            a->SetNeonTarget(target);
            a->Play();
            a->Update(0.25f);
            return a;
        }

        AnimationPtr FieldBound(int target)
        {
            auto a = std::make_shared<FieldBoundAnimation>();
            a->Bind(FieldId::NEON_RECT_GLOW_RADIUS, std::make_shared<Constant>(55.0f));
            a->SetNeonTarget(target);
            a->Play();
            a->Update(0.1f);
            return a;
        }

        void CheckPresetTargets()
        {
            std::printf("preset animation (MakeIntensityPulse) target\n");
            const Config base = ThreeRects();
            Expect(Pulse(0)->GetNeonTarget() == 0 && MakeIntensityPulse()->GetNeonTarget() == 0, "default target is 0");
            for (int t = 0; t < 3; ++t)
            {
                Config c = base;
                Pulse(t)->Apply(c);
                char msg[96];
                std::snprintf(msg, sizeof(msg), "target %d writes rect %d and no other", t, t);
                Expect(OnlyWritten(base, c, 1u << t) && c.neon.rects[t].intensity >= 7.0f, msg);
            }
            for (int t : {3, 7, -1})
            {
                Config c = base;
                Pulse(t)->Apply(c);
                char msg[96];
                std::snprintf(msg, sizeof(msg), "target %d (no such rect) writes nothing", t);
                Expect(c == base, msg);
            }
            Config empty;
            empty.neon.rects.clear();
            const Config emptyBefore = empty;
            Pulse(0)->Apply(empty);
            Expect(empty == emptyBefore, "an empty group is untouched (D10)");
        }

        void CheckFieldBoundTargets()
        {
            std::printf("FieldBoundAnimation target\n");
            const Config base = ThreeRects();
            for (int t = 0; t < 3; ++t)
            {
                Config c = base;
                FieldBound(t)->Apply(c);
                char msg[96];
                std::snprintf(msg, sizeof(msg), "scalar binding, target %d writes rect %d only", t, t);
                Expect(OnlyWritten(base, c, 1u << t) && c.neon.rects[t].glowRadius == 55.0f, msg);
            }
            {
                Config c = base;
                FieldBound(4)->Apply(c);
                Expect(c == base, "scalar binding, target past the count writes nothing");
            }

            // Segment and arc bindings go through the same accessor.
            auto bound = std::make_shared<FieldBoundAnimation>();
            bound->Bind(FieldId::NEON_RECT_SEGMENT_BOOST, FieldIndex{0, 1, 0}, std::make_shared<Constant>(3.5f));
            bound->Bind(FieldId::NEON_RECT_ARC_LENGTH, FieldIndex{0, 1, 0}, std::make_shared<Constant>(0.25f));
            bound->SetNeonTarget(2);
            bound->Play();
            bound->Update(0.1f);
            Config c = base;
            bound->Apply(c);
            Expect(OnlyWritten(base, c, 1u << 2) && c.neon.rects[2].segmentBoosts[0].boost == 3.5f &&
                       c.neon.rects[2].arcs[0].length == 0.25f,
                   "segment and arc bindings, target 2 write rect 2 only");
        }

        /// Three rects, each on a shape of its own (rect i on shape id i + 1).
        Config ThreeRectsOnThreeShapes()
        {
            Config c = ThreeRects();
            c.shapes.assign(3, Shape());
            for (size_t i = 0; i < 3; ++i)
            {
                c.shapes[i].id = static_cast<uint32_t>(i + 1);
                c.shapes[i].geometry.width = 100.0f + static_cast<float>(i);
                c.neon.rects[i].shapeId = static_cast<uint32_t>(i + 1);
            }
            return c;
        }

        /// How many shapes of @p after differ from @p before, and which one (bit i).
        unsigned ShapesChanged(const Config &before, const Config &after)
        {
            unsigned mask = 0;
            for (size_t i = 0; i < before.shapes.size() && i < after.shapes.size(); ++i)
            {
                if (!(before.shapes[i] == after.shapes[i]))
                {
                    mask |= 1u << i;
                }
            }
            return mask;
        }

        void CheckShapeBindings()
        {
            std::printf("shape bindings\n");
            const Config base = ThreeRectsOnThreeShapes();
            for (int t = 0; t < 3; ++t)
            {
                auto a = std::make_shared<FieldBoundAnimation>();
                a->Bind(FieldId::SHAPE_GEOMETRY_WIDTH, FieldIndex{0, 0, 0}, std::make_shared<Constant>(55.0f));
                a->SetNeonTarget(t);
                a->Play();
                a->Update(0.1f);
                Config c = base;
                a->Apply(c);
                char msg[112];
                std::snprintf(msg, sizeof(msg), "item 0, target %d writes the shape of rect %d only", t, t);
                Expect(ShapesChanged(base, c) == (1u << t) && c.shapes[t].geometry.width == 55.0f &&
                           c.neon.rects == base.neon.rects,
                       msg);
            }
            {
                // An id names its shape whatever the target is.
                auto a = std::make_shared<FieldBoundAnimation>();
                a->Bind(FieldId::SHAPE_GEOMETRY_WIDTH, FieldIndex{0, 3, 0}, std::make_shared<Constant>(66.0f));
                a->SetNeonTarget(0);
                a->Play();
                a->Update(0.1f);
                Config c = base;
                a->Apply(c);
                Expect(ShapesChanged(base, c) == (1u << 2) && c.shapes[2].geometry.width == 66.0f,
                       "item = shape id 3 writes shape 3 whatever the target");
            }
            {
                // Item 0 with no rect at the target: nothing to follow, so nothing
                // is written (D10, as every neon binding).
                auto a = std::make_shared<FieldBoundAnimation>();
                a->Bind(FieldId::SHAPE_GEOMETRY_WIDTH, FieldIndex{0, 0, 0}, std::make_shared<Constant>(77.0f));
                a->SetNeonTarget(5);
                a->Play();
                a->Update(0.1f);
                Config c = base;
                a->Apply(c);
                Expect(c == base, "item 0, target past the count writes nothing");
                Config empty = base;
                empty.neon.rects.clear();
                Config after = empty;
                a->Apply(after);
                Expect(after == empty, "item 0, empty rect group writes nothing");
                a->SetNeonTarget(-1);
                Config negative = base;
                a->Apply(negative);
                Expect(negative == base, "item 0, negative target writes nothing");
            }
            {
                // A rect whose shapeId is 0 or dangling follows the first shape.
                Config c = base;
                c.neon.rects[1].shapeId = 99;
                auto a = std::make_shared<FieldBoundAnimation>();
                a->Bind(FieldId::SHAPE_GEOMETRY_WIDTH, FieldIndex{0, 0, 0}, std::make_shared<Constant>(88.0f));
                a->SetNeonTarget(1);
                a->Play();
                a->Update(0.1f);
                Config before = c;
                a->Apply(c);
                Expect(ShapesChanged(before, c) == 1u && c.shapes[0].geometry.width == 88.0f,
                       "item 0 on a rect with a dangling shapeId writes the first shape");
                Expect(!a->Bind(FieldId::SHAPE_GEOMETRY_WIDTH, FieldIndex{0, -1, 0}, std::make_shared<Constant>(1.0f)),
                       "a negative shape id is refused at Bind");
            }
        }

        void CheckRestoreAndBaseline()
        {
            std::printf("baseline and RESTORE\n");
            const Config base = ThreeRects();
            auto a = std::make_shared<FieldBoundAnimation>();
            a->Bind(FieldId::NEON_RECT_GLOW_RADIUS, std::make_shared<Constant>(55.0f));
            a->SetNeonTarget(1);
            a->SetEndAction(EndAction::RESTORE);
            a->CaptureBaseline(base);
            a->Play();
            a->Update(0.1f);
            Config c = base;
            a->Apply(c);
            Expect(OnlyWritten(base, c, 1u << 1), "playing writes rect 1");
            a->Stop();
            c.neon.rects[0].glowRadius = 99.0f; // a host edit to a rect the animation does not own
            a->Apply(c);
            Expect(c.neon.rects[1].glowRadius == base.neon.rects[1].glowRadius, "RESTORE writes the baseline back into rect 1");
            Expect(c.neon.rects[0].glowRadius == 99.0f && c.neon.rects[2].glowRadius == base.neon.rects[2].glowRadius,
                   "RESTORE touches no other rect");
        }

        void CheckGroup()
        {
            std::printf("AnimationGroup\n");
            const Config base = ThreeRects();
            auto group = std::make_shared<AnimationGroup>();
            group->Add(Pulse(0));
            group->Add(Pulse(2));
            group->Play();
            group->Update(0.25f);
            Config c = base;
            group->Apply(c);
            Expect(OnlyWritten(base, c, (1u << 0) | (1u << 2)), "children keep the rects they name");

            group->SetNeonTarget(1); // forwarded to the children held now
            Expect(group->GetNeonTarget() == 1 && group->GetChildren()[0]->GetNeonTarget() == 1 &&
                       group->GetChildren()[1]->GetNeonTarget() == 1,
                   "setting the group's target retargets its current children");
            c = base;
            group->Apply(c);
            Expect(OnlyWritten(base, c, 1u << 1), "and they write rect 1 only");

            group->Add(Pulse(2));
            group->SetNeonTarget(0);
            group->Add(Pulse(2));
            Expect(group->GetChildren()[3]->GetNeonTarget() == 2 && group->GetChildren()[0]->GetNeonTarget() == 0,
                   "a child added later keeps its own target");
        }

        void CheckAccessor()
        {
            std::printf("Config::GetNeonRect\n");
            Config c = ThreeRects();
            Expect(c.GetNeonRect(0) == &c.neon.rects[0] && c.GetNeonRect(2) == &c.neon.rects[2], "indices map to rects");
            Expect(c.GetNeonRect(3) == nullptr && c.GetNeonRect(-1) == nullptr, "past the count and negative are nullptr");
            Expect(c.GetNeonRectOrDefault(9) == NeonRectConfig(), "OrDefault reads a default rect past the count");
        }
    }

    /// `neon-scale-check animation-target [--verbose]`: the animations' neon
    /// target (`Animation::SetNeonTarget`, step 5 of the multi-rect plan).
    /// CPU only - it needs no GL context.
    ///
    /// Builds a Config of three rects with distinct values and drives
    /// animations through `Animation::Apply`, asserting which rect each one
    /// writes: a preset (`IntensityPulse`) and a `FieldBoundAnimation`
    /// (scalar, segment, arc bindings) targeted at rect 0,
    /// 1 and 2 each change that rect and no other; a target past the count, a
    /// negative one and an empty group write nothing and do not crash; the
    /// RESTORE end action writes the baseline back into the targeted rect only;
    /// an `AnimationGroup` forwards a set to the children it holds, while
    /// children added later keep their own; and the default target, 0, is the
    /// rect every animation wrote before the target existed. Returns the
    /// process exit code: non-zero on any failed assertion.
    int AnimationTargetCheck(int argc, char **argv)
    {
        for (int i = 2; i < argc; ++i)
        {
            if (std::strcmp(argv[i], "--verbose") == 0)
            {
                gVerbose = true;
            }
        }
        CheckAccessor();
        CheckPresetTargets();
        CheckFieldBoundTargets();
        CheckShapeBindings();
        CheckRestoreAndBaseline();
        CheckGroup();
        std::printf("animation-target: %s (%d failure%s)\n", gFailures == 0 ? "PASS" : "FAIL", gFailures,
                    gFailures == 1 ? "" : "s");
        return gFailures == 0 ? 0 : 1;
    }
}
