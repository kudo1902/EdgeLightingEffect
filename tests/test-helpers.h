#ifndef _TEST_HELPERS_H_
#define _TEST_HELPERS_H_

// What several test files need to drive the effect without a GL context: GL entry
// points that do nothing, and a capture of the library's log lines.

#include "gl/gl-header.h"
#include "util/log-util.h"

#include <string>
#include <vector>

namespace TestHelpers
{
    /// Non-null stubs for every entry point EdgeLightingEffect::Initialize looks for
    /// (it refuses before any GL call when glad is not loaded, I115, and this binary
    /// never loads it) and for those Render touches with RestoreHostState off. The
    /// renderers added under it must touch no GL. Back to null on exit.
    class GladStubs
    {
    public:
        GladStubs()
        {
            glad_glGetString = [](GLenum) { return reinterpret_cast<const GLubyte *>("stub"); };
            glad_glGetStringi = [](GLenum, GLuint) { return reinterpret_cast<const GLubyte *>("stub"); };
            glad_glGetIntegerv = [](GLenum, GLint *value) { *value = 0; };
            glad_glGetError = []() -> GLenum { return GL_NO_ERROR; };
            glad_glGenVertexArrays = [](GLsizei, GLuint *) {};
            glad_glGenBuffers = [](GLsizei, GLuint *) {};
            glad_glGenTextures = [](GLsizei, GLuint *) {};
            glad_glGenFramebuffers = [](GLsizei, GLuint *) {};
            glad_glCreateProgram = []() -> GLuint { return 0; };
            glad_glBindFramebuffer = [](GLenum, GLuint) {};
            glad_glViewport = [](GLint, GLint, GLsizei, GLsizei) {};
            glad_glIsEnabled = [](GLenum) -> GLboolean { return GL_FALSE; };
        }
        ~GladStubs()
        {
            glad_glGetString = nullptr;
            glad_glGetStringi = nullptr;
            glad_glGetIntegerv = nullptr;
            glad_glGetError = nullptr;
            glad_glGenVertexArrays = nullptr;
            glad_glGenBuffers = nullptr;
            glad_glGenTextures = nullptr;
            glad_glGenFramebuffers = nullptr;
            glad_glCreateProgram = nullptr;
            glad_glBindFramebuffer = nullptr;
            glad_glViewport = nullptr;
            glad_glIsEnabled = nullptr;
        }
        GladStubs(const GladStubs &) = delete;
        GladStubs &operator=(const GladStubs &) = delete;
    };

    /// The library's log lines of one level, kept while this object lives.
    class LogCapture
    {
    public:
        explicit LogCapture(EdgeLighting::Util::Level level) : mLevel(level)
        {
            EdgeLighting::Util::SetLogSink(&sink, this);
        }
        ~LogCapture() { EdgeLighting::Util::SetLogSink(nullptr); }
        LogCapture(const LogCapture &) = delete;
        LogCapture &operator=(const LogCapture &) = delete;

        std::vector<std::string> messages;

    private:
        static void sink(EdgeLighting::Util::Level level, const char *, int, const char *, const char *message,
                         void *user)
        {
            LogCapture *self = static_cast<LogCapture *>(user);
            if (level == self->mLevel)
            {
                self->messages.push_back(message);
            }
        }

        EdgeLighting::Util::Level mLevel;
    };
}

#endif // _TEST_HELPERS_H_
