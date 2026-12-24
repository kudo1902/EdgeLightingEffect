#ifndef _EDGE_LIGHTING_VERSION_STAMP_H_
#define _EDGE_LIGHTING_VERSION_STAMP_H_

#include "core/gl-context.h"

#include <atomic>
#include <cstdint>

namespace EdgeLighting
{
    /// Identity and content version of ONE resource (a texture, a buffer, a mesh,
    /// the image a pass last drew), so "has it changed" is a comparison of two
    /// integers; a @ref PassKey names each input by its (id, version).
    ///
    /// The id is unique among every Stamp the process made, never reused - unlike
    /// an address or a GL name, which a new resource can share with a destroyed
    /// one. The version moves only through @ref Bump. Move-only: a move carries
    /// the identity and leaves the source a fresh one. A context loss renews
    /// every stamp (a new id on its next use), so every key naming one misses.
    class Stamp
    {
    public:
        Stamp() : mId(NextId()), mGeneration(GLContext::Generation()) {}

        Stamp(const Stamp &) = delete;
        Stamp &operator=(const Stamp &) = delete;

        Stamp(Stamp &&other) noexcept
            : mId(other.mId), mVersion(other.mVersion), mGeneration(other.mGeneration)
        {
            other.mId = NextId();
            other.mVersion = 0;
            other.mGeneration = GLContext::Generation();
        }

        Stamp &operator=(Stamp &&other) noexcept
        {
            if (this != &other)
            {
                mId = other.mId;
                mVersion = other.mVersion;
                mGeneration = other.mGeneration;
                other.mId = NextId();
                other.mVersion = 0;
                other.mGeneration = GLContext::Generation();
            }
            return *this;
        }

        /// Process-unique; see the class comment. Never 0.
        uint64_t GetId() const
        {
            renewIfLost();
            return mId;
        }

        /// Compared for equality only, and only between reads of the same id.
        /// 64 bits so that a wrap back onto a stored value is impossible in
        /// practice (a bump per frame at 60 Hz needs ~10^10 years); a 32-bit
        /// count laps in two years of uptime and a lap landing on a key's stored
        /// version would be a silent stale frame.
        uint64_t GetVersion() const
        {
            renewIfLost();
            return mVersion;
        }

        /// Record that the content changed. Call it where the content is
        /// written (the upload, the draw), never on a read.
        void Bump()
        {
            renewIfLost();
            ++mVersion;
        }

        /// Give the resource a new identity, as a context loss does: every key
        /// that named the old one misses and nothing else is touched.
        void Renew()
        {
            mId = NextId();
            mVersion = 0;
            mGeneration = GLContext::Generation();
        }

    private:
        /// Takes a new identity the first time it is touched after a
        /// @ref GLContext::Lost. Const because a read must see the renewal;
        /// the members are mutable for it. Stamps are single-threaded, like
        /// the GL objects they stamp.
        void renewIfLost() const
        {
            if (mGeneration != GLContext::Generation())
            {
                mId = NextId();
                mVersion = 0;
                mGeneration = GLContext::Generation();
            }
        }

        static uint64_t NextId()
        {
            // Relaxed is enough: the id only has to be unique, and fetch_add is
            // atomic whatever the ordering. It publishes no other memory, so
            // no thread needs to see anything else in the order of the ids.
            static std::atomic<uint64_t> counter{0};
            return counter.fetch_add(1, std::memory_order_relaxed) + 1;
        }

        mutable uint64_t mId;
        mutable uint64_t mVersion = 0;
        mutable uint64_t mGeneration;
    };

    /// What a pass leaves behind when its output is an image in an FBO texture
    /// (the emission table, the gather buffer, the coverage table, the field
    /// buffers): the pass that draws it Bumps the stamp, and a pass that reads
    /// the image names the stamp in its key. The GL texture is not versioned
    /// by the wrapper because only the producer knows when its content changed;
    /// a reallocation is not a change of content for a producer that redraws.
    typedef struct ProducedImage
    {
        Stamp stamp;

        void MarkDrawn() { stamp.Bump(); }
    } ProducedImage;

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_VERSION_STAMP_H_
