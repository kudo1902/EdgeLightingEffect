#ifndef _EDGE_LIGHTING_PIXEL_STORE_SCOPE_H_
#define _EDGE_LIGHTING_PIXEL_STORE_SCOPE_H_

#include "gl/gl-header.h"

namespace EdgeLighting
{
    /// Holds GL's pixel-transfer state at "tightly packed rows in client memory"
    /// while it lives, and gives the host's back.
    ///
    /// Every @c glTexImage2D, @c glTexSubImage2D and @c glReadPixels goes inside
    /// one: a buffer left on the transfer binding turns the pointer into an offset
    /// into that buffer (a null one included, so an allocation reads from it too),
    /// and a row length or a skip makes the driver step outside the image.
    ///
    /// Reads five integers, so it is for an upload, an allocation or a readback,
    /// not for a draw. Only the values that differ are set, and set back.
    class PixelStoreScope
    {
    public:
        typedef enum class Direction
        {
            UNPACK, ///< To GL: an upload, or an allocation.
            PACK    ///< From GL: a readback.
        } Direction;

        explicit PixelStoreScope(Direction direction)
            : mTarget(direction == Direction::UNPACK ? GL_PIXEL_UNPACK_BUFFER : GL_PIXEL_PACK_BUFFER)
        {
            const bool unpack = direction == Direction::UNPACK;
            mStores[0] = {static_cast<GLenum>(unpack ? GL_UNPACK_ALIGNMENT : GL_PACK_ALIGNMENT), 1, 4};
            mStores[1] = {static_cast<GLenum>(unpack ? GL_UNPACK_ROW_LENGTH : GL_PACK_ROW_LENGTH), 0, 0};
            mStores[2] = {static_cast<GLenum>(unpack ? GL_UNPACK_SKIP_ROWS : GL_PACK_SKIP_ROWS), 0, 0};
            mStores[3] = {static_cast<GLenum>(unpack ? GL_UNPACK_SKIP_PIXELS : GL_PACK_SKIP_PIXELS), 0, 0};
            for (Store &store : mStores)
            {
                glGetIntegerv(store.name, &store.host);
                if (store.host != store.wanted)
                {
                    glPixelStorei(store.name, store.wanted);
                }
            }
            glGetIntegerv(unpack ? GL_PIXEL_UNPACK_BUFFER_BINDING : GL_PIXEL_PACK_BUFFER_BINDING, &mHostBuffer);
            if (mHostBuffer != 0)
            {
                glBindBuffer(mTarget, 0);
            }
        }

        ~PixelStoreScope()
        {
            for (const Store &store : mStores)
            {
                if (store.host != store.wanted)
                {
                    glPixelStorei(store.name, store.host);
                }
            }
            if (mHostBuffer != 0)
            {
                glBindBuffer(mTarget, static_cast<GLuint>(mHostBuffer));
            }
        }

        PixelStoreScope(const PixelStoreScope &) = delete;
        PixelStoreScope &operator=(const PixelStoreScope &) = delete;

    private:
        typedef struct Store
        {
            GLenum name;
            GLint wanted;
            GLint host;
        } Store;

        GLenum mTarget;
        Store mStores[4];
        GLint mHostBuffer = 0;
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_PIXEL_STORE_SCOPE_H_
