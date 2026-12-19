#ifndef _EDGE_LIGHTING_GL_CONTEXT_H_
#define _EDGE_LIGHTING_GL_CONTEXT_H_

#include <atomic>
#include <cstdint>

namespace EdgeLighting
{
    /// Which GL context the library's objects belong to, as a number.
    ///
    /// A GL object name is only meaningful in the context that made it. When a
    /// host's context is lost, or destroyed and recreated, every name the
    /// library holds is dead, and worse than dead: a name is a small integer
    /// the NEW context hands out again, so a @c glDelete on an old name would
    /// delete a live object of the new context that happens to reuse the
    /// number. The rule the render kit follows is therefore "never make a GL
    /// call on a name from a past context, not even to delete it", and this
    /// counter is how every wrapper knows which names are past: it records the
    /// generation it made a name in, and a name from an older one is forgotten,
    /// not deleted, whatever the owner does (destructor, Release, Resize,
    /// move-assignment). Nothing has to remember to call anything for that to
    /// hold, which is the point of a counter over a per-member release list.
    ///
    /// The generation moves on @ref Lost and only there; the effect's
    /// @c OnContextLost calls it.
    ///
    /// @par Limit: process-global
    /// There is ONE generation for the whole process, not one per effect or per
    /// context. A host running several effects on several contexts that loses
    /// ONE of them must treat them all as lost (every effect calls
    /// @c OnContextLost / @c OnContextRestored), because the library cannot tell
    /// which context a name came from, only which side of the last loss it was
    /// made on. A name made after the loss, in any context, is live.
    ///
    /// @par Ordering
    /// @ref Lost must come BEFORE any GL object is created in the new context,
    /// and must happen-before the GL thread's next library call. A name made
    /// first is stamped with the old generation, so the later @ref Lost
    /// declares it stale: it is forgotten, never deleted, and so leaked.
    ///
    /// @par One counter per binary
    /// The static library and @c libedge-lighting-c.dylib each carry their own
    /// copy of this counter (symbols are hidden), so a loss declared through
    /// one is invisible to the other's objects. An effect is told through the
    /// binary it was made in.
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
