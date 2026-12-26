#ifndef _EDGE_LIGHTING_GL_CONTEXT_H_
#define _EDGE_LIGHTING_GL_CONTEXT_H_

#include <atomic>
#include <cstdint>

namespace EdgeLighting
{
    /// Which GL context the library's objects belong to, as a generation number.
    ///
    /// A name from a past context must never reach GL, not even to be deleted:
    /// the new context hands the same small integers out again, so a delete
    /// would free a live object. Every wrapper records the generation it made a
    /// name in, and forgets (never deletes) one from an older generation, however
    /// its owner lets go of it. The generation moves only on @ref Lost, which the
    /// effect's @c OnContextLost calls.
    ///
    /// @par Limits
    /// One generation per binary carrying the library, not per context: a host
    /// with several effects on several contexts that loses one tells them all.
    /// @ref Lost must come before any GL object is made in the new context; one
    /// made first is declared stale and leaked.
    class GLContext
    {
    public:
        /// The current generation. Starts at 1 and only grows. Relaxed:
        /// it orders no other memory, and the GL calls that use it are made
        /// from the one thread the context is current on.
        static uint64_t Generation() { return counter().load(std::memory_order_relaxed); }

        /// Declare every GL name made so far dead. Makes no GL call, so it is
        /// safe with no context current or a dead one.
        static void Lost() { counter().fetch_add(1, std::memory_order_relaxed); }

    private:
        static std::atomic<uint64_t> &counter()
        {
            static std::atomic<uint64_t> generation{1};
            return generation;
        }
    };

    /// One GL object name together with the generation it was made in.
    ///
    /// The building block every wrapper holds instead of a bare @c GLuint, so a
    /// stale name can never reach GL: @ref Get reads 0 for it, @ref Take never
    /// returns it to be deleted. GL-free (a @c uint32_t is what @c GLuint is on
    /// every target), so the rule is testable without a context.
    class GLName
    {
    public:
        /// The name if it was made in the current generation, else 0 (which GL
        /// treats as "no object" everywhere a name is bound).
        uint32_t Get() const { return IsLive() ? mId : 0; }

        /// A name was made and its generation is current.
        bool IsLive() const { return mId != 0 && mGeneration == GLContext::Generation(); }

        /// A name is held but its context is gone: it must be forgotten, never
        /// used, never deleted.
        bool IsStale() const { return mId != 0 && mGeneration != GLContext::Generation(); }

        /// Record a name just made by @c glGen* / @c glCreate*, in the current
        /// generation. The previous name must already have been @ref Take n.
        void Set(uint32_t id)
        {
            mId = id;
            mGeneration = GLContext::Generation();
        }

        /// Give the name up for deletion and forget it: returns it if it is
        /// live, 0 if there was none or it was stale (nothing to delete - the
        /// context that owned it is gone). Either way the holder is empty.
        uint32_t Take()
        {
            const uint32_t live = Get();
            mId = 0;
            return live;
        }

        /// Forget the name without deleting it (an owner that handed it on).
        void Forget() { mId = 0; }

    private:
        uint32_t mId = 0;
        uint64_t mGeneration = 0;
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_GL_CONTEXT_H_
