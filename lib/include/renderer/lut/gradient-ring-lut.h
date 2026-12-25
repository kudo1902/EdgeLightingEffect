#ifndef _EDGE_LIGHTING_GRADIENT_RING_LUT_H_
#define _EDGE_LIGHTING_GRADIENT_RING_LUT_H_

#include "config/config.h"
#include "renderer/lut/base-lut.h"
#include "util/color-utils.h"
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace EdgeLighting
{
    /// The base colour ring baked into an N x 1 RGBA8 texture (REPEAT on U), shown
    /// through the cross-fade that carries one stop set into the next. Baking the
    /// ring makes the shaders' cost independent of the stops: a sample is one
    /// texture lookup.
    ///
    /// The fade is not state of this class: it is a @ref ColorTransition the
    /// effect stamps into the active config, and @ref Show evaluates it at the
    /// clock time. So the ring on screen is a pure function of (stops, transition,
    /// time), and the neon's copy and the debug strip's agree. Fading whole rings
    /// lets the two stop sets differ in count and position.
    ///
    /// Show is called from OnConfigChanged and Update alike and guards itself.
    class GradientRingLUT : public BaseLUT
    {
    public:
        GradientRingLUT() = default;

        /// Show the ring of (@p stops, @p space, @p size) as @p transition has
        /// carried it to clock time @p time. Cheap to call every frame: re-bakes only
        /// when the first three move, and uploads only when the quantised bytes
        /// change. That second guard matters beyond the upload: the stamp is in the
        /// neon's emission and field keys, so an upload of equal bytes would redraw
        /// all of them.
        ///
        /// @param size  ring width in texels, clamped by ColorUtils::ClampRingSize.
        /// @return true if this call uploaded. A fade does so with no config change,
        ///         so anything cached from the ring keys on @ref GetStamp, not on
        ///         OnConfigChanged.
        bool Show(const std::vector<ColorStop> &stops, BlendSpace space, int size,
                  const ColorTransition &transition, double time)
        {
            size = ColorUtils::ClampRingSize(size);
            if (mTarget.empty() || size != mSize || space != mBakedSpace || stops != mBakedStops)
            {
                mTarget = ColorUtils::BakeRing(stops, space, size);
                mSize = size;
                mBakedStops = stops;
                mBakedSpace = space;
            }

            const std::vector<float> *ring = &mTarget;
            if (transition.Active())
            {
                EvaluateRing(transition, mTarget, time, mShown);
                ring = &mShown;
            }
            return upload(*ring);
        }

        /// Whether every texel last uploaded has alpha 255, so an alpha read anywhere
        /// is exactly 1. The neon skips its pointwise alpha read on such a ring (see
        /// NeonGeometry's IsPerimeterUnread).
        bool IsOpaque() const { return mOpaque; }

    private:
        /// Quantise @p ring to RGBA8 and upload it if that differs from the
        /// texture's current bytes.
        bool upload(const std::vector<float> &ring)
        {
            // A member, so a fade frame allocates nothing.
            mScratch.resize(ring.size());
            bool opaque = true;
            for (size_t i = 0; i < ring.size(); ++i)
            {
                mScratch[i] = ColorUtils::ToByte(ring[i]);
                if (i % 4 == 3 && mScratch[i] != 255)
                {
                    opaque = false;
                }
            }
            if (HasUploaded() && mScratch == mBytes)
            {
                return false;
            }
            mOpaque = opaque;
            std::swap(mBytes, mScratch);

            // One row, sampled at v = 0.5; REPEAT wraps the sweep.
            Upload(mBytes.data(), mSize, /*height=*/1, GL_REPEAT);
            return true;
        }

    private:
        // Kept in float, not bytes, so the fade's blend is exact and only the
        // upload rounds.
        std::vector<float> mTarget;           ///< The ring of the baked stops: the fade's target.
        std::vector<float> mShown;            ///< The ring the transition shows, reused.
        std::vector<unsigned char> mBytes;    ///< What the texture holds.
        std::vector<unsigned char> mScratch;  ///< The candidate bytes, compared with mBytes.
        int mSize = 0;                        ///< Ring width in texels; 0 until the first Show.
        bool mOpaque = false;                 ///< Every uploaded alpha byte is 255; see IsOpaque.

        /// The (stops, blendSpace) behind mTarget - what @ref Show guards on.
        std::vector<ColorStop> mBakedStops;
        BlendSpace mBakedSpace = BlendSpace::RGB;
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_GRADIENT_RING_LUT_H_
