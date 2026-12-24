#ifndef _EDGE_LIGHTING_COLOR_TRANSITION_H_
#define _EDGE_LIGHTING_COLOR_TRANSITION_H_

#include <algorithm>
#include <cmath>
#include <vector>

#include "util/log-util.h"

namespace EdgeLighting
{
    /// The cross-fade of a neon rect's base colour ring, as DATA the effect
    /// stamps into the active config, so the ring on screen is a pure function
    /// of (config, clock time) rather than of how many frames a renderer ticked.
    ///
    /// Why it lives in the config and not in the renderer: a fade that each
    /// renderer advanced by the host's raw frame step ran while the clock was
    /// paused, and the neon's ring and the debug strip's copy had to be kept in
    /// step by hand. With one owner (EdgeLightingEffect, which sees the clock)
    /// every consumer evaluates the same overlay at the same time.
    ///
    /// The TARGET ring is not stored: it is the same rect's colourStops and
    /// blendSpace baked by @c ColorUtils::BakeRing, so there is one copy of that
    /// data. @ref ColorTransition::from "from" is a ring, not a stop list, because a retarget in flight
    /// starts from a blend no stop set describes.
    ///
    /// A runtime member of NeonRectConfig outside the field table (it is derived
    /// state, and a vector of floats is no FieldType): not settable by a host,
    /// not animatable. The effect restamps it on every
    /// refresh, so a host never needs to write it.
    typedef struct ColorTransition
    {
        /// The ring on screen when the fade began, RGBA floats, size * 4.
        /// Empty means no fade: the ring is the target.
        std::vector<float> from;

        /// CLOCK time the fade began at. A double: a clock may stand at days.
        double startTime = 0.0;

        /// Seconds the fade takes (the time constant is a third of it for a chase).
        float duration = 0.0f;

        /// The fade was retargeted while another was in flight: approach the
        /// target exponentially instead of by smoothstep. Restarting a
        /// smoothstep each retarget moved the ring 0.9% of the way a frame, so
        /// a one-second colour drag ended with 23% of it on screen (V34).
        bool chase = false;

        bool Active() const { return !from.empty(); }

        bool operator==(const ColorTransition &o) const
        {
            return startTime == o.startTime && duration == o.duration && chase == o.chase && from == o.from;
        }
        bool operator!=(const ColorTransition &o) const { return !(*this == o); }
    } ColorTransition;

    /// A chase lands once every channel is within this of the target: a quarter
    /// of an 8-bit level, which no upload can show.
    constexpr float COLOR_TRANSITION_LAND_GAP = 0.25f / 255.0f;

    /// The ring the fade @p transition shows at clock time @p time, written to
    /// @p out (resized to @p to's size). Pure: no state, so a seek or a capture
    /// at any clock time is the same function of (config, time).
    ///
    /// A time before the fade's start gives @c from; an inactive fade, a
    /// size mismatch or a non-positive duration give @p to, and so does a
    /// non-finite @p time (logged once): a NaN would otherwise reach the
    /// ring bytes (I130).
    /// @return true once the fade has landed (out is then exactly @p to).
    inline bool EvaluateRing(const ColorTransition &transition, const std::vector<float> &to,
                             double time, std::vector<float> &out)
    {
        if (!transition.Active() || transition.from.size() != to.size() || transition.duration <= 0.0f)
        {
            out = to;
            return true;
        }

        if (!std::isfinite(time))
        {
            static bool logged = false;
            if (!logged)
            {
                logged = true;
                LOG_W("EvaluateRing: the clock time is not finite; showing the transition's end.");
            }
            out = to;
            return true;
        }

        // One narrowing from double, then float math, so the arithmetic is the
        // shape the per-frame step used and only the elapsed time's source moved.
        const float elapsed = static_cast<float>(time - transition.startTime);
        const size_t n = to.size();
        out.resize(n);

        if (elapsed <= 0.0f)
        {
            out = transition.from;
            return false;
        }

        if (transition.chase)
        {
            const float keep = std::exp(-3.0f * elapsed / transition.duration);
            float gap = 0.0f;
            for (size_t i = 0; i < n; ++i)
            {
                out[i] = to[i] + (transition.from[i] - to[i]) * keep;
                gap = std::max(gap, std::fabs(to[i] - out[i]));
            }
            if (gap < COLOR_TRANSITION_LAND_GAP)
            {
                out = to;
                return true;
            }
            return false;
        }

        const float u = std::clamp(elapsed / transition.duration, 0.0f, 1.0f);
        if (u >= 1.0f)
        {
            out = to;
            return true;
        }
        const float s = u * u * (3.0f - 2.0f * u); // smoothstep ease-in-out
        for (size_t i = 0; i < n; ++i)
        {
            out[i] = transition.from[i] + (to[i] - transition.from[i]) * s;
        }
        return false;
    }

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_COLOR_TRANSITION_H_
