#ifndef _EDGE_LIGHTING_BIND_SHARED_BUFFER_H_
#define _EDGE_LIGHTING_BIND_SHARED_BUFFER_H_

#include "buffer/shared-buffer-view.h"
#include "gl/gl-header.h"

namespace EdgeLighting
{
    /// Bind a shared buffer's texture (attachment 0) to texture unit @p unit,
    /// to sample it. Call while @c view.IsReady(): an unallocated buffer binds
    /// texture 0. The reader's counterpart of what the producer does with its
    /// own framebuffer, a sampler object on the unit unbound included, so a
    /// reader that wants its own sampler binds it after this. It lives in the GL
    /// kit so the core headers stay GL-free.
    inline void BindSharedBuffer(const SharedBufferView &view, GLuint unit)
    {
        glActiveTexture(GL_TEXTURE0 + unit);
        glBindTexture(GL_TEXTURE_2D, view.GetTextureId());
        glBindSampler(unit, 0);
    }

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_BIND_SHARED_BUFFER_H_
