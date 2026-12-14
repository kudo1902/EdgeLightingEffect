#ifndef _EDGE_LIGHTING_PASS_KEY_H_
#define _EDGE_LIGHTING_PASS_KEY_H_

#include "gl/version-stamp.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <vector>

namespace EdgeLighting
{
    /// Every input of one pass, flattened to 32-bit words, so that "did anything
    /// the pass reads move" is one comparison of two keys.
    ///
    /// Compared BYTEWISE and never hashed: a hash collision is a silent stale
    /// frame that no gate reproduces, and a memcmp over a few hundred bytes
    /// costs what hashing them would. Bitwise is stricter than operator== on
    /// floats (-0.0 and 0.0 differ, a NaN equals itself) and a stricter key can
    /// only miss, so it can never reuse what a comparison by value would not.
    ///
    /// The word vector keeps its capacity across @ref Clear, so a key rebuilt
    /// every frame allocates only on the first.
    class PassKey
    {
    public:
        PassKey() = default;

        /// Forget the contents and keep the capacity.
        void Clear() { mWords.clear(); }

        /// Append the bits of @p value, padded with zero bytes to whole words so
        /// two keys built the same way hold the same bytes. @p T must have no
        /// padding of its own (an arithmetic type, an enum, a glm vector or
        /// matrix): padding bytes are indeterminate and would make equal values
        /// compare unequal.
        template <class T>
        void Add(const T &value)
        {
            static_assert(std::is_trivially_copyable<T>::value, "PassKey::Add takes plain data; use the Stamp overload for a resource");
            const size_t words = (sizeof(T) + sizeof(uint32_t) - 1) / sizeof(uint32_t);
            const size_t at = mWords.size();
            mWords.resize(at + words, 0u);
            std::memcpy(mWords.data() + at, &value, sizeof(T));
        }

        /// Append a resource's (id, version).
        void Add(const Stamp &stamp)
        {
            Add(stamp.GetId());
            Add(stamp.GetVersion());
        }

        size_t GetWordCount() const { return mWords.size(); }
        size_t GetCapacity() const { return mWords.capacity(); }
        const uint32_t *GetData() const { return mWords.data(); }

        bool operator==(const PassKey &other) const
        {
            return mWords.size() == other.mWords.size() &&
                   (mWords.empty() ||
                    std::memcmp(mWords.data(), other.mWords.data(), mWords.size() * sizeof(uint32_t)) == 0);
        }
        bool operator!=(const PassKey &other) const { return !(*this == other); }

    private:
        std::vector<uint32_t> mWords;
    };

    /// The key a pass last drew with, and whether the image it drew can be
    /// reused. @c exact exists because a key cannot carry one thing a flag does:
    /// a buffer that holds an APPROXIMATE image (a field composite, within a
    /// level or two of the shading it stands in for) must never be taken for the
    /// exact one, whatever its key says.
    class PassCache
    {
    public:
        /// Whether the image drawn under the last committed key is current for
        /// @p key. @p bypass is the pass's NeonBypass bit: set, nothing is
        /// reused, which is what lets a gate force every pass to redraw.
        bool Hit(const PassKey &key, bool bypass) const
        {
            return !bypass && mValid && mExact && mLast == key;
        }

        /// Record that the pass drew under @p key. Copies into the stored key,
        /// which keeps its capacity, so a frame that commits allocates nothing.
        void Commit(const PassKey &key, bool exact)
        {
            mLast = key;
            mValid = true;
            mExact = exact;
        }

        /// Forget the last draw: the next @ref Hit misses.
        void Invalidate()
        {
            mValid = false;
            mExact = false;
        }

        bool IsValid() const { return mValid; }

    private:
        PassKey mLast;
        bool mValid = false;
        bool mExact = false;
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_PASS_KEY_H_
