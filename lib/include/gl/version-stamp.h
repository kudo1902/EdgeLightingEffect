#ifndef _EDGE_LIGHTING_VERSION_STAMP_H_
#define _EDGE_LIGHTING_VERSION_STAMP_H_

#include "core/gl-context.h"

#include <atomic>
#include <cstdint>

namespace EdgeLighting
{
    /// Identity and content version of ONE resource (a texture, a buffer, a mesh,
    /// the image a pass last drew), so that "has this changed since I last looked"
    /// is a comparison of two small integers rather than a rule someone has to
    /// remember to clear. A pass's reuse key (@ref PassKey) names every input by
    /// its (id, version) pair.
    ///
    /// The id says WHICH resource and is unique among every Stamp the process
    /// ever made, never reused: a resource destroyed and a new one made at the
    /// same address (or with the same GL name) cannot match the old one's key,
    /// which an address or a GL name can - that was how a removed neon rect
    /// stayed in the combined buffer (SharedBuffer::GetId, CombineKey). The
    /// version says WHICH CONTENT, and moves only through @ref Bump.
    ///
    /// Not copyable: a copy would be a second owner of one identity, and one of
    /// the two would then Bump a version the other's keys never see. A move
    /// carries the identity to the new owner, the resource having moved with it
    /// (the GL name goes along); the moved-from object takes a fresh identity,
    /// so a stale holder can never match.
    ///
    /// A context loss (@ref GLContext::Lost) renews EVERY stamp, whatever it
    /// stamps: the next time one is read or bumped it takes a new id, so every
    /// key that named the old one misses. It is done here, once, so no wrapper
    /// has to renew its own and none can forget.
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
