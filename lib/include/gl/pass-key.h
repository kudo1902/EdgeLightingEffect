#ifndef _EDGE_LIGHTING_PASS_KEY_H_
#define _EDGE_LIGHTING_PASS_KEY_H_

#include "gl/version-stamp.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <glm/glm.hpp>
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
    /// The word vector keeps its capacity across @ref Clear, so a key that is
    /// RETAINED, cleared and rebuilt to the same length allocates only the
    /// first time. A fresh local PassKey allocates on every build (it grows
    /// by resize from empty): a pass that builds its key every frame keeps a
    /// scratch key and clears it (I125).
    namespace PassKeyDetail
    {
        /// glm's vectors and matrices are tightly packed floats and ints, but
        /// they declare constructors, which std::has_unique_object_representations
        /// does not look through on every standard library; name them.
        template <class T>
        struct IsGlmPlainData : std::false_type
        {
        };
        template <glm::length_t L, class T, glm::qualifier Q>
        struct IsGlmPlainData<glm::vec<L, T, Q>> : std::true_type
        {
        };
        template <glm::length_t C, glm::length_t R, class T, glm::qualifier Q>
        struct IsGlmPlainData<glm::mat<C, R, T, Q>> : std::true_type
        {
        };

        /// Whether the object's bytes are exactly its value, so equal values
        /// have equal bytes. Floating point types are excluded from
        /// has_unique_object_representations (-0.0 and 0.0 are equal and differ),
        /// but that is the point of a bitwise key, so they are allowed outright.
        template <class T>
        struct IsKeyable
            : std::integral_constant<bool, std::is_arithmetic<T>::value || std::is_enum<T>::value ||
                                               std::has_unique_object_representations<T>::value ||
                                               IsGlmPlainData<T>::value>
        {
        };
    } // namespace PassKeyDetail

    class PassKey
    {
    public:
        PassKey() = default;

        /// Forget the contents and keep the capacity.
        void Clear() { mWords.clear(); }

        /// Append the bits of @p value, padded with zero bytes to whole words so
        /// two keys built the same way hold the same bytes. @p T must be a type
        /// whose bytes are its value: an arithmetic type, an enum, a glm vector
        /// or matrix, or any type with unique object representations (no
        /// padding, no pointers to compare by address by accident). Anything else
        /// fails to compile, because padding bytes are indeterminate and would
        /// make equal values compare unequal - a stale-frame bug nothing would
        /// catch.
        template <class T>
        void Add(const T &value)
        {
            static_assert(std::is_trivially_copyable<T>::value,
                          "PassKey::Add takes plain data; use the Stamp overload for a resource");
            static_assert(PassKeyDetail::IsKeyable<T>::value,
                          "PassKey::Add: this type may have padding bytes, which compare unequal for equal values; "
                          "add its members one by one instead");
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
