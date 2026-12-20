#ifndef _EDGE_LIGHTING_FORMAT_TIER_WALK_H_
#define _EDGE_LIGHTING_FORMAT_TIER_WALK_H_

#include <cstddef>

namespace EdgeLighting
{
    /// The walk down a buffer's format list, with no GL in it: the decision of
    /// which tier a buffer latches, written once for SharedBuffer::BeginWrite
    /// and the neon's ResizeInBestFormat so a CPU test can hold it (I116).
    ///
    /// Starting at @p tier, call @p allocate(t) for each tier t in turn until
    /// one returns true, calling @p onFallback(t) after a refusal that has a
    /// lower tier to fall to.
    ///
    /// The rule: a downgrade is latched only when a LOWER tier SUCCEEDS.
    ///   - Success at tier t leaves @p tier = t, so a driver that refused the
    ///     best format is not asked again.
    ///   - A TOTAL failure - every tier from @p tier down refused - leaves
    ///     @p tier = 0. A total failure is a moment (out of memory, a size
    ///     past the texture limit), not a verdict on the formats, so the next
    ///     attempt retries from the top. Latching the last tier there made
    ///     every later write 8-bit for the session.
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
