#include "util/log-util.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <iostream>
#include <mutex>
#include <thread>

namespace EdgeLighting
{
    namespace Util
    {
        namespace
        {
            std::atomic<int> gRuntimeLevel{static_cast<int>(Level::DEBUG)};

            // One mutex over the sink pointer AND the call: serialises lines and
            // makes "SetLogSink returned" mean "the old sink is not running".
            std::mutex gSinkMutex;
            LogSinkFn gSink = nullptr;
            void *gSinkUserData = nullptr;

            // A line logged from inside a sink would take gSinkMutex again.
            thread_local bool tInSink = false;

            // Trivially destructible on purpose: a std::string thread_local of
            // the main thread is destroyed before the statics, and a LOG_E from
            // a global effect's destructor at exit would write to a dead one.
            thread_local char tLastError[LAST_ERROR_CAPACITY];
            thread_local size_t tLastErrorLength = 0;
        } // namespace

        void SetLogLevel(Level level)
        {
            // Clamped, so no value can filter LOG_E out.
            const int value = static_cast<int>(level);
            const int clamped = value < static_cast<int>(Level::DEBUG)   ? static_cast<int>(Level::DEBUG)
                                : value > static_cast<int>(Level::ERROR) ? static_cast<int>(Level::ERROR)
                                                                          : value;
            gRuntimeLevel.store(clamped, std::memory_order_relaxed);
        }

        Level GetLogLevel()
        {
            return static_cast<Level>(gRuntimeLevel.load(std::memory_order_relaxed));
        }

        bool IsEnabled(Level level)
        {
            return static_cast<int>(level) >= gRuntimeLevel.load(std::memory_order_relaxed);
        }

        void SetLogSink(LogSinkFn fn, void *userData)
        {
            if (tInSink)
            {
                // Would deadlock on the mutex this thread already holds.
                return;
            }
            std::lock_guard<std::mutex> lock(gSinkMutex);
            gSink = fn;
            gSinkUserData = fn ? userData : nullptr;
        }

        void DefaultLogSink(Level level, const char *file, int line, const char *func,
                            const char *message, void *)
        {
            std::cout << "[Thread:" << std::this_thread::get_id() << "]["
                      << LevelToString(level) << "] "
                      << file << ": "
                      << func << "(" << line << ") > "
                      << message << "\n";
        }

        std::string GetLastError()
        {
            return std::string(tLastError, tLastErrorLength);
        }

        void ClearLastError()
        {
            tLastErrorLength = 0;
        }

        void Emit(Level level, const char *file, const char *func, int line, const std::string &message)
        {
            if (level == Level::ERROR)
            {
                // Before every filter: a host reading the last error must not
                // depend on the runtime level or on what the sink does.
                tLastErrorLength = std::min(message.size(), LAST_ERROR_CAPACITY);
                std::memcpy(tLastError, message.data(), tLastErrorLength);
            }
            if (!IsEnabled(level) || tInSink)
            {
                return;
            }

            std::lock_guard<std::mutex> lock(gSinkMutex);
            // Reset on the way out even if a sink throws.
            typedef struct InSinkScope
            {
                InSinkScope() { tInSink = true; }
                ~InSinkScope() { tInSink = false; }
            } InSinkScope;
            InSinkScope scope;
            const LogSinkFn sink = gSink ? gSink : &DefaultLogSink;
            sink(level, GetFileName(file), line, func, message.c_str(), gSink ? gSinkUserData : nullptr);
        }

    } // namespace Util
} // namespace EdgeLighting
