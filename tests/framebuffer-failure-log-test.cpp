// A framebuffer whose allocation keeps failing is asked for again every frame, so
// recovery needs no signal; its log says so once, not every frame.
#include "gl/framebuffer.h"
#include "test-helpers.h"

#include <gtest/gtest.h>

#include <algorithm>

using namespace EdgeLighting;

namespace
{
    GLenum gStatus = GL_FRAMEBUFFER_COMPLETE;
    int gAllocations = 0;

    /// Enough of GL for Framebuffer::Resize, complete or not as gStatus says.
    class FakeFramebufferGL
    {
    public:
        FakeFramebufferGL()
        {
            gStatus = GL_FRAMEBUFFER_COMPLETE;
            gAllocations = 0;
            glad_glGenTextures = [](GLsizei n, GLuint *ids) { std::fill(ids, ids + n, 5u); };
            glad_glGenFramebuffers = [](GLsizei, GLuint *ids) { ids[0] = 6; };
            glad_glBindTexture = [](GLenum, GLuint) {};
            glad_glTexImage2D = [](GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *)
            { ++gAllocations; };
            glad_glTexParameteri = [](GLenum, GLenum, GLint) {};
            glad_glPixelStorei = [](GLenum, GLint) {};
            glad_glFramebufferTexture2D = [](GLenum, GLenum, GLenum, GLuint, GLint) {};
            glad_glCheckFramebufferStatus = [](GLenum) { return gStatus; };
            glad_glDeleteFramebuffers = [](GLsizei, const GLuint *) {};
            glad_glDeleteTextures = [](GLsizei, const GLuint *) {};
        }
        ~FakeFramebufferGL()
        {
            glad_glGenTextures = nullptr;
            glad_glGenFramebuffers = nullptr;
            glad_glBindTexture = nullptr;
            glad_glTexImage2D = nullptr;
            glad_glTexParameteri = nullptr;
            glad_glPixelStorei = nullptr;
            glad_glFramebufferTexture2D = nullptr;
            glad_glCheckFramebufferStatus = nullptr;
            glad_glDeleteFramebuffers = nullptr;
            glad_glDeleteTextures = nullptr;
        }
        FakeFramebufferGL(const FakeFramebufferGL &) = delete;
        FakeFramebufferGL &operator=(const FakeFramebufferGL &) = delete;

    private:
        TestHelpers::GladStubs mBase; ///< glGetIntegerv and glBindFramebuffer.
    };

    bool ResizeTo(Framebuffer &buffer, int size, GLint format)
    {
        return buffer.Resize(size, size, format, GL_RGBA, format == GL_RGBA8 ? GL_UNSIGNED_BYTE : GL_HALF_FLOAT);
    }
} // namespace

TEST(FramebufferFailureLogTest, AFailureIsLoggedOncePerFormatAndStillRetried)
{
    FakeFramebufferGL gl;
    TestHelpers::LogCapture capture{Util::Level::ERROR};
    Framebuffer buffer{"Failing"};
    gStatus = GL_FRAMEBUFFER_UNSUPPORTED;
    for (int frame = 0; frame < 10; ++frame)
    {
        // A new size each frame too: a window being dragged is one failure.
        EXPECT_FALSE(ResizeTo(buffer, 64 + frame, GL_RGBA16F));
        EXPECT_FALSE(ResizeTo(buffer, 64 + frame, GL_RGBA8));
    }
    EXPECT_EQ(capture.messages.size(), 2u);
    EXPECT_EQ(gAllocations, 20);
}

TEST(FramebufferFailureLogTest, AFailureAfterASuccessIsLoggedAgain)
{
    FakeFramebufferGL gl;
    TestHelpers::LogCapture capture{Util::Level::ERROR};
    Framebuffer buffer{"Recovering"};
    gStatus = GL_FRAMEBUFFER_UNSUPPORTED;
    EXPECT_FALSE(ResizeTo(buffer, 64, GL_RGBA8));
    gStatus = GL_FRAMEBUFFER_COMPLETE;
    EXPECT_TRUE(ResizeTo(buffer, 64, GL_RGBA8));
    gStatus = GL_FRAMEBUFFER_UNSUPPORTED;
    EXPECT_FALSE(ResizeTo(buffer, 128, GL_RGBA8));
    EXPECT_EQ(capture.messages.size(), 2u);
}

TEST(FramebufferFailureLogTest, AFailureInANewContextIsLoggedAgain)
{
    FakeFramebufferGL gl;
    TestHelpers::LogCapture capture{Util::Level::ERROR};
    Framebuffer buffer{"NewContext"};
    gStatus = GL_FRAMEBUFFER_UNSUPPORTED;
    EXPECT_FALSE(ResizeTo(buffer, 64, GL_RGBA8));
    GLContext::Lost();
    EXPECT_FALSE(ResizeTo(buffer, 64, GL_RGBA8));
    EXPECT_EQ(capture.messages.size(), 2u);
}
