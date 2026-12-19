#ifndef _EDGE_LIGHTING_UNIFORM_BUFFER_H_
#define _EDGE_LIGHTING_UNIFORM_BUFFER_H_

#include "core/gl-context.h"
#include "gl/gl-header.h"
#include "gl/version-stamp.h"
#include "util/log-util.h"
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace EdgeLighting
{
    /// RAII wrapper around an OpenGL uniform buffer object (UBO).
    ///
    /// Backs a std140 `uniform` block. @ref SetData caches the last-uploaded
    /// bytes and skips the GL call when the contents are unchanged (same idea
    /// as ShaderProgram's per-uniform caches). Move-only.
    ///
    /// Context loss (see @ref GLContext): a stale name is forgotten, never
    /// deleted. The first use afterwards makes a new, EMPTY buffer and drops
    /// the cached bytes, so the next @ref SetData uploads even when the bytes
    /// are the ones the lost buffer held, and the stamp has already been
    /// renewed (a key naming it misses).
    class UniformBuffer
    {
    public:
        /// Generates a new UBO.
        /// @param name  Optional label used in log messages (default "unnamed").
        UniformBuffer(const char *name = nullptr)
            : mName(name ? name : "unnamed")
        {
            GLuint ubo = 0;
            glGenBuffers(1, &ubo);
            mUbo.Set(ubo);
            LOG_I("UniformBuffer[%s] created (ubo=%u).", mName.c_str(), ubo);
        }

        ~UniformBuffer()
        {
            const GLuint ubo = mUbo.Take();
            if (ubo != 0)
            {
                glDeleteBuffers(1, &ubo);
            }
            LOG_I("UniformBuffer[%s] destroyed.", mName.c_str());
        }

        UniformBuffer(const UniformBuffer &) = delete;
        UniformBuffer &operator=(const UniformBuffer &) = delete;

        UniformBuffer(UniformBuffer &&other) noexcept
            : mUbo(other.mUbo), mName(std::move(other.mName)), mCache(std::move(other.mCache)),
              mStamp(std::move(other.mStamp))
        {
            other.mUbo.Forget();
            LOG_I("UniformBuffer[%s] moved (ubo=%u).", mName.c_str(), mUbo.Get());
        }

        UniformBuffer &operator=(UniformBuffer &&other) noexcept
        {
            if (this != &other)
            {
                const GLuint ubo = mUbo.Take();
                if (ubo != 0)
                {
                    glDeleteBuffers(1, &ubo);
                }
                LOG_I("UniformBuffer[%s] move-assign replaced (ubo=%u->%u).",
                      mName.c_str(), ubo, other.mUbo.Get());
                mUbo = other.mUbo;
                mName = std::move(other.mName);
                mCache = std::move(other.mCache);
                mStamp = std::move(other.mStamp);
                other.mUbo.Forget();
            }
            return *this;
        }

        /// Uploads @p size bytes of block data (std140-packed by the caller).
        /// Skips the GL call when identical to the previous upload.
        void SetData(const void *data, size_t size, GLenum usage = GL_DYNAMIC_DRAW)
        {
            const uint8_t *bytes = static_cast<const uint8_t *>(data);
            ensureName();
            if (mCache.size() == size && std::memcmp(mCache.data(), bytes, size) == 0)
            {
                return;
            }

            mCache.assign(bytes, bytes + size);
            glBindBuffer(GL_UNIFORM_BUFFER, mUbo.Get());
            glBufferData(GL_UNIFORM_BUFFER, size, data, usage);
            glBindBuffer(GL_UNIFORM_BUFFER, 0);
            mStamp.Bump();
        }

        /// Which block this is and which bytes it holds: bumped by each
        /// @ref SetData that actually uploaded. A call that repeated the
        /// previous bytes is skipped above and does not bump, so an unchanged
        /// stamp means the shader reads exactly what it read when the stamp was
        /// taken. The id is process-unique and travels with the GL buffer on a
        /// move, so a block destroyed and a new one made at the same address
        /// cannot match the old one's key.
        const Stamp &GetStamp() const { return mStamp; }

        /// The stamp's version; see @ref GetStamp.
        uint64_t GetVersion() const { return mStamp.GetVersion(); }

        /// Attaches the buffer to @p bindingPoint. Pairs with
        /// ShaderProgram::SetUniformBlockBinding on the same point.
        void BindBase(GLuint bindingPoint) const
        {
            glBindBufferBase(GL_UNIFORM_BUFFER, bindingPoint, ensureName());
        }

        /// Relabel the buffer in log messages - for an owner that makes several
        /// of one kind and has to tell them apart.
        void SetName(const char *name) { mName = name ? name : "unnamed"; }

    private:
        /// A stale name is forgotten (never deleted) and replaced; the cached
        /// bytes go with it, since they described the lost buffer's contents.
        GLuint ensureName() const
        {
            if (mUbo.IsStale())
            {
                mUbo.Take();
                GLuint ubo = 0;
                glGenBuffers(1, &ubo);
                mUbo.Set(ubo);
                mCache.clear();
            }
            return mUbo.Get();
        }

        mutable GLName mUbo; ///< Uniform Buffer Object name.
        std::string mName = "unnamed";
        mutable std::vector<uint8_t> mCache; ///< Last-uploaded bytes; skips redundant glBufferData.
        Stamp mStamp;                ///< Bumped by uploads that changed the contents; see GetStamp.
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_UNIFORM_BUFFER_H_
