// I120 and I121: the effect heals a stale context in the three-argument Render,
// refuses structural calls made from inside a renderer's callback, and a
// renderer belongs to one effect at a time.
//
// CPU only. The effect's Render needs a handful of GL entry points; they are
// stubbed with functions that do nothing (this binary never has a context).
// A refused call is asserted by its return value and by the state it leaves
// unchanged - never by exercising what the unfixed code would do (a vector
// reallocated mid-loop is undefined behaviour).

#include "core/edge-lighting.h"
#include "core/gl-context.h"
#include "gl/gl-header.h"
#include "renderer/base-renderer.h"
#include "renderer/renderer-registry.h"
#include "util/log-util.h"

#include <gtest/gtest.h>

#include <functional>
#include <memory>
#include <vector>

using namespace EdgeLighting;

namespace
{
    const GLubyte *StubGetString(GLenum) { return reinterpret_cast<const GLubyte *>("stub"); }
    const GLubyte *StubGetStringi(GLenum, GLuint) { return reinterpret_cast<const GLubyte *>("stub"); }
    void StubGetIntegerv(GLenum, GLint *value) { *value = 0; }
    GLenum StubGetError() { return GL_NO_ERROR; }
    void StubGen(GLsizei, GLuint *) {}
    GLuint StubCreateProgram() { return 0; }
    void StubBindFramebuffer(GLenum, GLuint) {}
    void StubViewport(GLint, GLint, GLsizei, GLsizei) {}
    GLboolean StubIsEnabled(GLenum) { return GL_FALSE; }

    /// Non-null stubs for every entry point Initialize and Render touch with
    /// RestoreHostState off. Restored (null) on exit.
    class GladStubs
    {
    public:
        GladStubs()
        {
            glad_glGetString = &StubGetString;
            glad_glGetStringi = &StubGetStringi;
            glad_glGetIntegerv = &StubGetIntegerv;
            glad_glGetError = &StubGetError;
            glad_glGenVertexArrays = &StubGen;
            glad_glGenBuffers = &StubGen;
            glad_glGenTextures = &StubGen;
            glad_glGenFramebuffers = &StubGen;
            glad_glCreateProgram = &StubCreateProgram;
            glad_glBindFramebuffer = &StubBindFramebuffer;
            glad_glViewport = &StubViewport;
            glad_glIsEnabled = &StubIsEnabled;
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
    };

    typedef struct Capture
    {
        std::vector<std::string> errors;
    } Capture;

    void CaptureSink(Util::Level level, const char *, int, const char *, const char *message, void *user)
    {
        if (level == Util::Level::ERROR)
        {
            static_cast<Capture *>(user)->errors.push_back(message);
        }
    }

    /// A renderer that counts what the effect tells it and runs a hook inside
    /// each callback, so a test can call back into the effect from there.
    class ProbeRenderer : public BaseRenderer
    {
    public:
        explicit ProbeRenderer(RendererId id, bool initOk = true) : mId(id), mInitOk(initOk) {}

        bool Initialize() override
        {
            ++initialized;
            return mInitOk;
        }
        void Update(const FrameContext &) override { run(onUpdate); }
        void RenderOffscreen(const FrameContext &) override { run(onRenderOffscreen); }
        void Render(const FrameContext &) override { run(onRender); }
        void OnConfigChanged(const Config &) override { run(onConfigChanged); }
        void OnContextLost() override { ++lost; }
        bool OnContextRestored() override
        {
            ++restored;
            return true;
        }
        RendererId GetRendererId() const override { return mId; }

        /// What the effect handed this renderer: null when no effect holds it.
        bool HasRegistry() const { return GetSharedBufferRegistry() != nullptr; }
        const void *RegistryAddress() const { return GetSharedBufferRegistry().get(); }

        std::function<void()> onUpdate, onRenderOffscreen, onRender, onConfigChanged;
        int initialized = 0, lost = 0, restored = 0;

    private:
        /// Runs a hook once: a hook that itself triggers the callback again
        /// (the unfixed code) must not recurse.
        void run(std::function<void()> &hook)
        {
            if (!hook)
            {
                return;
            }
            std::function<void()> once;
            std::swap(once, hook);
            once();
        }

        RendererId mId;
        bool mInitOk;
    };

    RendererId NewId(const char *name)
    {
        // Ids are process-wide and never forgotten: a second test using the name reuses it.
        RendererRegistry &registry = RendererRegistry::Instance();
        const RendererId found = registry.Find(name);
        return found != RendererId::NONE ? found : registry.AllocateId(name);
    }

    /// Everything a refused call must leave alone, read back.
    struct Observed
    {
        bool addedByPointer = true;
        bool addedById = true;
        bool orderByIds = true;
        bool orderByPointers = true;
        bool restoreSwitchChanged = false;
    };

    /// Calls every structural entry point of @p effect with arguments that
    /// would succeed outside a callback (the SetLayerOrder arguments are the
    /// CURRENT order, so even an unfixed effect only reassigns equal elements)
    /// and records which were accepted.
    Observed TryStructuralCalls(EdgeLightingEffect &effect, const std::shared_ptr<ProbeRenderer> &extra)
    {
        Observed seen;
        seen.addedByPointer = effect.AddRenderer(extra);
        seen.orderByIds = effect.SetLayerOrder(effect.GetLayerOrder());
        seen.orderByPointers = effect.SetRendererOrder(effect.GetRenderers());
        const bool before = effect.GetRestoreHostState();
        effect.SetRestoreHostState(!before);
        seen.restoreSwitchChanged = effect.GetRestoreHostState() != before;
        effect.SetRestoreHostState(before); // put it back if it did change
        return seen;
    }

    void ExpectAllRefused(const Observed &seen)
    {
        EXPECT_FALSE(seen.addedByPointer);
        EXPECT_FALSE(seen.orderByIds);
        EXPECT_FALSE(seen.orderByPointers);
        EXPECT_FALSE(seen.restoreSwitchChanged);
    }

    /// Three renderers so the vector (capacity 4 after three push_backs) has
    /// room for a fourth: an unfixed AddRenderer would not reallocate under
    /// the loop in these tests.
    struct Rig
    {
        GladStubs stubs;
        EdgeLightingEffect effect;
        std::shared_ptr<ProbeRenderer> a, b, c, extra;
        Capture capture;

        explicit Rig(bool initialize = false)
        {
            a = std::make_shared<ProbeRenderer>(NewId("reentry-a"));
            b = std::make_shared<ProbeRenderer>(NewId("reentry-b"));
            c = std::make_shared<ProbeRenderer>(NewId("reentry-c"));
            extra = std::make_shared<ProbeRenderer>(NewId("reentry-extra"));
            effect.SetRestoreHostState(false); // Render then needs no state queries
            effect.AddRenderer(a);
            effect.AddRenderer(b);
            effect.AddRenderer(c);
            if (initialize)
            {
                EXPECT_TRUE(effect.Initialize());
            }
            Util::SetLogSink(&CaptureSink, &capture);
        }
        ~Rig() { Util::SetLogSink(nullptr); }
    };
} // namespace

// ---- I120 ----------------------------------------------------------------

TEST(EffectHealTest, ThreeArgumentRenderHealsAContextTheEffectWasNotToldAbout)
{
    Rig rig(true);
    GLContext::Lost(); // another effect was told; this one was not
    rig.effect.Render(0, glm::ivec2(0), glm::ivec2(64, 64));
    EXPECT_EQ(rig.a->lost, 1);
    EXPECT_EQ(rig.a->restored, 1);
}

TEST(EffectHealTest, TwoArgumentRenderHealsOnce)
{
    Rig rig(true);
    GLContext::Lost();
    rig.effect.Render(64, 64);
    EXPECT_EQ(rig.a->lost, 1);
    EXPECT_EQ(rig.a->restored, 1);
    rig.effect.Render(64, 64); // generation seen: nothing more
    EXPECT_EQ(rig.a->lost, 1);
}

// ---- I121: callbacks ------------------------------------------------------

TEST(EffectReentryTest, StructuralCallsFromUpdateAreRefusedAndTheFrameCompletes)
{
    Rig rig;
    Observed seen;
    rig.a->onUpdate = [&] { seen = TryStructuralCalls(rig.effect, rig.extra); };
    rig.effect.Update(0.016f);
    ExpectAllRefused(seen);
    EXPECT_EQ(rig.effect.GetRenderers().size(), 3u);
    EXPECT_FALSE(rig.extra->HasRegistry());
    EXPECT_FALSE(rig.capture.errors.empty());
    // The flag is released with the frame: the same calls work outside it.
    EXPECT_TRUE(rig.effect.SetLayerOrder(rig.effect.GetLayerOrder()));
    EXPECT_TRUE(rig.effect.AddRenderer(rig.extra));
}

TEST(EffectReentryTest, StructuralCallsFromBothRenderPhasesAreRefused)
{
    Rig rig;
    Observed offscreen, composite;
    rig.b->onRenderOffscreen = [&] { offscreen = TryStructuralCalls(rig.effect, rig.extra); };
    rig.c->onRender = [&] { composite = TryStructuralCalls(rig.effect, rig.extra); };
    rig.effect.Render(0, glm::ivec2(0), glm::ivec2(64, 64));
    ExpectAllRefused(offscreen);
    ExpectAllRefused(composite);
    EXPECT_EQ(rig.effect.GetRenderers().size(), 3u);
}

TEST(EffectReentryTest, SetConfigFromOnConfigChangedIsRefused)
{
    Rig rig;
    Config inner;
    inner.droplets.enable = !inner.droplets.enable;
    Config outer;
    outer.lensFlare.enable = !outer.lensFlare.enable;
    rig.b->onConfigChanged = [&] { rig.effect.SetConfig(inner); };
    rig.effect.SetConfig(outer);
    // The outer call won; the nested one changed nothing.
    EXPECT_EQ(rig.effect.GetConfig().lensFlare.enable, outer.lensFlare.enable);
    EXPECT_EQ(rig.effect.GetConfig().droplets.enable, Config().droplets.enable);
    EXPECT_EQ(rig.effect.GetActiveConfig().droplets.enable, Config().droplets.enable);
}

TEST(EffectReentryTest, SetConfigFromUpdateAndRenderIsRefused)
{
    Rig rig;
    Config inner;
    inner.droplets.enable = !inner.droplets.enable;
    rig.a->onUpdate = [&] { rig.effect.SetConfig(inner); };
    rig.effect.Update(0.016f);
    EXPECT_EQ(rig.effect.GetConfig().droplets.enable, Config().droplets.enable);
    rig.a->onRender = [&] { rig.effect.SetConfig(inner); };
    rig.effect.Render(0, glm::ivec2(0), glm::ivec2(64, 64));
    EXPECT_EQ(rig.effect.GetConfig().droplets.enable, Config().droplets.enable);
}

TEST(EffectReentryTest, ContextCallsFromACallbackAreRefused)
{
    Rig rig(true);
    rig.a->onUpdate = [&] { rig.effect.OnContextLost(); };
    rig.effect.Update(0.016f);
    EXPECT_EQ(rig.a->lost, 0); // not told: the call was refused
    EXPECT_FALSE(rig.capture.errors.empty());
}

TEST(EffectReentryTest, AddRendererFromAnAddedRenderersInitializeIsRefused)
{
    Rig rig(true);
    // Initialised late, inside AddRenderer: a renderer there is called back
    // from the effect and may not add another.
    auto late = std::make_shared<ProbeRenderer>(NewId("reentry-late"));
    bool nested = true;
    auto other = std::make_shared<ProbeRenderer>(NewId("reentry-other"));
    late->onConfigChanged = [&] { nested = rig.effect.AddRenderer(other); };
    EXPECT_TRUE(rig.effect.AddRenderer(late));
    EXPECT_FALSE(nested);
    EXPECT_EQ(rig.effect.GetRenderers().size(), 4u);
}

// ---- I121: one renderer, one effect ----------------------------------------

TEST(EffectOwnershipTest, ARendererOfOneEffectIsRefusedByAnother)
{
    auto shared = std::make_shared<ProbeRenderer>(NewId("owned"));
    EdgeLightingEffect first;
    EdgeLightingEffect second;
    ASSERT_TRUE(first.AddRenderer(shared));
    const void *registry = shared->RegistryAddress();
    EXPECT_FALSE(second.AddRenderer(shared));
    EXPECT_TRUE(second.GetRenderers().empty());
    EXPECT_EQ(first.GetRenderers().size(), 1u);
    EXPECT_EQ(shared->RegistryAddress(), registry); // still the first effect's
}

TEST(EffectOwnershipTest, ARendererIsFreeAgainOnceItsEffectIsDestroyed)
{
    auto shared = std::make_shared<ProbeRenderer>(NewId("owned-then-free"));
    EdgeLightingEffect second;
    {
        EdgeLightingEffect first;
        ASSERT_TRUE(first.AddRenderer(shared));
        EXPECT_TRUE(shared->HasRegistry());
        EXPECT_FALSE(second.AddRenderer(shared));
    }
    EXPECT_FALSE(shared->HasRegistry());
    EXPECT_TRUE(second.AddRenderer(shared));
    EXPECT_TRUE(shared->HasRegistry());
}

TEST(EffectOwnershipTest, ARendererThatFailedToInitializeIsNotLeftOwned)
{
    GladStubs stubs;
    EdgeLightingEffect effect;
    ASSERT_TRUE(effect.Initialize());
    auto bad = std::make_shared<ProbeRenderer>(NewId("owned-bad"), false);
    EXPECT_FALSE(effect.AddRenderer(bad));
    EXPECT_FALSE(bad->HasRegistry());
    EdgeLightingEffect other;
    EXPECT_TRUE(other.AddRenderer(bad)); // not initialised here: only registered
}
