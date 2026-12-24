#ifndef _NEON_SCALE_CHECK_SUMMED_REFERENCE_H_
#define _NEON_SCALE_CHECK_SUMMED_REFERENCE_H_

// The ideal of several rects' glows ADDING before one tone map,
// tonemap(sum E_i), built from each rect's OWN single-rect effect by inverting
// its tone map. `notch` measures over-compositing against it and
// `batch-reference` holds the library's summed buffer to it, so both share one
// construction. Include after instances-common.h (BufferTap).

#include "instances-common.h"

#include "renderer/neon/neon-tuning.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace NeonScaleCheck
{
    namespace SummedReference
    {
        using InstancesCommon::BufferTap;

        /// The inverse's ceiling for the peak channel before the tone map's own
        /// m = max(c)^(1/GAMMA): a half-float texel that rounded up to 1.0 has no
        /// finite emission; it is clamped here and counted.
        static const double INVERSE_M_MAX = 0.9999;

        typedef std::array<double, 3> Rgb;

        /// neonToneMap (neon-grade.glsl), in double: Reinhard on the peak channel,
        /// scaling the others by the same ratio, then the gamma.
        inline Rgb ToneMap(const Rgb &e)
        {
            const double peak = std::max(e[0], std::max(e[1], e[2]));
            const double mapped = peak / (peak + double(TONE_MAP_SHOULDER));
            const double k = mapped / std::max(peak, 1e-6);
            Rgb out;
            for (int c = 0; c < 3; ++c)
            {
                out[size_t(c)] = std::pow(std::max(e[size_t(c)] * k, 0.0), double(GAMMA_EXPONENT));
            }
            return out;
        }

        /// The inverse of ToneMap for a texel c: m = max(c)^(1/GAMMA), peak = 0.6 m / (1 - m),
        /// E = c^(1/GAMMA) * (peak + 0.6). @p clamped is set when m had to be held below 1.
        inline Rgb InverseToneMap(const Rgb &c, bool &clamped)
        {
            Rgb lin;
            double m = 0.0;
            for (int i = 0; i < 3; ++i)
            {
                lin[size_t(i)] = std::pow(std::max(c[size_t(i)], 0.0), 1.0 / double(GAMMA_EXPONENT));
                m = std::max(m, lin[size_t(i)]);
            }
            if (m <= 0.0)
            {
                return Rgb{0.0, 0.0, 0.0};
            }
            if (m > INVERSE_M_MAX)
            {
                const double s = INVERSE_M_MAX / m;
                for (double &v : lin)
                {
                    v *= s;
                }
                m = INVERSE_M_MAX;
                clamped = true;
            }
            const double peak = double(TONE_MAP_SHOULDER) * m / (1.0 - m);
            Rgb e;
            for (int i = 0; i < 3; ++i)
            {
                e[size_t(i)] = lin[size_t(i)] * (peak + double(TONE_MAP_SHOULDER));
            }
            return e;
        }

        /// The ideal buffer of @p taps: per texel, ToneMap(sum of the inverses), alpha = its peak channel.
        /// RGBA doubles, bottom row first like the taps. @p clampedTexels counts texels that needed the clamp.
        inline std::vector<double> IdealOf(const std::vector<BufferTap *> &taps, long &clampedTexels)
        {
            const size_t floats = taps.empty() ? 0 : taps[0]->data.size();
            std::vector<double> out(floats, 0.0);
            for (size_t i = 0; i + 3 < floats; i += 4)
            {
                Rgb sum{0.0, 0.0, 0.0};
                bool clamped = false;
                for (const BufferTap *tap : taps)
                {
                    const Rgb c{double(tap->data[i]), double(tap->data[i + 1]), double(tap->data[i + 2])};
                    const Rgb e = InverseToneMap(c, clamped);
                    for (size_t k = 0; k < 3; ++k)
                    {
                        sum[k] += e[k];
                    }
                }
                clampedTexels += clamped ? 1 : 0;
                const Rgb t = ToneMap(sum);
                out[i] = t[0];
                out[i + 1] = t[1];
                out[i + 2] = t[2];
                out[i + 3] = std::min(std::max(t[0], std::max(t[1], t[2])), 1.0);
            }
            return out;
        }
    }
}

#endif // _NEON_SCALE_CHECK_SUMMED_REFERENCE_H_
