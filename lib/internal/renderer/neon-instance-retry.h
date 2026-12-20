#ifndef _EDGE_LIGHTING_NEON_INSTANCE_RETRY_H_
#define _EDGE_LIGHTING_NEON_INSTANCE_RETRY_H_

namespace EdgeLighting
{
    /// Whether NeonRenderer should try to build instances up to @p wanted
    /// (I117). @p failedCount is the instance count whose build last failed, 0
    /// for none. The same count asked again would build the same instance
    /// from the same resources and fail again - on every config change, which
    /// under an animation is every frame, each time constructing and
    /// destroying uniform buffers, VAOs and framebuffers - so it is not
    /// retried. Any other count is: a smaller one needs no build, a larger one
    /// is a different attempt. A context loss or restore clears the record
    /// (the caller sets @p failedCount to 0).
    inline bool ShouldRetryInstances(int wanted, int failedCount)
    {
        return failedCount == 0 || wanted != failedCount;
    }
} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_NEON_INSTANCE_RETRY_H_
