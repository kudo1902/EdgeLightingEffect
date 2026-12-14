#include "util/log-util.h"

#include <atomic>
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

            thread_local std::string tLastError;
        } // namespace

        void SetLogLevel(Level level)
        {
            gRuntimeLevel.store(static_cast<int>(level), std::memory_order_relaxed);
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
            return tLastError;
        }

        void ClearLastError()
        {
            tLastError.clear();
        }

        void Emit(Level level, const char *file, const char *func, int line, const std::string &message)
        {
            if (level == Level::ERROR)
            {
                // Before every filter: a host reading the last error must not
                // depend on the runtime level or on what the sink does.
                tLastError = message;
            }
            if (!IsEnabled(level) || tInSink)
            {
                return;
            }

            std::lock_guard<std::mutex> lock(gSinkMutex);
            // Reset on the way out even if a sink throws.
            struct InSinkScope
            {
                InSinkScope() { tInSink = true; }
                ~InSinkScope() { tInSink = false; }
            } scope;
            const LogSinkFn sink = gSink ? gSink : &DefaultLogSink;
            sink(level, GetFileName(file), line, func, message.c_str(), gSink ? gSinkUserData : nullptr);
        }

    } // namespace Util
} // namespace EdgeLighting
