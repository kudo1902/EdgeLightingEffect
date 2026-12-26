#ifndef _EDGE_LIGHTING_FORMAT_TIER_WALK_H_
#define _EDGE_LIGHTING_FORMAT_TIER_WALK_H_

#include <cstddef>

namespace EdgeLighting
{
    /// The walk down a buffer's format list, with no GL, for
    /// SharedBuffer::BeginWrite and the neon's ResizeInBestFormat.
    ///
    /// From @p tier on, calls @p allocate(t) until one returns true, then
    /// @p onFallback(t) for each tier refused on the way: nothing fell back until
    /// a lower one allocated. Success leaves @p tier at the tier that allocated, so
    /// a fallback is reported once. If every tier refuses, @p tier goes back to 0:
    /// that is a moment (out of memory, a size past the limit), not a verdict on
    /// the formats, and the next call walks them all again.
    /// @return whether any tier allocated.
    template <typename AllocateFn, typename FallbackFn>
    inline bool WalkFormatTiers(size_t count, size_t &tier, AllocateFn allocate, FallbackFn onFallback)
    {
        for (size_t t = tier; t < count; ++t)
        {
            if (allocate(t))
            {
                for (size_t refused = tier; refused < t; ++refused)
                {
                    onFallback(refused);
                }
                tier = t;
                return true;
            }
        }
        tier = 0;
        return false;
    }
} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_FORMAT_TIER_WALK_H_
