// BaseLUT against a fake GL: a LUT uploaded every frame must not write into the
// texture the frame before it still samples, which makes the driver wait for the GPU.
#include "renderer/lut/base-lut.h"

#include <gtest/gtest.h>

#include <set>
#include <vector>

using namespace EdgeLighting;

namespace
{
    GLuint gNextName = 1;
    GLuint gBound = 0;
    int gAllocations = 0;
    std::vector<GLuint> gWritten; ///< The texture each upload wrote, in order.

    class FakeTextureGL
    {
    public:
        FakeTextureGL()
        {
            gNextName = 1;
            gBound = 0;
            gAllocations = 0;
            gWritten.clear();
            glad_glGetIntegerv = [](GLenum name, GLint *out)
            { *out = name == GL_TEXTURE_BINDING_2D ? static_cast<GLint>(gBound) : 0; };
            glad_glPixelStorei = [](GLenum, GLint) {};
            glad_glBindBuffer = [](GLenum, GLuint) {};
            glad_glActiveTexture = [](GLenum) {};
            glad_glBindTexture = [](GLenum, GLuint id) { gBound = id; };
            glad_glGenTextures = [](GLsizei, GLuint *ids) { ids[0] = gNextName++; };
            glad_glDeleteTextures = [](GLsizei, const GLuint *) {};
            glad_glTexParameteri = [](GLenum, GLenum, GLint) {};
            glad_glTexImage2D = [](GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *)
            {
                ++gAllocations;
                gWritten.push_back(gBound);
            };
            glad_glTexSubImage2D = [](GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *)
            { gWritten.push_back(gBound); };
        }
        ~FakeTextureGL()
        {
            glad_glGetIntegerv = nullptr;
            glad_glPixelStorei = nullptr;
            glad_glBindBuffer = nullptr;
            glad_glActiveTexture = nullptr;
            glad_glBindTexture = nullptr;
            glad_glGenTextures = nullptr;
            glad_glDeleteTextures = nullptr;
            glad_glTexParameteri = nullptr;
            glad_glTexImage2D = nullptr;
            glad_glTexSubImage2D = nullptr;
        }
        FakeTextureGL(const FakeTextureGL &) = delete;
        FakeTextureGL &operator=(const FakeTextureGL &) = delete;
    };

    class TestLUT : public BaseLUT
    {
    public:
        void Write(int width) { Upload(mTexels.data(), width, 1, GL_REPEAT); }

    private:
        std::vector<unsigned char> mTexels = std::vector<unsigned char>(64 * 4, 255);
    };
}

TEST(BaseLUTUploadTest, ConsecutiveUploadsWriteDifferentTextures)
{
    FakeTextureGL gl;
    TestLUT lut;
    for (int i = 0; i < 9; ++i)
    {
        lut.Write(16);
        EXPECT_EQ(lut.GetId(), gWritten.back()) << "the texture sampled is the last one written";
    }
    for (size_t i = 2; i < gWritten.size(); ++i)
    {
        EXPECT_EQ(std::set<GLuint>(gWritten.begin() + i - 2, gWritten.begin() + i + 1).size(), 3u);
    }
}

TEST(BaseLUTUploadTest, ALutWrittenOnceOwnsOneTexture)
{
    FakeTextureGL gl;
    TestLUT lut;
    lut.Write(16);
    EXPECT_EQ(gNextName, 2u);
}

TEST(BaseLUTUploadTest, StorageIsAllocatedOncePerTextureUntilTheSizeChanges)
{
    FakeTextureGL gl;
    TestLUT lut;
    for (int i = 0; i < 9; ++i)
    {
        lut.Write(16);
    }
    EXPECT_EQ(gAllocations, 3);
    for (int i = 0; i < 9; ++i)
    {
        lut.Write(32);
    }
    EXPECT_EQ(gAllocations, 6);
}

TEST(BaseLUTUploadTest, AContextLossAllocatesAgain)
{
    FakeTextureGL gl;
    TestLUT lut;
    lut.Write(16);
    GLContext::Lost();
    EXPECT_FALSE(lut.IsValid());
    lut.Write(16);
    EXPECT_TRUE(lut.IsValid());
    EXPECT_EQ(gAllocations, 2);
}
