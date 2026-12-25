#ifndef _EDGE_LIGHTING_MESH_UPLOAD_H_
#define _EDGE_LIGHTING_MESH_UPLOAD_H_

#include <cstddef>
#include <cstring>
#include <vector>

namespace EdgeLighting
{
    /// Whether an upload of @p floatCount floats from @p data can be skipped: the
    /// buffer still holds data (not before the first upload or after a context
    /// loss) and @p last is byte-identical. Never a hash: a collision would leave a
    /// stale mesh on screen.
    inline bool MeshUploadIsRedundant(const std::vector<float> &last, bool bufferHoldsData, const float *data,
                                      size_t floatCount)
    {
        if (!bufferHoldsData || last.size() != floatCount)
        {
            return false;
        }
        return floatCount == 0 || std::memcmp(last.data(), data, floatCount * sizeof(float)) == 0;
    }

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_MESH_UPLOAD_H_
