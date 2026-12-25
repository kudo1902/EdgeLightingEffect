#ifndef _EDGE_LIGHTING_SPAN_ATLAS_LUT_H_
#define _EDGE_LIGHTING_SPAN_ATLAS_LUT_H_

#include "config/config.h"
#include "renderer/lut/base-lut.h"
#include "util/color-utils.h"
#include <algorithm>
#include <vector>

namespace EdgeLighting
{
    /// A gradient atlas: one row per item, its colour stops baked head-to-tail
    /// across its span. Rows of items with no stops stay zero; the shaders know
    /// them by the hasStops flag in the item's light block and take the base
    /// gradient.
    ///
    /// @tparam T anything exposing @c colorStops and @c blendSpace: today
    ///         @ref Arc and @ref SegmentBoost.
    template <typename T>
    class SpanAtlasLUT : public BaseLUT
    {
    public:
        SpanAtlasLUT() = default;

        /// Re-bake and upload the atlas if it would differ from the one uploaded
        /// (@ref isDirty), so it is safe to call on every config change.
        ///
        /// @param items   source list; only the first @p maxRows are baked.
        /// @param width   texels per row, at least 2 (the row walk divides by
        ///                @c width - 1).
        /// @param maxRows atlas height, at least 1: the shader's array cap.
        void Bake(const std::vector<T> &items, int width, int maxRows)
        {
            width = std::max(width, 2);
            maxRows = std::max(maxRows, 1);

            // Clamped before the check, so the snapshot describes what was uploaded.
            if (!isDirty(items, width, maxRows))
            {
                return;
            }

            const int rows = static_cast<int>(std::min(items.size(), static_cast<size_t>(maxRows)));

            // A member, so a re-bake allocates nothing after the first. Zeroed whole: a
            // row with no stops is the zero row.
            mAtlas.assign(static_cast<size_t>(width) * maxRows * 4, 0);

            for (int i = 0; i < rows; ++i)
            {
                const T &item = items[i];
                if (item.colorStops.empty())
                {
                    continue; // row stays zero; shader falls back to base gradient
                }
                // Sorted once per row: SampleSpan needs the stops in order.
                const std::vector<ColorStop> stops = ColorUtils::SortStops(item.colorStops);
                unsigned char *row = mAtlas.data() + (static_cast<size_t>(i) * width * 4);
                for (int x = 0; x < width; ++x)
                {
                    float t = static_cast<float>(x) / static_cast<float>(width - 1);
                    // Clamped, not cyclic: stops that do not reach 0 and 1 hold their end
                    // colours.
                    glm::vec4 c = ColorUtils::SampleSpan(t, stops, item.blendSpace);
                    row[x * 4 + 0] = ColorUtils::ToByte(c.r);
                    row[x * 4 + 1] = ColorUtils::ToByte(c.g);
                    row[x * 4 + 2] = ColorUtils::ToByte(c.b);
                    row[x * 4 + 3] = ColorUtils::ToByte(c.a);
                }
            }

            // CLAMP on U: a row has no wrap at its ends.
            Upload(mAtlas.data(), width, maxRows, GL_CLAMP_TO_EDGE);

            mBaked.clear();
            mBaked.reserve(static_cast<size_t>(rows));
            for (int i = 0; i < rows; ++i)
            {
                mBaked.push_back(BakedRow{items[i].colorStops, items[i].blendSpace});
            }
            mBakedWidth = width;
            mBakedRows = maxRows;
        }

    private:
        /// What a row is baked from, and nothing else of the item: an animation moving
        /// an arc's start or a segment's position does not re-bake the atlas.
        typedef struct BakedRow
        {
            std::vector<ColorStop> colorStops;
            BlendSpace blendSpace = BlendSpace::RGB;
        } BakedRow;

        /// Whether an atlas baked from @p items would differ from the uploaded one.
        /// Positional: swapping two items swaps their rows. Items past @p maxRows
        /// cannot reach the atlas and are ignored.
        bool isDirty(const std::vector<T> &items, int width, int maxRows) const
        {
            if (!HasUploaded() || width != mBakedWidth || maxRows != mBakedRows)
            {
                return true;
            }
            const size_t rows = std::min(items.size(), static_cast<size_t>(maxRows));
            if (rows != mBaked.size())
            {
                return true;
            }
            for (size_t i = 0; i < rows; ++i)
            {
                if (mBaked[i].blendSpace != items[i].blendSpace ||
                    mBaked[i].colorStops != items[i].colorStops)
                {
                    return true;
                }
            }
            return false;
        }

    private:
        std::vector<BakedRow> mBaked;      ///< Snapshot of what produced the current texture.
        std::vector<unsigned char> mAtlas; ///< Reused bake scratch (RGBA8, width * maxRows * 4).
        int mBakedWidth = 0;               ///< Dimensions behind the current texture; 0 until
        int mBakedRows = 0;                ///< the first bake.
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_SPAN_ATLAS_LUT_H_
