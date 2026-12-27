// PendingConfig between threads, built with ThreadSanitizer: a data race fails
// the run even when the values happen to come out right. No GoogleTest: it is not
// instrumented, and one file with a main keeps every line here under the
// sanitizer.
//
//   pending-config-thread-test             the checks; exit 0 when all hold
//   pending-config-thread-test --race      a race on purpose, so a build whose
//                                          sanitizer reports nothing fails the gate
#include "core/pending-config.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

using namespace EdgeLighting;

namespace
{
    constexpr int POSTS_PER_THREAD = 5000;
    constexpr int WRITER_COUNT = 4;
    /// The shape count follows the revision, so configs differ in allocation too.
    constexpr int SHAPE_COUNT_CYCLE = 4;

    /// A config that names its revision in every shape: a mix of two shows.
    Config makeRevision(int revision)
    {
        Config config;
        Shape shape;
        shape.geometry.width = static_cast<float>(revision);
        shape.geometry.height = static_cast<float>(revision);
        config.shapes.assign(static_cast<size_t>(1 + revision % SHAPE_COUNT_CYCLE), shape);
        return config;
    }

    /// The revision @p config holds, or -1 if it is not one whole revision.
    int readRevision(const Config &config)
    {
        if (config.shapes.empty())
        {
            return -1;
        }
        const int revision = static_cast<int>(config.shapes.front().geometry.width);
        if (config.shapes.size() != static_cast<size_t>(1 + revision % SHAPE_COUNT_CYCLE))
        {
            return -1;
        }
        for (const Shape &shape : config.shapes)
        {
            if (shape.geometry.width != static_cast<float>(revision) ||
                shape.geometry.height != static_cast<float>(revision))
            {
                return -1;
            }
        }
        return revision;
    }

    bool report(const char *name, bool passed)
    {
        std::printf("%s: %s\n", passed ? "PASS" : "FAIL", name);
        return passed;
    }

    /// One writer, as a UI thread is: what arrives is whole, never older than what
    /// came before it, and ends on the last config posted.
    bool checkOneWriter()
    {
        PendingConfig pendingConfig;
        // Relaxed, so it orders nothing the hand-off should have.
        std::atomic<bool> done{false};
        std::thread writer([&]() {
            for (int revision = 1; revision <= POSTS_PER_THREAD; ++revision)
            {
                pendingConfig.Post(makeRevision(revision));
            }
            done.store(true, std::memory_order_relaxed);
        });

        bool whole = true;
        bool inOrder = true;
        int last = 0;
        const auto take = [&]() {
            if (const std::optional<Config> config = pendingConfig.Take())
            {
                const int revision = readRevision(*config);
                whole = whole && revision != -1;
                inOrder = inOrder && revision > last;
                last = revision;
            }
        };
        while (!done.load(std::memory_order_relaxed))
        {
            take();
        }
        writer.join();
        take();

        const bool isWhole = report("one writer: every config is whole", whole);
        const bool isOrdered = report("one writer: never an older config after a newer one", inOrder);
        const bool isLast = report("one writer: the last config posted arrives", last == POSTS_PER_THREAD);
        return isWhole && isOrdered && isLast;
    }

    /// Several writers: which one is last is up to them, but each config is whole.
    bool checkSeveralWriters()
    {
        PendingConfig pendingConfig;
        std::atomic<int> running{WRITER_COUNT};
        std::vector<std::thread> writers;
        for (int i = 0; i < WRITER_COUNT; ++i)
        {
            writers.emplace_back([&pendingConfig, &running, i]() {
                for (int n = 0; n < POSTS_PER_THREAD; ++n)
                {
                    pendingConfig.Post(makeRevision(1 + i + n * WRITER_COUNT));
                }
                running.fetch_sub(1, std::memory_order_relaxed);
            });
        }

        bool whole = true;
        int taken = 0;
        const auto take = [&]() {
            if (const std::optional<Config> config = pendingConfig.Take())
            {
                whole = whole && readRevision(*config) != -1;
                ++taken;
            }
        };
        while (running.load(std::memory_order_relaxed) != 0)
        {
            take();
        }
        for (std::thread &writer : writers)
        {
            writer.join();
        }
        take();

        const bool isWhole = report("several writers: every config is whole", whole);
        const bool hasArrived = report("several writers: a config arrives", taken > 0);
        return isWhole && hasArrived;
    }

    /// Two threads writing one plain int. ThreadSanitizer must report it.
    void raceOnPurpose()
    {
        int shared = 0;
        const auto write = [&shared]() {
            for (int i = 0; i < POSTS_PER_THREAD; ++i)
            {
                ++shared;
            }
        };
        std::thread first(write);
        std::thread second(write);
        first.join();
        second.join();
        std::printf("raced to %d\n", shared);
    }
} // namespace

int main(int argc, char **argv)
{
    if (argc > 1 && std::strcmp(argv[1], "--race") == 0)
    {
        raceOnPurpose();
        return 0;
    }
    const bool oneWriter = checkOneWriter();
    const bool severalWriters = checkSeveralWriters();
    return oneWriter && severalWriters ? 0 : 1;
}
