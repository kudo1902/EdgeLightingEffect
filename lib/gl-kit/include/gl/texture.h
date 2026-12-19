#ifndef _EDGE_LIGHTING_TEXTURE_H_
#define _EDGE_LIGHTING_TEXTURE_H_

#include "core/gl-context.h"
#include "gl/gl-header.h"

namespace EdgeLighting
{
    /// A GL texture name. Created in the constructor.
    ///
    /// Context loss (see @ref GLContext): a name from a lost context is stale.
    /// It is never deleted (the destructor, move-assignment and @ref GetId's
    /// users cannot reach GL with it), @ref IsValid is false for it, @ref GetId
    /// reads 0, and the first use that needs a texture (@c Bind, an upload in a
    /// subclass) generates a fresh, EMPTY one - the owner re-specifies it.
    class Texture
    {
    public:
        Texture()
        {
            GLuint id = 0;
            glGenTextures(1, &id);
            mName.Set(id);
        }

        virtual ~Texture()
        {
            const GLuint id = mName.Take();
            if (id != 0)
            {
                glDeleteTextures(1, &id);
            }
        }

        Texture(const Texture &) = delete;
        Texture &operator=(const Texture &) = delete;

        Texture(Texture &&other) noexcept
            : mName(other.mName)
        {
            other.mName.Forget();
        }

        Texture &operator=(Texture &&other) noexcept
        {
            if (this != &other)
            {
                const GLuint id = mName.Take();
                if (id != 0)
                {
                    glDeleteTextures(1, &id);
                }
                mName = other.mName;
                other.mName.Forget();
            }
            return *this;
        }

        /// The live name, 0 when it is stale or moved from.
        GLuint GetId() const { return mName.Get(); }
        bool IsValid() const { return mName.IsLive(); }

    protected:
        /// The name to use: a stale one (its context is gone) is forgotten, not
        /// deleted, and replaced by a new texture. Const because Bind is.
        GLuint ensureName() const
        {
            if (mName.IsStale())
            {
                mName.Take();
                GLuint id = 0;
                glGenTextures(1, &id);
                mName.Set(id);
            }
            return mName.Get();
        }

    private:
        mutable GLName mName;
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_TEXTURE_H_
