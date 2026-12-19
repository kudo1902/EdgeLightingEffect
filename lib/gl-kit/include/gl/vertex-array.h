#ifndef _EDGE_LIGHTING_VERTEX_ARRAY_H_
#define _EDGE_LIGHTING_VERTEX_ARRAY_H_

#include "core/gl-context.h"
#include "gl/gl-header.h"
#include "util/log-util.h"
#include <string>
#include <utility>
#include <vector>

namespace EdgeLighting
{
    /// RAII wrapper combining an OpenGL VAO and a single VBO.
    ///
    /// Provides convenience methods for uploading vertex data, setting
    /// attribute pointers, and issuing draw calls. Move-only.
    ///
    /// Context loss (see @ref GLContext): the names of a lost context are
    /// stale. They are never deleted (the destructor and move-assignment
    /// forget them) and the first use afterwards generates a new, EMPTY pair
    /// and replays the attribute pointers @ref SetAttribPointer recorded, so
    /// the vertex format survives. The vertex DATA does not: its owner uploads
    /// it again (@ref SetVertexData).
    class VertexArray
    {
    public:
        /// Generates a new VAO and VBO.
        /// @param name  Optional label used in log messages (default "unnamed").
        VertexArray(const char *name = nullptr)
            : mName(name ? name : "unnamed")
        {
            generate();
            LOG_I("VertexArray[%s] created (vao=%u, vbo=%u).", mName.c_str(), mVao.Get(), mVbo.Get());
        }

        /// Deletes the VBO and VAO - the live ones; a stale pair is forgotten.
        ~VertexArray()
        {
            deleteLive();
            LOG_I("VertexArray[%s] destroyed.", mName.c_str());
        }

        VertexArray(const VertexArray &) = delete;
        VertexArray &operator=(const VertexArray &) = delete;

        VertexArray(VertexArray &&other) noexcept
            : mVao(other.mVao), mVbo(other.mVbo), mName(std::move(other.mName)),
              mAttribs(std::move(other.mAttribs)), mDataBytes(other.mDataBytes)
        {
            other.mVao.Forget();
            other.mVbo.Forget();
            LOG_I("VertexArray[%s] moved (vao=%u, vbo=%u).", mName.c_str(), mVao.Get(), mVbo.Get());
        }

        VertexArray &operator=(VertexArray &&other) noexcept
        {
            if (this != &other)
            {
                LOG_I("VertexArray[%s] move-assign replaced (vao=%u->%u, vbo=%u->%u).",
                      mName.c_str(), mVao.Get(), other.mVao.Get(), mVbo.Get(), other.mVbo.Get());
                deleteLive();
                mVao = other.mVao;
                mVbo = other.mVbo;
                mName = std::move(other.mName);
                mAttribs = std::move(other.mAttribs);
                mDataBytes = other.mDataBytes;
                other.mVao.Forget();
                other.mVbo.Forget();
            }
            return *this;
        }

        /// Binds the VAO.
        void Bind() const
        {
            ensureNames();
            glBindVertexArray(mVao.Get());
        }

        /// Unbinds the current VAO.
        void Unbind() const
        {
            glBindVertexArray(0);
        }

        /// Binds the internal VBO to @c GL_ARRAY_BUFFER.
        /// Required before calling @c glBufferSubData on this buffer.
        void BindBuffer() const
        {
            ensureNames();
            glBindBuffer(GL_ARRAY_BUFFER, mVbo.Get());
        }

        /// Uploads vertex data to the VBO (binds VAO internally).
        /// @param data  Source data (nullptr to allocate without uploading).
        /// @param size  Size in bytes.
        /// @param usage  GL_STATIC_DRAW, GL_DYNAMIC_DRAW, etc.
        void SetVertexData(const void *data, size_t size, GLenum usage = GL_STATIC_DRAW) const
        {
            Bind();
            glBindBuffer(GL_ARRAY_BUFFER, mVbo.Get());
            glBufferData(GL_ARRAY_BUFFER, size, data, usage);
            mDataBytes = size;
        }

        /// Configures a vertex attribute pointer (enables it automatically).
        /// @param location  Shader layout location index.
        /// @param size      Number of components (1-4).
        /// @param type      GL_FLOAT, etc.
        /// @param stride    Byte stride between consecutive vertices.
        /// @param offset    Byte offset to the first attribute value.
        void SetAttribPointer(GLuint location, GLint size, GLenum type, GLsizei stride, size_t offset) const
        {
            record(Attrib{location, size, type, stride, offset});
            Bind();
            glBindBuffer(GL_ARRAY_BUFFER, mVbo.Get());
            glEnableVertexAttribArray(location);
            glVertexAttribPointer(location, size, type, GL_FALSE, stride, (void *)offset);
        }

        /// Binds the VAO and issues @c glDrawArrays.
        void DrawArrays(GLenum mode, GLint count, GLint first = 0) const
        {
            Bind();
            // A buffer that holds no data - never uploaded, or regenerated
            // empty after a context loss and not yet re-uploaded - must not be
            // drawn: some drivers then read the attribs' offsets as client
            // memory addresses and fault. Skipped, logged once.
            if (mDataBytes == 0)
            {
                if (!mWarnedEmpty)
                {
                    mWarnedEmpty = true;
                    LOG_W("VertexArray[%s] drawn with no vertex data - the draw is skipped.", mName.c_str());
                }
                return;
            }
            glDrawArrays(mode, first, count);
        }

        /// Relabel the array in log messages - for an owner that makes several
        /// of one kind and has to tell them apart.
        void SetName(const char *name) { mName = name ? name : "unnamed"; }

    private:
        typedef struct Attrib
        {
            GLuint location;
            GLint size;
            GLenum type;
            GLsizei stride;
            size_t offset;
        } Attrib;

        /// Remembered by location, so a replay after a context loss has the format.
        void record(const Attrib &attrib) const
        {
            for (Attrib &known : mAttribs)
            {
                if (known.location == attrib.location)
                {
                    known = attrib;
                    return;
                }
            }
            mAttribs.push_back(attrib);
        }

        void generate() const
        {
            GLuint vao = 0;
            GLuint vbo = 0;
            glGenVertexArrays(1, &vao);
            glGenBuffers(1, &vbo);
            mVao.Set(vao);
            mVbo.Set(vbo);
        }

        /// A stale pair (its context is gone) is forgotten, never deleted, and
        /// replaced by a new pair with the recorded attribute pointers.
        void ensureNames() const
        {
            if (!mVao.IsStale() && !mVbo.IsStale())
            {
                return;
            }
            mVao.Take();
            mVbo.Take();
            generate();
            mDataBytes = 0; // The new buffer is empty: its owner re-uploads.
            glBindVertexArray(mVao.Get());
            glBindBuffer(GL_ARRAY_BUFFER, mVbo.Get());
            for (const Attrib &a : mAttribs)
            {
                glEnableVertexAttribArray(a.location);
                glVertexAttribPointer(a.location, a.size, a.type, GL_FALSE, a.stride, (void *)a.offset);
            }
            LOG_I("VertexArray[%s] regenerated after a context loss (vao=%u, vbo=%u).", mName.c_str(),
                  mVao.Get(), mVbo.Get());
        }

        void deleteLive()
        {
            const GLuint vbo = mVbo.Take();
            if (vbo != 0)
            {
                glDeleteBuffers(1, &vbo);
            }
            const GLuint vao = mVao.Take();
            if (vao != 0)
            {
                glDeleteVertexArrays(1, &vao);
            }
        }

    private:
        mutable GLName mVao; ///< Vertex Array Object name.
        mutable GLName mVbo; ///< Vertex Buffer Object name.
        std::string mName = "unnamed";
        mutable std::vector<Attrib> mAttribs; ///< See @ref record.
        mutable size_t mDataBytes = 0;        ///< Bytes last given to glBufferData; 0 = empty (see DrawArrays).
        mutable bool mWarnedEmpty = false;
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_VERTEX_ARRAY_H_
