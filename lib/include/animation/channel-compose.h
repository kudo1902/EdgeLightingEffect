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
    /// binding: it has no place in an ordering.) A term is
    /// keyed by the element it names. For an arc, a segment and the stops under
    /// them that is the light's stable id (@c Arc::id / @c SegmentBoost::id), turned
    /// into a slot when the terms resolve, so a later animation that reorders or
    /// erases lights between the collection and the resolve does not move a term to
    /// another light (a light that went away loses the term). One limit remains for
    /// the collections addressed by INDEX (rect colour stops, lamps, and the stop
    /// index inside a light): the terms land on whatever now sits at that index,
    /// and a vector that SHRINKS past it just loses the term (nothing is written).
    ///
    /// An animation applied outside a manager (@ref Animation::Apply on a Config
    /// directly, as the C ABI's @c el_animation_apply does) has nothing to
    /// collect into: it applies ADD and MULTIPLY at once to the value it finds.
    /// So does one applied with a nullptr composer to any Config (a scratch
    /// copy inside an animation's own ApplyAt, say).
    ///
    /// A composer exists only for a target rebuilt from the base config every
    /// frame (@ref AnimationManager::Apply), so its presence also tells an
    /// animation that the base is the value beneath: a stopped animation whose
    /// end action is RESTORE writes nothing there (OVERRIDE and ADD / MULTIPLY
    /// channels alike) and the base shows through. Standalone (no composer) it
    /// restores its OVERRIDE channels once, at the first Apply after the stop;
    /// an ADD / MULTIPLY channel simply stops contributing.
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
    ///          one channel compare equal. For ARCS / SEGMENTS and their stop
    ///          collections (and SHAPES) @c item is the
    ///          element's stable id, not its slot (see FieldBoundAnimation::Bind);
    ///          the same for SHAPES, where 0 (without a config) also keeps @c rect.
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
    ///        For a SHAPES field @c item is a shape id and 0 means the shape the
    ///        rect @p neonTarget is drawn on; given @p cfg the key is
    ///        CANONICAL - it holds that shape's real id and no rect - so two
    ///        routes to one shape are one channel and a composed term is not
    ///        applied twice. Without @p cfg the route is kept as given.
    ChannelKey MakeChannelKey(const FieldDescriptor &descriptor, const FieldIndex &index,
                              int neonTarget, int component, const Config *cfg = nullptr);

    /// @brief The float @p key names inside @p cfg, or nullptr when the element
    ///        does not exist (a rect, an arc or segment id, a stop or a lamp
    ///        that is not there, or a negative index).
    float *LocateChannel(Config &cfg, const FieldDescriptor &descriptor, const ChannelKey &key);
    const float *LocateChannel(const Config &cfg, const FieldDescriptor &descriptor, const ChannelKey &key);

    /// @brief The ADD and MULTIPLY terms of one frame, per channel.
    /// @details An @ref AnimationManager makes one per Apply (a local, so the
    ///          manager keeps no per-apply state), hands it to every animation's
    ///          @ref Animation::Apply as an explicit parameter and resolves it
    ///          after the last one: see @ref ComposeMode for the formula. A frame
    ///          with no ADD / MULTIPLY term allocates nothing. Nothing is
    ///          ambient: an animation applied with a nullptr composer (a Config
    ///          of its own, a preview) applies ADD / MULTIPLY at once and
    ///          cannot reach another frame's composer.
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
