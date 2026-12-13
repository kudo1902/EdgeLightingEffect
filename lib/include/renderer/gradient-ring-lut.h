#ifndef _EDGE_LIGHTING_GRADIENT_RING_LUT_H_
#define _EDGE_LIGHTING_GRADIENT_RING_LUT_H_

#include "core/config.h"
#include "renderer/base-lut.h"
#include "util/color-utils.h"
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace EdgeLighting
{
    /// The base colour ring baked into a 1 x N RGBA8 texture, shown through the
    /// cross-fade that carries one stop set into the next.
    ///
    /// Baking the whole ring on the CPU is what makes the shaders
    /// colour-stop-agnostic: each perimeter sample becomes one texture lookup
    /// instead of an in-shader stops walk and HSV/HSL blend. The texture is
    /// one row, sampled at v = 0.5, REPEAT on U so the sweep wraps.
    ///
    /// RGBA8, not float - see @ref BaseLUT, which owns the texture and the
    /// upload format; the ring quantises through @ref ColorUtils::ToByte on its
    /// way there.
    ///
    /// A colour change does not snap, but the fade is not state of THIS class:
    /// it is a @ref ColorTransition the effect stamps into the active config
    /// (the effect sees the clock, so a paused clock freezes the fade), and
    /// @ref Show evaluates it at the clock time. The ring on screen is then a
    /// pure function of (stops, transition, time) - the same for the neon's
    /// copy and the debug strip's, with nothing to keep in step. Fading in LUT
    /// space (rather than per stop) is what lets a fade run between stop sets
    /// that differ in count or position.
    ///
    /// Owned by NeonRenderer, and by DebugRenderer for its LUT strip. Per frame:
    ///
    ///     // OnConfigChanged and Update - the same call, self-guarding
    ///     mGradientLUT.Show(rect.colorStops, rect.blendSpace, rect.gradientLutSize,
    ///                       rect.colorTransition, clockTime);
    ///     // Render
    ///     mGradientLUT.Bind(0);
    class GradientRingLUT : public BaseLUT
    {
    public:
        GradientRingLUT() = default;

        /// Show the ring of (@p stops, @p space, @p size) as @p transition has
        /// carried it to clock time @p time, uploading only when the quantised
        /// bytes differ from what the texture holds.
        ///
        /// That byte guard is load-bearing, not a micro-optimisation:
        /// @ref BaseLUT::Upload counts EVERY call, and the upload count is part
        /// of the neon's emission-table key and of both field bakes' schedules.
        /// A still or landed ring that re-uploaded each frame would re-key all
        /// of them every frame.
        ///
        /// Cheap to call every frame: the target ring is re-baked only when
        /// (stops, space, size) move, and a landed fade evaluates to the
        /// target itself.
        ///
        /// @param size  ring width in texels. The documented range is 32-256;
        ///              the floor here is only a guard against a nonsense value
        ///              reaching glTexImage2D.
        /// @return true if the ring texture was re-uploaded by this call.
        ///         Anything CACHED from the ring has to be rebuilt when it is -
        ///         a fade moves the texture with no config change to announce
        ///         it, so a consumer gating on OnConfigChanged alone would hold
        ///         a stale derivative for the length of the fade. The neon
        ///         emission table is that consumer, and catches it through
        ///         @ref GetUploadCount; see @c NeonRenderer::isEmissionTableStale.
        bool Show(const std::vector<ColorStop> &stops, BlendSpace space, int size,
                  const ColorTransition &transition, double time)
        {
            size = std::max(size, ColorUtils::MIN_RING_SIZE);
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

        /// Whether every texel of the ring as last uploaded has alpha 255 -
        /// so a read of its alpha anywhere, filtered or not, is exactly 1.0.
        /// Tracks the UPLOAD, cross-fade frames included, not the stops. The
        /// neon skips its pointwise alpha read on a ring like this; see
        /// @c NeonRenderer's IsPerimeterUnread.
        bool IsOpaque() const { return mOpaque; }

    private:
        /// Quantise @p ring to RGBA8 and upload it if that differs from the
        /// texture's current bytes.
        bool upload(const std::vector<float> &ring)
        {
            // Held as a member so a fade frame does no heap allocation.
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

            // 1-row 2D texture (sampled at v = 0.5 in the shader). REPEAT on
            // the U axis lets the gradient sweep wrap naturally.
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
