#ifndef _EDGE_LIGHTING_NEON_INSTANCE_RETRY_H_
#define _EDGE_LIGHTING_NEON_INSTANCE_RETRY_H_

namespace EdgeLighting
{
    /// Whether NeonRenderer should try to build instances up to @p wanted, when a
    /// build for @p failedCount failed last (0 for none; the caller clears it on a
    /// context loss). Not for the same count: it would fail again, on every frame
    /// under an animation.
    inline bool ShouldRetryInstances(int wanted, int failedCount)
    {
        return failedCount == 0 || wanted != failedCount;
    }
} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_NEON_INSTANCE_RETRY_H_
