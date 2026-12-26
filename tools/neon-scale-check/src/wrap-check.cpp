#include "modes.h"

#include "harness.h"
#include "scenes.h"

#include <cstdio>

namespace NeonScaleCheck
{
    namespace
    {
        /// A position and the same one some laps away differ by float rounding only.
        const int WRAP_BOUND = 2;

        const float WRAP_SCALES[] = {1.0f, 0.5f};
        const float LAPS[] = {-3.0f, -2.0f, -1.0f, 1.0f, 2.0f, 5.0f};

        typedef struct WrapCase
        {
            const char *name;
            /// Writes the light under test, moved by @p laps whole laps.
            void (*apply)(NeonRectConfig &rect, float laps);
        } WrapCase;

        void SetArc(NeonRectConfig &rect, float start, float length, bool ownStops)
        {
            rect.arcs.resize(1);
            rect.arcs[0].start = start;
            rect.arcs[0].length = length;
            if (ownStops)
            {
                rect.arcs[0].colorStops = {{0.0f, {1.0f, 0.1f, 0.1f, 1.0f}}, {1.0f, {0.1f, 0.2f, 1.0f, 1.0f}}};
            }
        }

        const WrapCase CASES[] = {
            {"arc", [](NeonRectConfig &r, float laps)
             { SetArc(r, 0.25f + laps, 0.3f, false); }},
            {"arc over the origin", [](NeonRectConfig &r, float laps)
             { SetArc(r, 0.875f + laps, 0.3f, false); }},
            {"arc over the origin, own stops", [](NeonRectConfig &r, float laps)
             { SetArc(r, 0.875f + laps, 0.3f, true); }},
            {"two abutting arcs", [](NeonRectConfig &r, float laps)
             {
                 SetArc(r, 0.75f + laps, 0.5f, true);
                 r.arcs.resize(2);
                 r.arcs[1].start = 0.25f;
                 r.arcs[1].length = 0.25f;
             }},
            {"segment", [](NeonRectConfig &r, float laps)
             {
                 SetArc(r, 0.0f, 1.0f, false);
                 r.segmentBoosts.resize(1);
                 r.segmentBoosts[0].position = 0.9375f + laps;
                 r.segmentBoosts[0].length = 0.2f;
                 r.segmentBoosts[0].boost = 3.0f;
             }},
            {"colour stops", [](NeonRectConfig &r, float laps)
             { r.colorStops = {{0.125f, {1.0f, 0.1f, 0.1f, 1.0f}}, {0.5f + laps, {0.1f, 0.2f, 1.0f, 1.0f}}}; }},
        };

        RGB Fresh(const WrapCase &wrapCase, float scale, float laps)
        {
            Config config = BaseConfig();
            config.neon.resolutionScale = scale;
            NeonRectConfig &rect = config.neon.rects[0];
            rect.hueRotationRate = 0.0f;
            rect.colorTransitionDuration = 0.0f;
            wrapCase.apply(rect, laps);
            EdgeLightingEffect effect;
            CreateEffect(effect);
            return Render(effect, config);
        }
    } // namespace

    /// `neon-scale-check wrap`: every position on the perimeter is cyclic, so an
    /// arc, a segment or a colour stop moved by whole laps draws the same frame.
    /// Returns the process exit code.
    int WrapCheck(int argc, char **argv)
    {
        if (argc > 2)
        {
            std::fprintf(stderr, "wrap: unknown argument %s\n", argv[2]);
            return 2;
        }
        GLSession session;
        int failures = 0;
        for (const WrapCase &wrapCase : CASES)
        {
            for (const float scale : WRAP_SCALES)
            {
                const RGB reference = Fresh(wrapCase, scale, 0.0f);
                // A quarter lap away is another place: the light must be visible at all.
                if (MaxDifference(reference, Fresh(wrapCase, scale, 0.25f)) <= WRAP_BOUND)
                {
                    std::printf("  FAIL  %s, scale %.2f: moving it a quarter lap changed nothing\n", wrapCase.name, scale);
                    ++failures;
                }
                for (const float laps : LAPS)
                {
                    const int worst = MaxDifference(reference, Fresh(wrapCase, scale, laps));
                    const bool ok = worst <= WRAP_BOUND;
                    failures += ok ? 0 : 1;
                    std::printf("  %s  %s, scale %.2f, %+.0f laps: %d level(s)\n", ok ? "ok  " : "FAIL", wrapCase.name,
                                scale, laps, worst);
                }
            }
        }
        std::printf("wrap: %s (%d failure(s))\n", failures == 0 ? "PASS" : "FAIL", failures);
        return failures == 0 ? 0 : 1;
    }
}
