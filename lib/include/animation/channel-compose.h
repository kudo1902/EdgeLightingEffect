#ifndef _EDGE_LIGHTING_CHANNEL_COMPOSE_H_
#define _EDGE_LIGHTING_CHANNEL_COMPOSE_H_

#include "core/config-fields.h"

#include <vector>

namespace EdgeLighting
{
    /// @brief How a bound channel combines with the value the config already
    ///        holds (see @ref FieldBoundAnimation::Bind).
    ///
    /// The three modes exist so that two animations moving the same channel have
    /// a defined, predictable result - an overlay the base never had to know
    /// about (a heartbeat riding on top of a breathing pulse) is an ADD or a
    /// MULTIPLY, not a fight over who writes last.
    ///
    /// Composition under an @ref AnimationManager (the formula, B5b):
    ///
    /// @code
    ///     value = (v + sum(ADD values)) * product(MULTIPLY values)
    /// @endcode
    ///
    /// where @c v is the channel's value after every direct write and every
    /// OVERRIDE write, in attach order, as before B5 (the last writer wins). ADD
    /// and MULTIPLY are collected while the manager walks its animations and
    /// applied once, after the last one has run, so they are COMMUTATIVE: attach
    /// order cannot change them. (Float addition is not associative, so the
    /// collected terms are summed and multiplied in ascending order of value:
    /// the same set of finite terms gives the same bits whatever order they
    /// arrived in. A NaN or infinite term is dropped and logged once per
    /// binding: it has no place in an ordering.) One limit: the collected terms
    /// are keyed by element INDEX, so if a later animation reorders a vector
    /// (arcs, segments) between the collection and the resolve, the terms land
    /// on whatever now sits at that index; a vector that SHRINKS past the
    /// index just loses the term (nothing is written).
    ///
    /// An animation applied outside a manager (@ref Animation::Apply on a Config
    /// directly, as the C ABI's @c el_animation_apply does) has nothing to
    /// collect into: it applies ADD and MULTIPLY at once to the value it finds.
    /// So does one applied to a Config other than the manager's own target.
    ///
    /// A stopped animation whose end action is RESTORE restores only its
    /// OVERRIDE channels; an ADD / MULTIPLY channel simply stops contributing
    /// and the value beneath shows.
    typedef enum class ComposeMode
    {
        OVERRIDE = 0, ///< Write the value; the last writer in attach order wins.
        ADD = 1,      ///< Add the value to the channel (after every OVERRIDE).
        MULTIPLY = 2  ///< Multiply the channel by the value (after every ADD).
    } ComposeMode;

    /// Number of ComposeMode values (MULTIPLY is the last).
    constexpr int COMPOSE_MODE_COUNT = static_cast<int>(ComposeMode::MULTIPLY) + 1;

    /// @brief One float in a Config: a field, the elements that address it and,
    ///        for a vector leaf, the component.
    /// @details Indices a field's collection does not read are 0, so two keys of
    ///          one channel compare equal. For the two PRESERVED_* collections
    ///          @c item is the entry's stable id (see FieldBoundAnimation::Bind).
    typedef struct ChannelKey
    {
        FieldId field = FieldId::NEON_ENABLE;
        int rect = 0;
        int item = 0;
        int stop = 0;
        int component = 0;
    } ChannelKey;

    bool operator==(const ChannelKey &a, const ChannelKey &b);

    /// @brief The key of the channel (@p descriptor, @p index, @p component),
    ///        with every index the field's collection does not read zeroed and
    ///        @c rect taken from @p neonTarget for a field under the neon rects.
    ChannelKey MakeChannelKey(const FieldDescriptor &descriptor, const FieldIndex &index,
                              int neonTarget, int component);

    /// @brief The float @p key names inside @p cfg, or nullptr when the element
    ///        does not exist (a rect, arc, segment, stop, lamp or preserved id
    ///        that is not there, or a negative index).
    float *LocateChannel(Config &cfg, const FieldDescriptor &descriptor, const ChannelKey &key);
    const float *LocateChannel(const Config &cfg, const FieldDescriptor &descriptor, const ChannelKey &key);

    /// @brief The ADD and MULTIPLY terms of one frame, per channel.
    /// @details An @ref AnimationManager makes one per Apply (a local, so the
    ///          manager keeps no per-apply state), installs it for the length of
    ///          the Apply (@ref Scope) and resolves it after the last animation:
    ///          see @ref ComposeMode for the formula. A frame with no ADD /
    ///          MULTIPLY term allocates nothing.
    class ChannelComposer
    {
    public:
        /// Forget every term (capacity is kept).
        void Clear();

        /// Record one term of @p mode (ADD or MULTIPLY) for the channel. A
        /// non-finite @p value is dropped: sorting NaNs is not an ordering, and
        /// one NaN term would poison the channel (the caller logs the drop).
        void Accumulate(const ChannelKey &key, ComposeMode mode, float value);

        /// Write (v + sum(ADD)) * product(MULTIPLY) into each collected channel
        /// of @p cfg that still exists (one that vanished since it was
        /// collected is skipped), then forget the terms.
        void Resolve(Config &cfg);

        /// Number of channels with at least one term.
        size_t GetChannelCount() const { return mUsed; }

        /// The composer a write to @p cfg should collect into: the one a live
        /// @ref Scope installed on this thread FOR THAT CONFIG, else nullptr.
        /// The target matters: an animation that applies a field-bound child to
        /// a scratch Config of its own (a preview, a blend) must not leave the
        /// child's ADD in the outer frame's composer, where it would land on the
        /// outer config and never on the scratch one. A write to any other
        /// Config applies at once, as outside a manager.
        /// (B5c, which changes the subclasses' ApplyAt anyway, replaces this
        /// thread-local with an explicit composer parameter.)
        static ChannelComposer *GetActiveFor(const Config &cfg);

        /// Installs @p composer as the thread's active one, for writes to
        /// @p target, for its lifetime and restores the previous one after.
        class Scope
        {
        public:
            Scope(ChannelComposer &composer, const Config &target);
            ~Scope();
            Scope(const Scope &) = delete;
            Scope &operator=(const Scope &) = delete;

        private:
            ChannelComposer *mPreviousComposer;
            const Config *mPreviousTarget;
        };

    private:
        typedef struct Entry
        {
            ChannelKey key;
            std::vector<float> adds;
            std::vector<float> muls;
        } Entry;

        std::vector<Entry> mEntries;
        size_t mUsed = 0;
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_CHANNEL_COMPOSE_H_
