// PixelStoreScope against a fake GL: what an upload or a readback sees while the
// scope lives, and that the host's values come back. The `host` gate draws whole
// frames under the same leftovers.
#include "gl/framebuffer.h"
#include "gl/pixel-store-scope.h"
#include "gl/texture-2d.h"

#include <gtest/gtest.h>

#include <map>

using namespace EdgeLighting;

namespace
{
    /// GL's integer state by name, and the samplers bound.
    std::map<GLenum, GLint> gState;
    std::map<GLuint, GLuint> gSamplers;
    int gWrites = 0;

    class FakeTransferGL
    {
    public:
        FakeTransferGL()
        {
            gState = {{GL_UNPACK_ALIGNMENT, 4}, {GL_PACK_ALIGNMENT, 4}};
            gSamplers.clear();
            gWrites = 0;
            glad_glGetIntegerv = [](GLenum name, GLint *out) { *out = gState[name]; };
            glad_glPixelStorei = [](GLenum name, GLint value)
            {
                ++gWrites;
                gState[name] = value;
            };
            glad_glBindBuffer = [](GLenum target, GLuint id)
            {
                ++gWrites;
                gState[target == GL_PIXEL_UNPACK_BUFFER ? GL_PIXEL_UNPACK_BUFFER_BINDING
                                                        : GL_PIXEL_PACK_BUFFER_BINDING] = static_cast<GLint>(id);
            };
            glad_glBindSampler = [](GLuint unit, GLuint sampler) { gSamplers[unit] = sampler; };
            glad_glActiveTexture = [](GLenum) {};
            glad_glBindTexture = [](GLenum, GLuint) {};
            glad_glGenTextures = [](GLsizei, GLuint *ids) { ids[0] = 7; };
            glad_glDeleteTextures = [](GLsizei, const GLuint *) {};
            glad_glTexImage2D = [](GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *) {};
        }
        ~FakeTransferGL()
        {
            glad_glGetIntegerv = nullptr;
            glad_glPixelStorei = nullptr;
            glad_glBindBuffer = nullptr;
            glad_glBindSampler = nullptr;
            glad_glActiveTexture = nullptr;
            glad_glBindTexture = nullptr;
            glad_glGenTextures = nullptr;
            glad_glDeleteTextures = nullptr;
            glad_glTexImage2D = nullptr;
        }
        FakeTransferGL(const FakeTransferGL &) = delete;
        FakeTransferGL &operator=(const FakeTransferGL &) = delete;
    };
} // namespace

TEST(PixelStoreScopeTest, AnUploadSeesTightClientMemoryAndTheHostGetsItsStateBack)
{
    FakeTransferGL gl;
    gState[GL_UNPACK_ALIGNMENT] = 8;
    gState[GL_UNPACK_ROW_LENGTH] = 1024;
    gState[GL_UNPACK_SKIP_ROWS] = 3;
    gState[GL_UNPACK_SKIP_PIXELS] = 5;
    gState[GL_PIXEL_UNPACK_BUFFER_BINDING] = 21;
    gState[GL_PACK_ROW_LENGTH] = 77;
    const std::map<GLenum, GLint> host = gState;
    {
        const PixelStoreScope scope(PixelStoreScope::Direction::UNPACK);
        EXPECT_EQ(gState[GL_UNPACK_ALIGNMENT], 1);
        EXPECT_EQ(gState[GL_UNPACK_ROW_LENGTH], 0);
        EXPECT_EQ(gState[GL_UNPACK_SKIP_ROWS], 0);
        EXPECT_EQ(gState[GL_UNPACK_SKIP_PIXELS], 0);
        EXPECT_EQ(gState[GL_PIXEL_UNPACK_BUFFER_BINDING], 0);
        EXPECT_EQ(gState[GL_PACK_ROW_LENGTH], 77); // the other direction is left alone
    }
    EXPECT_EQ(gState, host);
}

TEST(PixelStoreScopeTest, AReadbackSeesTightClientMemoryAndTheHostGetsItsStateBack)
{
    FakeTransferGL gl;
    gState[GL_PACK_ROW_LENGTH] = 2048;
    gState[GL_PACK_SKIP_ROWS] = 3;
    gState[GL_PACK_SKIP_PIXELS] = 5;
    gState[GL_PIXEL_PACK_BUFFER_BINDING] = 22;
    std::map<GLenum, GLint> host = gState;
    {
        const PixelStoreScope scope(PixelStoreScope::Direction::PACK);
        EXPECT_EQ(gState[GL_PACK_ALIGNMENT], 1);
        EXPECT_EQ(gState[GL_PACK_ROW_LENGTH], 0);
        EXPECT_EQ(gState[GL_PACK_SKIP_ROWS], 0);
        EXPECT_EQ(gState[GL_PACK_SKIP_PIXELS], 0);
        EXPECT_EQ(gState[GL_PIXEL_PACK_BUFFER_BINDING], 0);
    }
    EXPECT_EQ(gState, host);
}

TEST(PixelStoreScopeTest, OnlyValuesThatDifferAreWritten)
{
    FakeTransferGL gl;
    gState[GL_UNPACK_ALIGNMENT] = 1;
    {
        const PixelStoreScope scope(PixelStoreScope::Direction::UNPACK);
    }
    EXPECT_EQ(gWrites, 0);
}

TEST(SamplerLeftoverTest, BindingForSamplingUnbindsTheUnitsSampler)
{
    FakeTransferGL gl;
    gSamplers = {{0, 9}, {3, 9}, {5, 9}};
    Texture2D texture;
    texture.Bind(3);
    EXPECT_EQ(gSamplers[3], 0u);
    const Framebuffer framebuffer{"Test"};
    framebuffer.BindTexture(5);
    EXPECT_EQ(gSamplers[5], 0u);
    // An upload samples nothing, so it leaves unit 0's sampler to the host.
    const unsigned char pixel[4] = {};
    texture.SetData(pixel, 1, 1);
    EXPECT_EQ(gSamplers[0], 9u);
}
