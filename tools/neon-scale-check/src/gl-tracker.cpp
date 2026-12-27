#include "gl-tracker.h"

#include "gl/gl-header.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <set>
#include <type_traits>

namespace NeonScaleCheck
{
    namespace GLTracker
    {
        namespace
        {
            typedef enum class Kind
            {
                TEXTURE,
                BUFFER,
                VERTEX_ARRAY,
                FRAMEBUFFER,
                RENDERBUFFER,
                PROGRAM,
                SHADER,
                COUNT,
            } Kind;

            const int KIND_COUNT = static_cast<int>(Kind::COUNT);
            const char *const KIND_NAMES[KIND_COUNT] = {"texture", "buffer", "vertex array", "framebuffer",
                                                        "renderbuffer", "program", "shader"};
            const size_t MAX_NAMES_LISTED = 6;

            struct State
            {
                Phase phase = Phase::OFF;
                GLuint highest[KIND_COUNT] = {};         ///< Highest name ever generated, any context.
                GLuint bound[KIND_COUNT] = {};           ///< The highest after the last burn: the NEW context's names must exceed it.
                std::set<GLuint> generated[KIND_COUNT];  ///< Names generated in the NEW phase.
                Report report;
            };

            State &state()
            {
                static State s;
                return s;
            }

            void noteGenerated(Kind kind, GLsizei n, const GLuint *ids)
            {
                State &s = state();
                const int k = static_cast<int>(kind);
                for (GLsizei i = 0; i < n; ++i)
                {
                    if (s.phase == Phase::NEW)
                    {
                        s.generated[k].insert(ids[i]);
                        if (ids[i] <= s.bound[k])
                        {
                            ++s.report.collisions;
                        }
                    }
                    // Only names the LIBRARY made count toward the bound, not the ones BurnNames
                    // makes (in Phase::OFF): burned names feeding back would double every burn,
                    // and the driver's name space is process-global, so the burns would compound
                    // across scenes into tens of GB.
                    if (s.phase != Phase::OFF)
                    {
                        s.highest[k] = std::max(s.highest[k], ids[i]);
                    }
                }
            }

            void noteDeleting(Kind kind, GLsizei n, const GLuint *ids, const char *function)
            {
                State &s = state();
                const int k = static_cast<int>(kind);
                for (GLsizei i = 0; i < n; ++i)
                {
                    if (ids[i] == 0)
                    {
                        continue; // GL ignores 0; nothing is deleted.
                    }
                    if (s.phase == Phase::NEW && s.generated[k].count(ids[i]) == 0)
                    {
                        if (s.report.foreignDeletes++ == 0)
                        {
                            s.report.firstForeign = std::string(function) + "(" + std::to_string(ids[i]) + ") - a " +
                                                    KIND_NAMES[k] + " the new context never generated";
                        }
                    }
                }
            }

            /// Every wrapped call comes through here first. True: pass it on.
            bool enter(const char *name)
            {
                State &s = state();
                if (s.phase != Phase::LOST)
                {
                    return true;
                }
                ++s.report.strayCalls;
                if (std::strncmp(name, "glDelete", 8) == 0)
                {
                    ++s.report.lostDeletes;
                }
                if (s.report.strayNames.size() < MAX_NAMES_LISTED &&
                    std::find(s.report.strayNames.begin(), s.report.strayNames.end(), name) == s.report.strayNames.end())
                {
                    s.report.strayNames.push_back(name);
                }
                return false;
            }

            /// What a wrapped function does before and after the real call; the
            /// default does nothing, the gen / delete functions specialise it.
            template <auto *Slot>
            struct Tracer
            {
                template <typename... A>
                static void Before(A &&...) {}
                template <typename... A>
                static void After(A &&...) {}
                template <typename R, typename... A>
                static void AfterResult(R &&, A &&...) {}
            };

            template <auto *Slot>
            struct Hook
            {
                typedef std::remove_pointer_t<decltype(Slot)> Fn;
                static inline Fn sOrig = nullptr;
                static inline const char *sName = nullptr;

                template <typename P>
                struct Impl;

                template <typename R, typename... A>
                struct Impl<R (*)(A...)>
                {
                    static R Call(A... a)
                    {
                        if (!enter(sName))
                        {
                            return R();
                        }
                        Tracer<Slot>::Before(a...);
                        if constexpr (std::is_void_v<R>)
                        {
                            sOrig(a...);
                            Tracer<Slot>::After(a...);
                        }
                        else
                        {
                            R result = sOrig(a...);
                            Tracer<Slot>::AfterResult(result, a...);
                            return result;
                        }
                    }
                };

                static void Install(const char *name)
                {
                    if (*Slot == nullptr || sOrig != nullptr)
                    {
                        return;
                    }
                    sOrig = *Slot;
                    sName = name;
                    *Slot = reinterpret_cast<Fn>(&Impl<Fn>::Call);
                }
            };

            // The functions that make or end names. Result-returning creators
            // (glCreateProgram / glCreateShader) specialise AfterResult.
#define GEN_TRACER(FUNCTION, KIND)                                                      \
    template <>                                                                         \
    struct Tracer<&glad_##FUNCTION>                                                     \
    {                                                                                   \
        static void Before(GLsizei, GLuint *) {}                                        \
        static void After(GLsizei n, GLuint *ids) { noteGenerated(KIND, n, ids); }      \
    };
#define DELETE_TRACER(FUNCTION, KIND)                                                   \
    template <>                                                                         \
    struct Tracer<&glad_##FUNCTION>                                                     \
    {                                                                                   \
        static void Before(GLsizei n, const GLuint *ids) { noteDeleting(KIND, n, ids, #FUNCTION); } \
        static void After(GLsizei, const GLuint *) {}                                   \
    };

            GEN_TRACER(glGenTextures, Kind::TEXTURE)
            GEN_TRACER(glGenBuffers, Kind::BUFFER)
            GEN_TRACER(glGenVertexArrays, Kind::VERTEX_ARRAY)
            GEN_TRACER(glGenFramebuffers, Kind::FRAMEBUFFER)
            GEN_TRACER(glGenRenderbuffers, Kind::RENDERBUFFER)
            DELETE_TRACER(glDeleteTextures, Kind::TEXTURE)
            DELETE_TRACER(glDeleteBuffers, Kind::BUFFER)
            DELETE_TRACER(glDeleteVertexArrays, Kind::VERTEX_ARRAY)
            DELETE_TRACER(glDeleteFramebuffers, Kind::FRAMEBUFFER)
            DELETE_TRACER(glDeleteRenderbuffers, Kind::RENDERBUFFER)

            template <>
            struct Tracer<&glad_glCreateProgram>
            {
                static void Before() {}
                static void AfterResult(GLuint id) { noteGenerated(Kind::PROGRAM, 1, &id); }
            };
            template <>
            struct Tracer<&glad_glCreateShader>
            {
                static void Before(GLenum) {}
                static void AfterResult(GLuint id, GLenum) { noteGenerated(Kind::SHADER, 1, &id); }
            };
            template <>
            struct Tracer<&glad_glDeleteProgram>
            {
                static void Before(GLuint id) { noteDeleting(Kind::PROGRAM, 1, &id, "glDeleteProgram"); }
                static void After(GLuint) {}
            };
            template <>
            struct Tracer<&glad_glDeleteShader>
            {
                static void Before(GLuint id) { noteDeleting(Kind::SHADER, 1, &id, "glDeleteShader"); }
                static void After(GLuint) {}
            };
        } // namespace

        /// Must hold every GL entry point the library names
        /// (`grep -rhoE '\bgl[A-Z][A-Za-z0-9]*\(' lib/src lib/include`, minus the gen / create /
        /// delete family above), plus glClear, glClearColor, glFlush and glFinish.
#define GL_TRACKED_GENERIC(X)                                                                                          \
    X(glActiveTexture) X(glAttachShader) X(glBindBuffer) X(glBindBufferBase) X(glBindFramebuffer) X(glBindSampler)    \
    X(glBindTexture) X(glBindVertexArray) X(glBlendEquationSeparate) X(glBlendFuncSeparate) X(glBufferData) X(glBufferSubData)         \
    X(glCheckFramebufferStatus) X(glClearBufferfv) X(glColorMask) X(glCompileShader) X(glCullFace) X(glDepthMask)     \
    X(glDisable) X(glDrawArrays) X(glDrawBuffers) X(glEnable) X(glEnableVertexAttribArray) X(glFramebufferTexture2D)  \
    X(glFrontFace) X(glGetBooleanv) X(glGetError) X(glGetIntegerv) X(glGetProgramInfoLog) X(glGetProgramiv)           \
    X(glGetShaderInfoLog) X(glGetShaderiv) X(glGetString) X(glGetStringi) X(glGetUniformBlockIndex)                   \
    X(glGetUniformLocation) X(glIsEnabled) X(glLinkProgram) X(glPixelStorei) X(glReadPixels) X(glScissor)             \
    X(glShaderSource) X(glTexImage2D) X(glTexParameteri) X(glTexSubImage2D) X(glUniform1f) X(glUniform1i)             \
    X(glUniform2f) X(glUniform3f) X(glUniform4f) X(glUniformBlockBinding) X(glUniformMatrix4fv) X(glUseProgram)       \
    X(glVertexAttribPointer) X(glViewport) X(glClear) X(glClearColor) X(glFlush) X(glFinish)

#define GL_TRACKED_NAMES(X)                                                                                            \
    X(glGenTextures) X(glGenBuffers) X(glGenVertexArrays) X(glGenFramebuffers) X(glGenRenderbuffers)                   \
    X(glDeleteTextures) X(glDeleteBuffers) X(glDeleteVertexArrays) X(glDeleteFramebuffers) X(glDeleteRenderbuffers)    \
    X(glCreateProgram) X(glCreateShader) X(glDeleteProgram) X(glDeleteShader)

        void Install()
        {
#define INSTALL_HOOK(FUNCTION) Hook<&glad_##FUNCTION>::Install(#FUNCTION);
            GL_TRACKED_GENERIC(INSTALL_HOOK)
            GL_TRACKED_NAMES(INSTALL_HOOK)
#undef INSTALL_HOOK
        }

        void SetPhase(Phase phase) { state().phase = phase; }
        Phase GetPhase() { return state().phase; }

        void ResetCounts()
        {
            State &s = state();
            s.report = Report();
            for (std::set<GLuint> &names : s.generated)
            {
                names.clear();
            }
            // A scene starts from nothing: the bound is about the names ITS library made.
            for (int k = 0; k < KIND_COUNT; ++k)
            {
                s.highest[k] = 0;
                s.bound[k] = 0;
            }
        }

        void BurnNames()
        {
            State &s = state();
            const Phase before = s.phase;
            s.phase = Phase::OFF;
            // A new context starts with no names: one an earlier new context generated is stale.
            for (std::set<GLuint> &names : s.generated)
            {
                names.clear();
            }
            for (int k = 0; k < KIND_COUNT; ++k)
            {
                // The new context's names must exceed every name the library ever made. The
                // driver's name space may already continue the old one's (macOS: it does), so ask
                // it for one name first and burn only the shortfall, in one call: the burn is
                // bounded by the library's own highest name, never by what a past burn made.
                const GLuint libraryHighest = s.highest[k];
                GLuint probe = 0;
                switch (static_cast<Kind>(k))
                {
                case Kind::TEXTURE:
                {
                    glGenTextures(1, &probe);
                    break;
                }
                case Kind::BUFFER:
                {
                    glGenBuffers(1, &probe);
                    break;
                }
                case Kind::VERTEX_ARRAY:
                {
                    glGenVertexArrays(1, &probe);
                    break;
                }
                case Kind::FRAMEBUFFER:
                {
                    glGenFramebuffers(1, &probe);
                    break;
                }
                case Kind::RENDERBUFFER:
                {
                    glGenRenderbuffers(1, &probe);
                    break;
                }
                case Kind::PROGRAM:
                {
                    probe = glCreateProgram();
                    break;
                }
                case Kind::SHADER:
                {
                    probe = glCreateShader(GL_FRAGMENT_SHADER);
                    break;
                }
                default:
                {
                    break;
                }
                }
                GLuint top = probe;
                if (probe <= libraryHighest)
                {
                    const GLsizei count = static_cast<GLsizei>(libraryHighest - probe);
                    std::vector<GLuint> burned(static_cast<size_t>(count) + 1, 0);
                    switch (static_cast<Kind>(k))
                    {
                    case Kind::TEXTURE:
                    {
                        glGenTextures(count, burned.data());
                        break;
                    }
                    case Kind::BUFFER:
                    {
                        glGenBuffers(count, burned.data());
                        break;
                    }
                    case Kind::VERTEX_ARRAY:
                    {
                        glGenVertexArrays(count, burned.data());
                        break;
                    }
                    case Kind::FRAMEBUFFER:
                    {
                        glGenFramebuffers(count, burned.data());
                        break;
                    }
                    case Kind::RENDERBUFFER:
                    {
                        glGenRenderbuffers(count, burned.data());
                        break;
                    }
                    case Kind::PROGRAM:
                    {
                        for (GLsizei i = 0; i < count; ++i)
                        {
                            burned[static_cast<size_t>(i)] = glCreateProgram();
                        }
                        break;
                    }
                    case Kind::SHADER:
                    {
                        for (GLsizei i = 0; i < count; ++i)
                        {
                            burned[static_cast<size_t>(i)] = glCreateShader(GL_FRAGMENT_SHADER);
                        }
                        break;
                    }
                    default:
                    {
                        break;
                    }
                    }
                    for (GLsizei i = 0; i < count; ++i)
                    {
                        top = std::max(top, burned[static_cast<size_t>(i)]);
                    }
                }
                // The library's next names are above `top` in a driver that hands names out
                // upward; anything at or below the bound is reported as a collision.
                s.bound[k] = std::max(libraryHighest, top);
            }
            s.phase = before;
        }

        Report GetReport() { return state().report; }

        std::string Report::Describe() const
        {
            std::string out;
            if (strayCalls != 0)
            {
                out += std::to_string(strayCalls) + " GL call(s) between OnContextLost and OnContextRestored (";
                for (size_t i = 0; i < strayNames.size(); ++i)
                {
                    out += (i ? ", " : "") + strayNames[i];
                }
                out += "); ";
            }
            if (lostDeletes != 0)
            {
                out += std::to_string(lostDeletes) + " glDelete* while lost; ";
            }
            if (foreignDeletes != 0)
            {
                out += std::to_string(foreignDeletes) + " delete(s) of a name from before the loss, first " + firstForeign + "; ";
            }
            if (collisions != 0)
            {
                out += "harness limit: " + std::to_string(collisions) + " new name(s) at or below the burn bound; ";
            }
            return out.empty() ? std::string("clean") : out;
        }
    }
}
