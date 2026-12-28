#ifndef _EDGE_LIGHTING_COLOR_UTILS_H_
#define _EDGE_LIGHTING_COLOR_UTILS_H_

#include "config/config.h"
#include <glm/glm.hpp>
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace EdgeLighting
{
    namespace ColorUtils
    {
        inline glm::vec3 RgbToHsv(glm::vec3 c)
        {
            float r = c.r, g = c.g, b = c.b;
            float mx = std::max({r, g, b});
            float mn = std::min({r, g, b});
            float d = mx - mn;
            float h = 0.0f;
            if (d > 1e-10f)
            {
                if (mx == r)
                {
                    h = std::fmod((g - b) / d, 6.0f);
                }
                else if (mx == g)
                {
                    h = (b - r) / d + 2.0f;
                }
                else
                {
                    h = (r - g) / d + 4.0f;
                }

                h /= 6.0f;
                if (h < 0.0f)
                {
                    h += 1.0f;
                }
            }
            return glm::vec3(h, mx > 1e-10f ? d / mx : 0.0f, mx);
        }

        inline glm::vec3 HsvToRgb(glm::vec3 c)
        {
            float h = c.x, s = c.y, v = c.z;
            float r = v, g = v, b = v;
            if (s > 0.0f && v > 0.0f)
            {
                h = (h - std::floor(h)) * 6.0f;
                // A tiny negative hue rounds up to a whole lap: sector 6 is sector 0.
                h = (h >= 6.0f) ? 0.0f : h;
                int i = static_cast<int>(h);
                float f = h - static_cast<float>(i);
                float p = v * (1.0f - s);
                float q = v * (1.0f - s * f);
                float t = v * (1.0f - s * (1.0f - f));
                switch (i)
                {
                case 0:
                {
                    r = v;
                    g = t;
                    b = p;
                    break;
                }
                case 1:
                {
                    r = q;
                    g = v;
                    b = p;
                    break;
                }
                case 2:
                {
                    r = p;
                    g = v;
                    b = t;
                    break;
                }
                case 3:
                {
                    r = p;
                    g = q;
                    b = v;
                    break;
                }
                case 4:
                {
                    r = t;
                    g = p;
                    b = v;
                    break;
                }
                default:
                {
                    r = v;
                    g = p;
                    b = q;
                    break;
                }
                }
            }
            return glm::vec3(r, g, b);
        }

        /// @p c is clamped to [0, 1] first: HSL is defined there only. An animation can
        /// write a channel outside it, where the saturation's divisor reaches 0.
        inline glm::vec3 RgbToHsl(glm::vec3 c)
        {
            c = glm::clamp(c, 0.0f, 1.0f);
            float r = c.r, g = c.g, b = c.b;
            float mx = std::max({r, g, b});
            float mn = std::min({r, g, b});
            float l = 0.5f * (mx + mn);
            float h = 0.0f, s = 0.0f;
            float d = mx - mn;
            if (d > 1e-10f)
            {
                s = (l > 0.5f) ? d / (2.0f - mx - mn) : d / (mx + mn);
                if (mx == r)
                {
                    h = std::fmod((g - b) / d, 6.0f);
                }
                else if (mx == g)
                {
                    h = (b - r) / d + 2.0f;
                }
                else
                {
                    h = (r - g) / d + 4.0f;
                }
                h /= 6.0f;
                if (h < 0.0f)
                {
                    h += 1.0f;
                }
            }
            return glm::vec3(h, s, l);
        }

        inline glm::vec3 HslToRgb(glm::vec3 c)
        {
            float h = c.x, s = c.y, l = c.z;
            if (s < 1e-10f)
            {
                return glm::vec3(l);
            }
            auto hueToRgb = [](float p, float q, float t)
            {
                if (t < 0.0f)
                {
                    t += 1.0f;
                }
                if (t > 1.0f)
                {
                    t -= 1.0f;
                }
                if (t < 1.0f / 6.0f)
                {
                    return p + (q - p) * 6.0f * t;
                }
                if (t < 0.5f)
                {
                    return q;
                }
                if (t < 2.0f / 3.0f)
                {
                    return p + (q - p) * (2.0f / 3.0f - t) * 6.0f;
                }
                return p;
            };
            float q = (l < 0.5f) ? l * (1.0f + s) : l + s - l * s;
            float p = 2.0f * l - q;
            return glm::vec3(hueToRgb(p, q, h + 1.0f / 3.0f),
                             hueToRgb(p, q, h),
                             hueToRgb(p, q, h - 1.0f / 3.0f));
        }

        /// Blend two stops: the colour in @p space, alpha always linearly, since it is
        /// an emission scale and not a colour channel.
        inline glm::vec4 BlendStops(glm::vec4 a, glm::vec4 b, float t, BlendSpace space)
        {
            float alpha = glm::mix(a.a, b.a, t);
            if (space == BlendSpace::HSV || space == BlendSpace::HSL)
            {
                glm::vec3 ha = (space == BlendSpace::HSV) ? RgbToHsv(glm::vec3(a)) : RgbToHsl(glm::vec3(a));
                glm::vec3 hb = (space == BlendSpace::HSV) ? RgbToHsv(glm::vec3(b)) : RgbToHsl(glm::vec3(b));
                // A grey stop has no hue, and the conversions report 0 (red) for it: it takes
                // the other stop's hue, or a blue -> white blend passes through pink.
                const auto achromatic = [space](const glm::vec3 &c)
                { return c.y <= 1e-6f || (space == BlendSpace::HSV && c.z <= 1e-6f); };
                if (achromatic(ha) && !achromatic(hb))
                {
                    ha.x = hb.x;
                }
                else if (achromatic(hb) && !achromatic(ha))
                {
                    hb.x = ha.x;
                }
                float dh = hb.x - ha.x;
                if (dh > 0.5f)
                {
                    dh -= 1.0f;
                }
                if (dh < -0.5f)
                {
                    dh += 1.0f;
                }
                glm::vec3 mid(ha.x + dh * t,
                              glm::mix(ha.y, hb.y, t),
                              glm::mix(ha.z, hb.z, t));
                glm::vec3 rgb = (space == BlendSpace::HSV) ? HsvToRgb(mid) : HslToRgb(mid);
                return glm::vec4(rgb, alpha);
            }
            return glm::vec4(glm::mix(glm::vec3(a), glm::vec3(b), t), alpha);
        }

        /// Quantise a [0, 1] channel to 8 bits, rounding to nearest as GL's own
        /// float-to-unorm conversion does. A bare cast truncates and darkens.
        inline unsigned char ToByte(float v)
        {
            return static_cast<unsigned char>(std::clamp(v * 255.0f + 0.5f, 0.0f, 255.0f));
        }

        /// @p stops in ascending position, as @ref SampleRing and @ref SampleSpan
        /// require; an unsorted list gives a wrong gradient, not an error, and nothing
        /// upstream guarantees the order (an animation can move one stop past
        /// another). Stable: stops at one position keep their order, which decides the
        /// hard edge between them. Copies, so sort once per bake, not per sample.
        inline std::vector<ColorStop> SortStops(std::vector<ColorStop> stops)
        {
            std::stable_sort(stops.begin(), stops.end(),
                             [](const ColorStop &a, const ColorStop &b)
                             {
                                 return a.position < b.position;
                             });
            return stops;
        }

        /// @ref SortStops for a cyclic ring: a position outside [0, 1] is first moved
        /// in by whole laps. 1 stays 1, the ring's end: at 0 it would tie with a stop
        /// there and turn a ramp into a hard edge.
        inline std::vector<ColorStop> SortRingStops(std::vector<ColorStop> stops)
        {
            for (ColorStop &stop : stops)
            {
                if (stop.position < 0.0f || stop.position > 1.0f)
                {
                    stop.position -= std::floor(stop.position);
                }
            }
            return SortStops(std::move(stops));
        }

        /// Sample a cyclic stop ring at perimeter position @p pos: past the last stop it wraps
        /// to the first. For @c NeonRectConfig::colorStops. The rows of an arc or segment are
        /// spans, not rings (@ref SampleSpan); using the wrong one is silent.
        ///
        /// Returns straight RGBA; do not premultiply. Alpha scales the emission, and
        /// the shader normalises the gathered colour, which would divide it back out.
        ///
        /// @pre @p stops sorted and in [0, 1] (@ref SortRingStops).
        inline glm::vec4 SampleRing(float pos,
                                    const std::vector<ColorStop> &stops,
                                    BlendSpace blendSpace)
        {
            int count = static_cast<int>(stops.size());
            if (count <= 0)
            {
                return glm::vec4(1.0f);
            }
            if (count == 1)
            {
                return stops[0].color;
            }
            for (int i = 0; i < count; i++)
            {
                int next = (i + 1 < count) ? i + 1 : 0;
                float a = stops[i].position;
                float b = stops[next].position;
                if (next != 0)
                {
                    if (pos >= a && pos < b)
                    {
                        float t = (pos - a) / std::max(b - a, 0.0001f);
                        return BlendStops(stops[i].color, stops[next].color, t, blendSpace);
                    }
                }
                else
                {
                    float wrapLen = (1.0f - a) + b;
                    if (pos >= a)
                    {
                        float t = (pos - a) / std::max(wrapLen, 0.0001f);
                        return BlendStops(stops[i].color, stops[next].color, t, blendSpace);
                    }
                    if (pos < b)
                    {
                        float t = ((1.0f - a) + pos) / std::max(wrapLen, 0.0001f);
                        return BlendStops(stops[i].color, stops[next].color, t, blendSpace);
                    }
                }
            }
            return stops[0].color;
        }

        /// Sample a head-to-tail span at @p pos: outside the stops' range it holds the
        /// first or last colour. For the rows of an arc or a segment; the cyclic
        /// @ref SampleRing would wrap the last colour into the span's head.
        ///
        /// @pre @p stops sorted (@ref SortStops).
        inline glm::vec4 SampleSpan(float pos,
                                    const std::vector<ColorStop> &stops,
                                    BlendSpace blendSpace)
        {
            int count = static_cast<int>(stops.size());
            if (count <= 0)
            {
                return glm::vec4(1.0f);
            }
            if (count == 1 || pos <= stops[0].position)
            {
                return stops[0].color;
            }
            if (pos >= stops[count - 1].position)
            {
                return stops[count - 1].color;
            }
            for (int i = 0; i + 1 < count; i++)
            {
                float a = stops[i].position;
                float b = stops[i + 1].position;
                if (pos >= a && pos < b)
                {
                    float t = (pos - a) / std::max(b - a, 0.0001f);
                    return BlendStops(stops[i].color, stops[i + 1].color, t, blendSpace);
                }
            }
            return stops[count - 1].color;
        }

        /// The narrowest ring a LUT bakes.
        constexpr int MIN_RING_SIZE = 4;

        /// The widest ring a LUT bakes: the texture size GLES 3.0 guarantees. The
        /// field table's maximum for gradientLutSize.
        constexpr int MAX_RING_SIZE = 2048;

        /// A ring width as the LUTs use it: inside [MIN_RING_SIZE, MAX_RING_SIZE].
        inline int ClampRingSize(int size)
        {
            return std::clamp(size, MIN_RING_SIZE, MAX_RING_SIZE);
        }

        /// The ring of @p stops as RGBA floats, @p size texels (clamped): what
        /// GradientRingLUT bakes and a ColorTransition fades toward.
        inline std::vector<float> BakeRing(const std::vector<ColorStop> &stops, BlendSpace space, int size)
        {
            size = ClampRingSize(size);
            // Sorted once here, not per texel.
            const std::vector<ColorStop> sorted = SortRingStops(stops);
            std::vector<float> ring(static_cast<size_t>(size) * 4);
            for (int i = 0; i < size; ++i)
            {
                // i / size, not i / (size - 1): the ring is cyclic, so its last texel sits
                // one step before the wrap.
                const float t = static_cast<float>(i) / static_cast<float>(size);
                const glm::vec4 c = SampleRing(t, sorted, space);
                ring[i * 4 + 0] = c.r;
                ring[i * 4 + 1] = c.g;
                ring[i * 4 + 2] = c.b;
                ring[i * 4 + 3] = c.a;
            }
            return ring;
        }

    } // namespace ColorUtils
} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_COLOR_UTILS_H_
