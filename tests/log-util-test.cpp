#include "gl/gl-header.h"
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "core/edge-lighting.h"
#include "renderer/base-renderer.h"
#include "renderer/renderer-registry.h"
#include "util/log-util.h"

using namespace EdgeLighting;

// Defined in log-util-compiled-out-test.cpp, built with the threshold at WARN.
namespace EdgeLightingTest
{
    int CountEvaluatedLogArguments();
    bool DebugAndInfoAreCompiledIn();
} // namespace EdgeLightingTest

namespace
{
    typedef struct Line
    {
        Util::Level level;
        std::string file;
        int line;
        std::string func;
        std::string message;
        void *user;
    } Line;

    typedef struct Capture
    {
        std::vector<Line> lines;
    } Capture;

    void CaptureSink(Util::Level level, const char *file, int line, const char *func,
                     const char *message, void *user)
    {
        static_cast<Capture *>(user)->lines.push_back({level, file, line, func, message, user});
    }

    /// Installs a capturing sink at DEBUG and puts both settings back on exit,
    /// whatever the test did to them.
    class LogFixture : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            Util::SetLogLevel(Util::Level::DEBUG);
            Util::ClearLastError();
            Util::SetLogSink(&CaptureSink, &mCapture);
        }
        void TearDown() override
        {
            Util::SetLogSink(nullptr);
            Util::SetLogLevel(Util::Level::DEBUG);
        }
        Capture mCapture;
    };
} // namespace

// The test binary is built with the default threshold (INFO or DEBUG), so
// LOG_I and above are always compiled in here.

TEST_F(LogFixture, RuntimeThresholdFiltersBelowIt)
{
    Util::SetLogLevel(Util::Level::WARN);
    EXPECT_EQ(Util::GetLogLevel(), Util::Level::WARN);
    LOG_I("info");
    LOG_W("warn");
    LOG_E("error");
    ASSERT_EQ(mCapture.lines.size(), 2u);
    EXPECT_EQ(mCapture.lines[0].level, Util::Level::WARN);
    EXPECT_EQ(mCapture.lines[1].level, Util::Level::ERROR);
}

TEST_F(LogFixture, FilteredLineDoesNotEvaluateItsArguments)
{
    Util::SetLogLevel(Util::Level::ERROR);
    int evaluated = 0;
    LOG_I("%d", ++evaluated);
    LOG_W("%d", ++evaluated);
    EXPECT_EQ(evaluated, 0);
    EXPECT_TRUE(mCapture.lines.empty());
}

TEST_F(LogFixture, SinkReceivesEveryField)
{
    LOG_W("value %d", 42);
    ASSERT_EQ(mCapture.lines.size(), 1u);
    const Line &l = mCapture.lines[0];
    EXPECT_EQ(l.level, Util::Level::WARN);
    EXPECT_EQ(l.file, "log-util-test.cpp");
    EXPECT_GT(l.line, 0);
    EXPECT_NE(l.func.find("TestBody"), std::string::npos);
    EXPECT_EQ(l.message, "value 42");
    EXPECT_EQ(l.user, &mCapture);
}

TEST_F(LogFixture, NullSinkRestoresTheDefaultOutput)
{
    Util::SetLogSink(nullptr);
    std::ostringstream captured;
    std::streambuf *old = std::cout.rdbuf(captured.rdbuf());
    LOG_I("after restore");
    std::cout.rdbuf(old);
    EXPECT_TRUE(mCapture.lines.empty());
    EXPECT_NE(captured.str().find("after restore"), std::string::npos);
}

TEST_F(LogFixture, DefaultOutputFormatIsWhatTheToolsParse)
{
    Util::SetLogSink(nullptr);
    std::ostringstream captured;
    std::streambuf *old = std::cout.rdbuf(captured.rdbuf());
    LOG_I("msg");
    LOG_W("w");
    LOG_E("e");
    std::cout.rdbuf(old);

    const std::string out = captured.str();
    const std::regex info("^\\[Thread:[^\\]]+\\]\\[INFO\\] log-util-test\\.cpp: [^\\n]+\\(\\d+\\) > msg\n");
    EXPECT_TRUE(std::regex_search(out, info)) << out;
    // neon-scale-check and neon-guide-figures count these substrings.
    EXPECT_NE(out.find("][WARN] "), std::string::npos);
    EXPECT_NE(out.find("][ERROR] "), std::string::npos);
}

TEST_F(LogFixture, DefaultSinkCanBeCalledFromACustomSink)
{
    typedef struct Tee
    {
        static void Sink(Util::Level level, const char *file, int line, const char *func,
                         const char *message, void *user)
        {
            ++*static_cast<int *>(user);
            Util::DefaultLogSink(level, file, line, func, message, nullptr);
        }
    } Tee;
    int calls = 0;
    Util::SetLogSink(&Tee::Sink, &calls);
    std::ostringstream captured;
    std::streambuf *old = std::cout.rdbuf(captured.rdbuf());
    LOG_E("both");
    std::cout.rdbuf(old);
    EXPECT_EQ(calls, 1);
    EXPECT_NE(captured.str().find("> both\n"), std::string::npos);
}

TEST_F(LogFixture, ALineLoggedInsideASinkIsDroppedWithoutDeadlock)
{
    typedef struct Inner
    {
        static void Sink(Util::Level, const char *, int, const char *, const char *, void *user)
        {
            ++*static_cast<int *>(user);
            LOG_E("from inside the sink");
            Util::SetLogSink(nullptr); // ignored, would deadlock
        }
    } Inner;
    int calls = 0;
    // Without the guard the sink's LOG_E takes the held mutex and hangs; the
    // watchdog turns that into a failure within seconds instead of a stuck run.
    std::atomic<bool> finished{false};
    std::thread watchdog([&finished] {
        for (int i = 0; i < 100 && !finished.load(); ++i)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        if (!finished.load())
        {
            std::fprintf(stderr, "reentrancy test deadlocked\n");
            std::_Exit(1);
        }
    });
    Util::SetLogSink(&Inner::Sink, &calls);
    LOG_W("outer");
    EXPECT_EQ(calls, 1);
    // The sink is still the one installed.
    LOG_W("again");
    EXPECT_EQ(calls, 2);
    finished = true;
    watchdog.join();
}

TEST_F(LogFixture, OutOfRangeRuntimeLevelNeverFiltersErrors)
{
    Util::SetLogLevel(static_cast<Util::Level>(99));
    EXPECT_EQ(Util::GetLogLevel(), Util::Level::ERROR);
    LOG_W("hidden");
    LOG_E("still here");
    ASSERT_EQ(mCapture.lines.size(), 1u);
    EXPECT_EQ(mCapture.lines[0].message, "still here");
    EXPECT_EQ(Util::GetLastError(), "still here");
    Util::SetLogLevel(static_cast<Util::Level>(-5));
    EXPECT_EQ(Util::GetLogLevel(), Util::Level::DEBUG);
}

TEST_F(LogFixture, LastErrorLongerThanTheCapacityIsTruncatedNotOverrun)
{
    const std::string longText(Util::LAST_ERROR_CAPACITY + 500, 'x');
    LOG_E("%s", longText.c_str());
    const std::string kept = Util::GetLastError();
    EXPECT_EQ(kept.size(), Util::LAST_ERROR_CAPACITY);
    EXPECT_EQ(kept, longText.substr(0, Util::LAST_ERROR_CAPACITY));
    // The sink still gets the whole line.
    ASSERT_EQ(mCapture.lines.size(), 1u);
    EXPECT_EQ(mCapture.lines[0].message.size(), longText.size());
}

TEST_F(LogFixture, ConcurrentLoggingAndSinkSwapsAreSafe)
{
    std::atomic<int> total{0};
    typedef struct Count
    {
        static void Sink(Util::Level, const char *, int, const char *, const char *, void *user)
        {
            ++*static_cast<std::atomic<int> *>(user);
        }
    } Count;
    Util::SetLogSink(&Count::Sink, &total);

    constexpr int THREADS = 4;
    constexpr int LINES = 500;
    std::vector<std::thread> threads;
    for (int t = 0; t < THREADS; ++t)
    {
        threads.emplace_back([] {
            for (int i = 0; i < LINES; ++i)
            {
                LOG_W("line %d", i);
            }
        });
    }
    // Swapping the sink while the others log: every line lands in exactly one
    // of the two sinks, so the sum is exact.
    std::atomic<int> other{0};
    for (int i = 0; i < 50; ++i)
    {
        Util::SetLogSink(&Count::Sink, &other);
        Util::SetLogSink(&Count::Sink, &total);
    }
    for (auto &th : threads)
    {
        th.join();
    }
    EXPECT_EQ(total.load() + other.load(), THREADS * LINES);
}

TEST_F(LogFixture, LastErrorIsThreadLocalAndSurvivesFiltering)
{
    LOG_E("first");
    EXPECT_EQ(Util::GetLastError(), "first");

    std::string seenElsewhere = "unset";
    std::thread other([&] {
        seenElsewhere = Util::GetLastError();
        LOG_E("from the other thread");
    });
    other.join();
    EXPECT_EQ(seenElsewhere, "");
    EXPECT_EQ(Util::GetLastError(), "first");

    // Not cleared by a success or by a warning, and not by a filtered level.
    LOG_W("not an error");
    EXPECT_EQ(Util::GetLastError(), "first");
    Util::SetLogLevel(Util::Level::ERROR);
    Util::SetLogSink(nullptr);
    std::ostringstream quiet;
    std::streambuf *old = std::cout.rdbuf(quiet.rdbuf());
    LOG_E("second");
    std::cout.rdbuf(old);
    EXPECT_EQ(Util::GetLastError(), "second");
    Util::ClearLastError();
    EXPECT_EQ(Util::GetLastError(), "");
}

TEST_F(LogFixture, LastErrorIsCapturedEvenWhenTheRuntimeLevelIsAboveError)
{
    // The runtime level has no value above ERROR, so the sink is the other
    // way to hide it: it must not matter.
    typedef struct Mute
    {
        static void Sink(Util::Level, const char *, int, const char *, const char *, void *) {}
    } Mute;
    Util::SetLogSink(&Mute::Sink);
    LOG_E("kept");
    EXPECT_EQ(Util::GetLastError(), "kept");
}

TEST(LogCompileTimeTest, CompiledOutLinesNeverEvaluateTheirArguments)
{
    EXPECT_FALSE(EdgeLightingTest::DebugAndInfoAreCompiledIn());
    Capture capture;
    Util::SetLogLevel(Util::Level::DEBUG);
    Util::SetLogSink(&CaptureSink, &capture);
    // Threshold WARN in that TU: only the W and E arguments are evaluated.
    EXPECT_EQ(EdgeLightingTest::CountEvaluatedLogArguments(), 2);
    Util::SetLogSink(nullptr);
    ASSERT_EQ(capture.lines.size(), 2u);
    EXPECT_EQ(capture.lines[0].level, Util::Level::WARN);
    EXPECT_EQ(capture.lines[1].level, Util::Level::ERROR);
}

namespace
{
    class FailableRenderer : public BaseRenderer
    {
    public:
        FailableRenderer(RendererId id, bool ok) : mId(id), mOk(ok) {}
        bool Initialize() override { return mOk; }
        void Update(const FrameContext &) override {}
        void Render(const FrameContext &) override {}
        void OnConfigChanged(const Config &) override {}
        RendererId GetRendererId() const override { return mId; }

    private:
        RendererId mId;
        bool mOk;
    };
} // namespace

namespace
{
    const GLubyte *StubGetString(GLenum) { return reinterpret_cast<const GLubyte *>("stub"); }
    const GLubyte *StubGetStringi(GLenum, GLuint) { return reinterpret_cast<const GLubyte *>("stub"); }
    void StubGetIntegerv(GLenum, GLint *value) { *value = 0; }
    GLenum StubGetError() { return GL_NO_ERROR; }
    void StubGen(GLsizei, GLuint *) {}
    GLuint StubCreateProgram() { return 0; }

    /// Initialize refuses before any GL call when glad is not loaded (I115), and
    /// this binary never loads it; the fake renderers below touch no GL, so
    /// non-null stubs for the entry points Initialize looks at and logs with
    /// let it through. Pointers restored (null) on exit.
    class FakeGladScope
    {
    public:
        FakeGladScope()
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
        }
        ~FakeGladScope()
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
        }
    };
} // namespace

TEST_F(LogFixture, FailedLayersNameTheRenderersWhoseInitializeReturnedFalse)
{
    FakeGladScope fakeGlad;
    RendererRegistry &registry = RendererRegistry::Instance();
    const RendererId good1 = registry.AllocateId("c4-good1");
    const RendererId bad = registry.AllocateId("c4-bad");
    const RendererId good2 = registry.AllocateId("c4-good2");

    EdgeLightingEffect effect;
    effect.AddRenderer(std::make_shared<FailableRenderer>(good1, true));
    effect.AddRenderer(std::make_shared<FailableRenderer>(bad, false));
    effect.AddRenderer(std::make_shared<FailableRenderer>(good2, true));
    EXPECT_TRUE(effect.GetFailedLayers().empty());

    EXPECT_FALSE(effect.Initialize());
    ASSERT_EQ(effect.GetFailedLayers().size(), 1u);
    EXPECT_EQ(effect.GetFailedLayers()[0], bad);
    const std::vector<RendererId> order = effect.GetLayerOrder();
    ASSERT_EQ(order.size(), 2u);
    EXPECT_EQ(order[0], good1);
    EXPECT_EQ(order[1], good2);

    // A second Initialize starts the list again: the failed one is gone.
    EXPECT_TRUE(effect.Initialize());
    EXPECT_TRUE(effect.GetFailedLayers().empty());

    // After Initialize a failing AddRenderer is recorded too.
    const RendererId late = registry.AllocateId("c4-late");
    effect.AddRenderer(std::make_shared<FailableRenderer>(late, false));
    ASSERT_EQ(effect.GetFailedLayers().size(), 1u);
    EXPECT_EQ(effect.GetFailedLayers()[0], late);
    EXPECT_EQ(effect.GetLayerOrder().size(), 2u);
}

TEST(FormatStringTest, AnEncodingErrorReturnsAFixedStringInsteadOfThrowing)
{
    // vsnprintf returns -1 when a wide argument cannot be converted in the
    // "C" locale; std::string(-1, ...) used to throw std::length_error out of
    // a log call (I130).
    const wchar_t wide[] = {static_cast<wchar_t>(0x4e2d), 0};
    std::string text;
    EXPECT_NO_THROW(text = Util::FormatString("%ls", wide));
    EXPECT_FALSE(text.empty());
    EXPECT_EQ(Util::FormatString("%d-%s", 7, "x"), "7-x");
}
