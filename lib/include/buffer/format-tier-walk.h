#ifndef _EDGE_LIGHTING_FORMAT_TIER_WALK_H_
#define _EDGE_LIGHTING_FORMAT_TIER_WALK_H_

#include <cstddef>

namespace EdgeLighting
{
    /// The walk down a buffer's format list, with no GL, for
    /// SharedBuffer::BeginWrite and the neon's ResizeInBestFormat.
    ///
    /// From @p tier on, calls @p allocate(t) until one returns true, and
    /// @p onFallback(t) after each refusal with a lower tier left. Success leaves
    /// @p tier at the tier that allocated. If every tier refuses, @p tier goes
    /// back to 0: that is a moment (out of memory, a size past the limit), not a
    /// verdict on the formats.
    /// @return whether any tier allocated.
    template <typename AllocateFn, typename FallbackFn>
    inline bool WalkFormatTiers(size_t count, size_t &tier, AllocateFn allocate, FallbackFn onFallback)
    {
        for (size_t t = tier; t < count; ++t)
        {
            if (allocate(t))
            {
                tier = t;
                return true;
            }
            if (t + 1 < count)
            {
                onFallback(t);
            }
        }
        tier = 0;
        return false;
    }
} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_FORMAT_TIER_WALK_H_
