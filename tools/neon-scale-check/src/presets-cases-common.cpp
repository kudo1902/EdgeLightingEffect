#include "presets-cases-common.h"

#include "scenes.h"

namespace NeonScaleCheck
{
    using namespace EdgeLighting;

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

    Config StartArcs(int n, bool stops)
    {
        Config c = StartBase();
        c.neon.rects[0].arcs.clear();
        for (int i = 0; i < n; ++i)
        {
            c.neon.rects[0].arcs.push_back(MakeArc(0.1f + 0.3f * static_cast<float>(i), 0.2f, stops));
        }
        return c;
    }

    Config StartSegments(int n, bool stops)
    {
        Config c = StartBase();
        for (int i = 0; i < n; ++i)
        {
            c.neon.rects[0].segmentBoosts.push_back(MakeSegment(0.15f + 0.3f * static_cast<float>(i), 0.08f, stops));
        }
        return c;
    }

    PresetCase Simple(const Config &start, std::vector<AnimationPtr> animations)
    {
        PresetCase c;
        c.start = start;
        c.animations = std::move(animations);
        return c;
    }

    PresetCase StructuralEndAction(AnimationPtr anim, EndAction action, const Config &start)
    {
        anim->SetEndAction(action);
        anim->SetPlaybackMode(PlaybackMode::ONE_SHOT);
        return Simple(start, {anim});
    }
}
