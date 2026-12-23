#ifndef _EDGE_LIGHTING_UNIFORM_H_
#define _EDGE_LIGHTING_UNIFORM_H_

#include "gl/gl-header.h"
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <cstddef>

namespace EdgeLighting
{
    /// The last value uploaded to one uniform location, and the one question
    /// the upload path asks of it: does this value differ? Split out of
    /// @ref Uniform so the skip rule needs no GL context to test.
    ///
    /// Equality is @c operator==, so a NaN never matches and is uploaded every
    /// time - the behaviour the string API's per-location caches had.
    template <typename T>
    class UniformValueCache
    {
    public:
        /// True when @p value must be uploaded (none yet, or it differs);
        /// records it as the last one uploaded.
        bool Update(const T &value)
        {
            if (mHasValue && mValue == value)
            {
                return false;
            }
            mValue = value;
            mHasValue = true;
            return true;
        }

    private:
        T mValue{};
        bool mHasValue = false;
    };

    namespace UniformUpload
    {
        inline void Set(GLint location, int value) { glUniform1i(location, value); }
        inline void Set(GLint location, float value) { glUniform1f(location, value); }
        inline void Set(GLint location, const glm::vec2 &value) { glUniform2f(location, value.x, value.y); }
        inline void Set(GLint location, const glm::vec3 &value) { glUniform3f(location, value.x, value.y, value.z); }
        inline void Set(GLint location, const glm::vec4 &value) { glUniform4f(location, value.r, value.g, value.b, value.a); }
        inline void Set(GLint location, const glm::mat4 &value)
        {
            glUniformMatrix4fv(location, 1, GL_FALSE, glm::value_ptr(value));
        }
    }

    /// The GL type a handle of C++ type T must be bound to. An int handle also
    /// serves samplers and bools, so the tool that compares a program's active
    /// uniforms to its handles accepts those for GL_INT.
    template <typename T>
    struct UniformGlType;
    template <>
    struct UniformGlType<int> { static constexpr GLenum VALUE = GL_INT; };
    template <>
    struct UniformGlType<float> { static constexpr GLenum VALUE = GL_FLOAT; };
    template <>
    struct UniformGlType<glm::vec2> { static constexpr GLenum VALUE = GL_FLOAT_VEC2; };
    template <>
    struct UniformGlType<glm::vec3> { static constexpr GLenum VALUE = GL_FLOAT_VEC3; };
    template <>
    struct UniformGlType<glm::vec4> { static constexpr GLenum VALUE = GL_FLOAT_VEC4; };
    template <>
    struct UniformGlType<glm::mat4> { static constexpr GLenum VALUE = GL_FLOAT_MAT4; };

    /// A typed handle to one uniform of one linked program: its location and
    /// the last value uploaded to it. Resolved ONCE after link by
    /// @ref ShaderProgram::Resolve, so a set costs no name lookup.
    ///
    /// A default-constructed handle, or one whose name the program does not
    /// have (a typo, or a uniform the compiler removed as dead code), is NULL:
    /// every write is ignored and nothing is ever logged per frame. The one
    /// diagnostic is Resolve's, once, at link.
    ///
    /// The handle belongs to the program it was resolved on: a program that is
    /// rebuilt needs its handles resolved again, which also resets the cache.
    /// Caller contract, as for glUniform*: the program is in use.
    template <typename T>
    class Uniform
    {
    public:
        Uniform() = default;
        explicit Uniform(GLint location) : mLocation(location) {}

        bool IsNull() const { return mLocation < 0; }
        GLint GetLocation() const { return mLocation; }

        void Set(const T &value)
        {
            if (mLocation < 0 || !mCache.Update(value))
            {
                return;
            }
            UniformUpload::Set(mLocation, value);
        }

        /// A value of any other type is a compile error rather than a silent
        /// conversion: the handle's type is the type the shader declares, and
        /// an int sent to a float uniform is a GL error.
        template <typename U>
        void Set(const U &) = delete;

    private:
        GLint mLocation = -1;
        UniformValueCache<T> mCache;
    };
}

#endif // _EDGE_LIGHTING_UNIFORM_H_
