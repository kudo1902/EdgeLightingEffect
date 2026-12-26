// I115: nothing the host can build before it loads glad calls GL. This binary
// never calls gladLoadGLLoader, so every glad pointer is null; a GL call here
// would be a jump through null. The counting-stub tests prove the same thing
// without that risk: they install a counting function and require 0 calls.

#include "core/edge-lighting.h"
#include "gl/gl-header.h"
#include "gl/texture-2d.h"
#include "gl/uniform-buffer.h"
#include "gl/vertex-array.h"
#include "renderer/renderer-id.h"
#include "util/log-util.h"

#include <gtest/gtest.h>

#include <string>

using namespace EdgeLighting;

namespace
{
    int gGenVertexArrays = 0;
    int gGenBuffers = 0;
    int gGenTextures = 0;
    int gDeletes = 0;

    void CountGenVertexArrays(GLsizei n, GLuint *ids)
    {
        ++gGenVertexArrays;
        for (GLsizei i = 0; i < n; ++i)
        {
            ids[i] = 11;
        }
    }
    void CountGenBuffers(GLsizei n, GLuint *ids)
    {
        ++gGenBuffers;
        for (GLsizei i = 0; i < n; ++i)
        {
            ids[i] = 12;
        }
    }
    void CountGenTextures(GLsizei n, GLuint *ids)
    {
        ++gGenTextures;
        for (GLsizei i = 0; i < n; ++i)
        {
            ids[i] = 13;
        }
    }
    void CountDelete(GLsizei, const GLuint *)
    {
        ++gDeletes;
    }
    void NoBindVertexArray(GLuint) {}
    void NoBindBuffer(GLenum, GLuint) {}
    void NoBufferData(GLenum, GLsizeiptr, const void *, GLenum) {}
    void NoBindBufferBase(GLenum, GLuint, GLuint) {}
    void NoEnableAttrib(GLuint) {}
    void NoAttribPointer(GLuint, GLint, GLenum, GLboolean, GLsizei, const void *) {}

    /// Installs counting stubs for the generators and deleters, restores the
    /// pointers (null) on exit.
    class StubScope
    {
    public:
        StubScope()
        {
            gGenVertexArrays = gGenBuffers = gGenTextures = gDeletes = 0;
            glad_glGenVertexArrays = &CountGenVertexArrays;
            glad_glGenBuffers = &CountGenBuffers;
            glad_glGenTextures = &CountGenTextures;
            glad_glDeleteBuffers = &CountDelete;
            glad_glDeleteVertexArrays = &CountDelete;
            glad_glDeleteTextures = &CountDelete;
            glad_glBindVertexArray = &NoBindVertexArray;
            glad_glBindBuffer = &NoBindBuffer;
            glad_glBufferData = &NoBufferData;
            glad_glBindBufferBase = &NoBindBufferBase;
            glad_glEnableVertexAttribArray = &NoEnableAttrib;
            glad_glVertexAttribPointer = &NoAttribPointer;
        }
        ~StubScope()
        {
            glad_glGenVertexArrays = nullptr;
            glad_glGenBuffers = nullptr;
            glad_glGenTextures = nullptr;
            glad_glDeleteBuffers = nullptr;
            glad_glDeleteVertexArrays = nullptr;
            glad_glDeleteTextures = nullptr;
            glad_glBindVertexArray = nullptr;
            glad_glBindBuffer = nullptr;
            glad_glBufferData = nullptr;
            glad_glBindBufferBase = nullptr;
            glad_glEnableVertexAttribArray = nullptr;
            glad_glVertexAttribPointer = nullptr;
        }
    };
} // namespace

TEST(GlFreeConstructionTest, WrappersGenerateNothingUntilUsedAndDeleteNothingUnused)
{
    StubScope stubs;
    {
        VertexArray vao("probe");
        UniformBuffer ubo("probe");
        Texture2D tex;
        EXPECT_EQ(gGenVertexArrays, 0);
        EXPECT_EQ(gGenBuffers, 0);
        EXPECT_EQ(gGenTextures, 0);
    }
    EXPECT_EQ(gDeletes, 0) << "a never-generated name deletes nothing";
}

TEST(GlFreeConstructionTest, MovedUnusedWrappersStayGlFree)
{
    StubScope stubs;
    {
        VertexArray a("a");
        VertexArray b(std::move(a));
        UniformBuffer c("c");
        UniformBuffer d(std::move(c));
        Texture2D e;
        Texture2D f(std::move(e));
    }
    EXPECT_EQ(gGenVertexArrays + gGenBuffers + gGenTextures + gDeletes, 0);
}

TEST(GlFreeConstructionTest, FirstUseGeneratesOnceAndDestructionDeletesIt)
{
    StubScope stubs;
    {
        VertexArray vao("probe");
        vao.BindBuffer();
        vao.BindBuffer();
        EXPECT_EQ(gGenVertexArrays, 1);
        EXPECT_EQ(gGenBuffers, 1);
    }
    EXPECT_EQ(gDeletes, 2) << "the VBO and the VAO";
}

// Registration hands each renderer its config before Initialize; none may
// touch a GL buffer then. Counting stubs, so a regression fails by count.
TEST(GlFreeConstructionTest, AddingEveryBuiltInRendererGeneratesNoGlObject)
{
    StubScope stubs;
    {
        EdgeLightingEffect effect;
        for (RendererId id : EdgeLightingEffect::GetDefaultLayerOrder())
        {
            EXPECT_TRUE(effect.AddRenderer(id));
        }
        EXPECT_EQ(gGenVertexArrays, 0);
        EXPECT_EQ(gGenBuffers, 0);
        EXPECT_EQ(gGenTextures, 0);
    }
    EXPECT_EQ(gDeletes, 0);
}

// The order a host with its GL on another thread uses: the layers, its real
// config and a tick, all before Initialize. A default config would prove
// nothing - the rebuilds run only for a shape that moved.
TEST(GlFreeConstructionTest, SettingAConfigAndUpdatingBeforeInitializeGeneratesNoGlObject)
{
    StubScope stubs;
    {
        EdgeLightingEffect effect;
        for (RendererId id : EdgeLightingEffect::GetDefaultLayerOrder())
        {
            EXPECT_TRUE(effect.AddRenderer(id));
        }
        Config config;
        config.shapes[0].geometry.position = {5.0f, 5.0f};
        config.shapes[0].geometry.width = 777.0f;
        config.neon.enable = true;
        config.droplets.enable = true;
        config.droplets.bandWidth = 33.0f;
        config.lensFlare.enable = true;
        config.spotlight.enable = true;
        config.spotlight.lamps.resize(2);
        config.debug.enable = true;
        config.debug.showGradientLUT = true;
        effect.SetConfig(config);
        effect.Update(0.016f);
        effect.Update(0.016f);
        EXPECT_EQ(gGenVertexArrays, 0);
        EXPECT_EQ(gGenBuffers, 0);
        EXPECT_EQ(gGenTextures, 0);
    }
    EXPECT_EQ(gDeletes, 0);
}

TEST(GlFreeConstructionTest, EffectBuildsEveryBuiltInRendererAndInitializeRefusesWithoutGlad)
{
    if (glad_glGetString != nullptr)
    {
        GTEST_SKIP() << "glad is loaded in this process; the null-pointer path cannot be reached";
    }
    EdgeLightingEffect effect;
    const std::vector<RendererId> order = EdgeLightingEffect::GetDefaultLayerOrder();
    ASSERT_FALSE(order.empty());
    for (RendererId id : order)
    {
        EXPECT_TRUE(effect.AddRenderer(id)) << "id 0x" << std::hex << static_cast<unsigned>(id);
    }
    EXPECT_EQ(effect.GetLayerOrder().size(), order.size());

    EXPECT_FALSE(effect.Initialize());
    EXPECT_NE(std::string(Util::GetLastError()).find("glad"), std::string::npos)
        << "last error: " << Util::GetLastError();
    EXPECT_EQ(effect.GetFailedLayers().size(), order.size());
}
