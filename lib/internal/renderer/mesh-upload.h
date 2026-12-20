#ifndef _EDGE_LIGHTING_MESH_UPLOAD_H_
#define _EDGE_LIGHTING_MESH_UPLOAD_H_

#include <cstddef>
#include <cstring>
#include <vector>

namespace EdgeLighting
{
    /// Whether an upload of @p floatCount floats from @p data can be skipped:
    /// the buffer still holds data (@p bufferHoldsData: false after a context
    /// loss or before the first upload) and @p last is byte-identical to the
    /// new vertices. Exact byte comparison on purpose - never a hash: a
    /// collision would leave a stale mesh on screen with nothing to catch it.
    /// Compared as bytes, so -0.0 / +0.0 and NaN payloads count as different.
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
