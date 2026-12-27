#ifndef _EDGE_LIGHTING_LOG_UTIL_H_
#define _EDGE_LIGHTING_LOG_UTIL_H_

#include <cstring>
#include <cstdarg>
#include <cstdio>
#include <string>

// Compile-time threshold, 0..3 = Level::DEBUG..ERROR. CMake sets it for every
// target (EDGE_LIGHTING_LOG_LEVEL option); the fallback is for a consumer that
// includes this header on its own.
#ifndef EDGE_LIGHTING_LOG_LEVEL
#ifdef NDEBUG
#define EDGE_LIGHTING_LOG_LEVEL 1
#else
#define EDGE_LIGHTING_LOG_LEVEL 0
#endif
#endif

namespace EdgeLighting
{
    namespace Util
    {
        typedef enum class Level
        {
            DEBUG,
            INFO,
            WARN,
            ERROR
        } Level;

        inline const char *LevelToString(Level level)
        {
            switch (level)
            {
            case Level::DEBUG:
            {
                return "DEBUG";
            }
            case Level::INFO:
            {
                return "INFO";
            }
            case Level::WARN:
            {
                return "WARN";
            }
            case Level::ERROR:
            {
                return "ERROR";
            }
            default:
            {
                return "UNKNOWN";
            }
            }
        }

        inline const char *GetFileName(const char *path)
        {
            const char *sep = std::strrchr(path, '/');
            return sep ? sep + 1 : path;
        }

        inline std::string FormatString(const char *fmt, ...)
        {
            va_list args;
            va_start(args, fmt);

            va_list argsCopy;
            va_copy(argsCopy, args);

            int len = std::vsnprintf(nullptr, 0, fmt, argsCopy);
            va_end(argsCopy);

            if (len < 0)
            {
                // An encoding error (a wide string the locale cannot convert):
                // never throw out of a log call, which may run under a
                // host's callback.
                va_end(args);
                return "(log message could not be formatted)";
            }

            std::string result(static_cast<size_t>(len), '\0');
            std::vsnprintf(&result[0], len + 1, fmt, args);
            va_end(args);

            return result;
        }

        /// Where a log line goes once it passed both thresholds. @p file is the
        /// basename, @p message NUL-terminated and valid only for the call.
        typedef void (*LogSinkFn)(Level level, const char *file, int line, const char *func,
                                  const char *message, void *userData);

        /// Runtime threshold, on top of the compile-time one. Default DEBUG, so
        /// everything the build compiled in is printed. Thread safe.
        void SetLogLevel(Level level);
        Level GetLogLevel();
        bool IsEnabled(Level level);

        /// Replaces the default output with @p fn (nullptr restores it). It may
        /// be called from ANY thread that logs, one line at a time: a mutex is
        /// held across the call, so once SetLogSink returns the old sink is not
        /// running and its @p userData may be freed. The consequences: a slow
        /// sink stalls every logging thread, and a sink must not block on a
        /// lock a logging thread holds. A line logged from inside a sink is
        /// dropped, and SetLogSink called from inside one is ignored.
        ///
        /// The sink and its @p userData are process-global and never cleared by
        /// the library: a host MUST call SetLogSink(nullptr) before its
        /// userData dies, because globals destroyed at exit still log.
        void SetLogSink(LogSinkFn fn, void *userData = nullptr);

        /// The default output: `[Thread:<id>][LEVEL] file: func(line) > message`
        /// through std::cout, looked up at call time (neon-scale-check swaps
        /// its rdbuf to count `][WARN]` / `][ERROR]`). A sink that wants to
        /// add to the default rather than replace it calls this.
        void DefaultLogSink(Level level, const char *file, int line, const char *func,
                            const char *message, void *userData);

        /// Longest message GetLastError keeps; a longer one is truncated (the
        /// store is a fixed char array so a LOG_E at exit, from a global's
        /// destructor, never touches a destroyed object).
        constexpr size_t LAST_ERROR_CAPACITY = 1024;

        /// The text of the last LOG_E on THIS thread, whatever the runtime
        /// level or the sink; empty before the first. Library-global (not per
        /// effect) and, like errno, not cleared by a later success: read it
        /// right after a call that failed.
        std::string GetLastError();
        void ClearLastError();

        /// Whether a line at @p level has to be formatted at all: ERROR always
        /// is (it feeds the last error), the rest only when enabled.
        inline bool ShouldFormat(Level level)
        {
            return level == Level::ERROR || IsEnabled(level);
        }

        /// Entry point of the macros; @p file is the full __FILE__.
        void Emit(Level level, const char *file, const char *func, int line, const std::string &message);

    } // namespace Util
} // namespace EdgeLighting

// A macro, not a constexpr function of ours: the threshold is read by the macro
// expansions, which also appear in inline function bodies of public GL headers
// (shader-program.h, framebuffer.h, uniform-buffer.h, vertex-array.h). A host
// compiled at another level therefore sees a formally different inline body
// (an ODR violation). It is avoided by linking the CMake target, which hands
// the host the library's own level; without that, the fallback above guesses it
// from NDEBUG, and the linker may keep either body - a log line more or less, such
// as the LOG_D in ShaderProgram::locate. OFF is deliberately not a value: LOG_E
// also feeds Util::GetLastError.
#define EDGE_LIGHTING_LOG_COMPILED_IN(level) (static_cast<int>(level) >= EDGE_LIGHTING_LOG_LEVEL)

// The `if constexpr` leaves a compiled-out line type-checked but with no code
// and no evaluation of its arguments; the runtime check precedes FormatString
// so a filtered line does not allocate.
#define EDGE_LIGHTING_LOG_(level, fmt, ...)                                                          \
    do                                                                                               \
    {                                                                                                \
        if constexpr (EDGE_LIGHTING_LOG_COMPILED_IN(level))                                       \
        {                                                                                            \
            if (EdgeLighting::Util::ShouldFormat(level))                                             \
            {                                                                                        \
                EdgeLighting::Util::Emit(level, __FILE__, __FUNCTION__, __LINE__,                    \
                                         EdgeLighting::Util::FormatString(fmt, ##__VA_ARGS__));      \
            }                                                                                        \
        }                                                                                            \
    } while (0)

#define LOG_D(fmt, ...) EDGE_LIGHTING_LOG_(EdgeLighting::Util::Level::DEBUG, fmt, ##__VA_ARGS__)
#define LOG_I(fmt, ...) EDGE_LIGHTING_LOG_(EdgeLighting::Util::Level::INFO, fmt, ##__VA_ARGS__)
#define LOG_W(fmt, ...) EDGE_LIGHTING_LOG_(EdgeLighting::Util::Level::WARN, fmt, ##__VA_ARGS__)
#define LOG_E(fmt, ...) EDGE_LIGHTING_LOG_(EdgeLighting::Util::Level::ERROR, fmt, ##__VA_ARGS__)

#endif // _EDGE_LIGHTING_LOG_UTIL_H_
