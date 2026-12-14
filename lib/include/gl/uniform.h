#ifndef _EDGE_LIGHTING_UNIFORM_H_
#define _EDGE_LIGHTING_UNIFORM_H_

#include "gl/gl-header.h"
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

/// Set to 0 to fall back to per-element indexed uniforms (e.g. "colors[0]",
/// "colors[1]", ...) instead of the direct GL array upload (glUniform* v with
/// count > 1). Some restricted GL implementations or wrappers require this.
#ifndef UNIFORM_ARRAY_DIRECT
#define UNIFORM_ARRAY_DIRECT 1
#endif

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

    /// A handle to a uniform ARRAY (the base name, location of element 0), for
    /// the array forms of glUniform*v. Cached by byte compare, so one upload
    /// replaces N per-element calls and an unchanged array uploads nothing.
    ///
    /// Contract, as for the string API's array setters: count 0 is a legal
    /// no-op; a shorter upload leaves the tail elements in GL unchanged while
    /// the cache tracks only the prefix, so a shader gates on a companion
    /// count; do not mix this with a scalar handle on the same name.
    /// With UNIFORM_ARRAY_DIRECT 0 each element is its own handle, resolved at
    /// Resolve time up to its @c maxCount.
    template <typename T>
    class UniformArray
    {
    public:
        UniformArray() = default;
        UniformArray(GLint location, std::vector<GLint> elementLocations)
            : mLocation(location), mElements(std::move(elementLocations)) {}

        bool IsNull() const { return mLocation < 0; }

        void Set(const T *values, int count)
        {
            if (count <= 0 || mLocation < 0 || values == nullptr)
            {
                return;
            }
            const size_t bytes = sizeof(T) * static_cast<size_t>(count);
            if (!isChanged(values, bytes))
            {
                return;
            }
#if UNIFORM_ARRAY_DIRECT
            upload(values, count);
#else
            for (int i = 0; i < count && i < static_cast<int>(mElements.size()); ++i)
            {
                if (mElements[static_cast<size_t>(i)] >= 0)
                {
                    UniformUpload::Set(mElements[static_cast<size_t>(i)], values[i]);
                }
            }
#endif
        }

    private:
        bool isChanged(const void *data, size_t bytes)
        {
            if (mCache.size() == bytes && std::memcmp(mCache.data(), data, bytes) == 0)
            {
                return false;
            }
            mCache.assign(static_cast<const uint8_t *>(data), static_cast<const uint8_t *>(data) + bytes);
            return true;
        }

        void upload(const float *values, int count) { glUniform1fv(mLocation, count, values); }
        void upload(const glm::vec2 *values, int count) { glUniform2fv(mLocation, count, glm::value_ptr(*values)); }
        void upload(const glm::vec3 *values, int count) { glUniform3fv(mLocation, count, glm::value_ptr(*values)); }
        void upload(const glm::vec4 *values, int count) { glUniform4fv(mLocation, count, glm::value_ptr(*values)); }

        GLint mLocation = -1;
        std::vector<GLint> mElements;
        std::vector<uint8_t> mCache;
    };
}

#endif // _EDGE_LIGHTING_UNIFORM_H_
