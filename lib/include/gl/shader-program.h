#ifndef _EDGE_LIGHTING_SHADER_PROGRAM_H_
#define _EDGE_LIGHTING_SHADER_PROGRAM_H_

#include "gl/gl-header.h"
#include "gl/uniform.h"
#include "util/log-util.h"
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace EdgeLighting
{
    /// RAII wrapper around a GL shader program.
    ///
    /// On top of the usual compile/link/use lifecycle, this class logs
    /// compile/link errors with the shader's @p name for easy attribution and
    /// hands out uniform handles: @ref Resolve looks a name up ONCE, after
    /// link, and the returned @ref Uniform carries the location and the last
    /// value uploaded, skipping the GL call when the value is unchanged. There
    /// is no set-by-name: a renderer keeps a struct of handles per program and
    /// links it right after building the program.
    ///
    /// Caller contract: call @ref Use before setting through a handle.
    class ShaderProgram
    {
    public:
        ShaderProgram() = default;

        /// Compile @p vertSrc + @p fragSrc and link them. @p name (optional) is
        /// only used for log messages - pass the renderer / shader name so
        /// errors are attributable when several programs live in one process.
        ShaderProgram(const char *vertSrc, const char *fragSrc, const char *name = nullptr)
            : mName(name ? name : "unnamed")
        {
            GLuint vs = compileShader(GL_VERTEX_SHADER, vertSrc, "vertex", mName.c_str());
            if (!vs)
            {
                return;
            }

            GLuint fs = compileShader(GL_FRAGMENT_SHADER, fragSrc, "fragment", mName.c_str());
            if (!fs)
            {
                glDeleteShader(vs);
                return;
            }

            mId = glCreateProgram();
            glAttachShader(mId, vs);
            glAttachShader(mId, fs);
            glLinkProgram(mId);
            glDeleteShader(vs);
            glDeleteShader(fs);

            GLint ok = 0;
            glGetProgramiv(mId, GL_LINK_STATUS, &ok);
            if (!ok)
            {
                char log[1024];
                GLsizei len = 0;
                glGetProgramInfoLog(mId, sizeof(log), &len, log);
                LOG_E("ShaderProgram[%s] link error:\n%s", mName.c_str(), log);
                glDeleteProgram(mId);
                mId = 0;
                return;
            }

            LOG_I("ShaderProgram[%s] linked (id=%u).", mName.c_str(), mId);
        }

        ~ShaderProgram()
        {
            if (mId != 0)
            {
                glDeleteProgram(mId);
            }
        }

        ShaderProgram(const ShaderProgram &) = delete;
        ShaderProgram &operator=(const ShaderProgram &) = delete;

        ShaderProgram(ShaderProgram &&other) noexcept
            : mId(other.mId),
              mName(std::move(other.mName))
        {
            other.mId = 0;
        }

        ShaderProgram &operator=(ShaderProgram &&other) noexcept
        {
            if (this != &other)
            {
                if (mId != 0)
                {
                    glDeleteProgram(mId);
                }

                mId = other.mId;
                mName = std::move(other.mName);

                other.mId = 0;
            }
            return *this;
        }

        /// Returns true if the program compiled and linked successfully.
        bool IsValid() const { return mId != 0; }

        const char *GetName() const { return mName.c_str(); }

        GLuint GetId() const { return mId; }

        /// Activates this shader program (@c glUseProgram).
        void Use() const
        {
            glUseProgram(mId);
        }

        /// Deactivates the current shader program (@c glUseProgram(0)).
        void Unuse() const
        {
            glUseProgram(0);
        }

        /// Assigns the named std140 uniform block to @p bindingPoint. Call once
        /// after linking; pair with UniformBuffer::BindBase on the same point.
        void SetUniformBlockBinding(const char *blockName, GLuint bindingPoint) const
        {
            GLuint index = glGetUniformBlockIndex(mId, blockName);
            if (index == GL_INVALID_INDEX)
            {
                LOG_E("ShaderProgram[%s]: uniform block '%s' not found.",
                      mName.c_str(), blockName);
                return;
            }

            glUniformBlockBinding(mId, index, bindingPoint);
        }

        // -------------------------------------------------------------------
        // Uniform handles
        // -------------------------------------------------------------------

        /// Receives every Resolve: the program's and the uniform's name and
        /// whether the program has it. Tool-only (neon-scale-check uniforms):
        /// a name that resolves null on a desktop driver is a typo unless it is
        /// listed as removed, and only a hook at the one place names are
        /// resolved can see all of them.
        typedef void (*ResolveObserver)(const char *programName, const char *uniformName, bool found, void *user);

        static void SetResolveObserver(ResolveObserver observer, void *user)
        {
            observerSlot() = observer;
            observerUser() = user;
        }

        /// The handle for the uniform @p name of this linked program, looked up
        /// ONCE: the caller keeps it (a struct of handles per program, linked
        /// right after the program is built) and sets through it. A name the
        /// program does not have - a typo, or a uniform the compiler removed -
        /// gives a null handle that ignores writes; the only record is one
        /// LOG_D here, never a message per frame. @p T is the type the shader
        /// declares (int for samplers, bools and ints).
        template <typename T>
        Uniform<T> Resolve(const char *name)
        {
            return Uniform<T>(locate(name));
        }

        /// As @ref Resolve for an array uniform, by its base name. @p maxCount
        /// matters only with UNIFORM_ARRAY_DIRECT 0, which resolves "name[i]"
        /// for each element up to it.
        template <typename T>
        UniformArray<T> ResolveArray(const char *name, int maxCount = 0)
        {
            GLint location = locate(name);
            std::vector<GLint> elements;
#if !UNIFORM_ARRAY_DIRECT
            for (int i = 0; i < maxCount; ++i)
            {
                char elemName[128];
                snprintf(elemName, sizeof(elemName), "%s[%d]", name, i);
                elements.push_back(locate(elemName));
            }
#else
            (void)maxCount;
#endif
            return UniformArray<T>(location, std::move(elements));
        }

    private:
        /// Compile @p src as a @p type shader. Logs the GL info log on failure
        /// with @p stage ("vertex" / "fragment") and @p programName for context.
        /// @return The shader ID, or 0 on failure.
        static GLuint compileShader(GLenum type, const char *src, const char *stage, const char *programName)
        {
            GLuint shader = glCreateShader(type);
            glShaderSource(shader, 1, &src, nullptr);
            glCompileShader(shader);

            GLint ok = 0;
            glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
            if (!ok)
            {
                char log[1024];
                GLsizei len = 0;
                glGetShaderInfoLog(shader, sizeof(log), &len, log);
                LOG_E("ShaderProgram[%s] %s compile error:\n%s", programName, stage, log);
                glDeleteShader(shader);
                return 0;
            }
            return shader;
        }

        /// glGetUniformLocation for Resolve: -1 when the program is invalid or
        /// has no such uniform, with the observer told and one LOG_D.
        GLint locate(const char *name)
        {
            GLint location = mId != 0 ? glGetUniformLocation(mId, name) : -1;
            if (location < 0)
            {
                LOG_D("ShaderProgram[%s]: uniform '%s' not present (optimised out or absent).",
                      mName.c_str(), name);
            }
            if (observerSlot() != nullptr)
            {
                observerSlot()(mName.c_str(), name, location >= 0, observerUser());
            }
            return location;
        }

        static ResolveObserver &observerSlot()
        {
            static ResolveObserver observer = nullptr;
            return observer;
        }

        static void *&observerUser()
        {
            static void *user = nullptr;
            return user;
        }

    private:
        GLuint mId = 0;
        std::string mName;
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_SHADER_PROGRAM_H_
