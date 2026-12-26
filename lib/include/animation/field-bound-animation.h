#ifndef _EDGE_LIGHTING_FIELD_BOUND_ANIMATION_H_
#define _EDGE_LIGHTING_FIELD_BOUND_ANIMATION_H_

#include "animation/animation.h"
#include "animation/channel-compose.h"
#include "animation/modulator.h"
#include "config/config-fields.h"
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace EdgeLighting
{
    /// @brief An animation that binds modulators to CHANNELS of the field table,
    ///        all phase-locked on its one elapsed time.
    ///
    /// A channel is one float of a @ref Config "Config": a FLOAT leaf of the table
    /// (config/config-fields.h), or one component of a VEC2 / VEC3 / VEC4 leaf, at
    /// the element a @ref FieldIndex names. @ref Bind is the one call for every
    /// animatable value; bool, int, uint, enum and read-only leaves are refused.
    ///
    /// Addressing:
    ///   - a field under the neon rects writes the animation's
    ///     @ref GetNeonTarget rect, never @c index.rect;
    ///   - ARCS, SEGMENTS and their stop lists take the light's stable id in
    ///     @c index.item (Arc::id, SegmentBoost::id), so an erase or a reorder
    ///     cannot move a binding to another light; a lamp takes its slot;
    ///   - SHAPES take the shape's id, 0 meaning the shape the target rect is
    ///     drawn on; the id is resolved when the channel is keyed, so both routes
    ///     to one shape are one channel.
    /// A missing element writes nothing (logged once) and is written once it
    /// appears. @ref RequireElements and @ref RequireLight make the animation grow
    /// a collection first, never shrinking it or touching an existing element;
    /// a required collection is snapshotted and restored whole by a standalone
    /// RESTORE. The recipes of animation/animation-recipes.h are built from these.
    ///
    /// Each binding has a @ref ComposeMode "ComposeMode": OVERRIDE writes at once
    /// (last writer wins), ADD and MULTIPLY are resolved after every animation as
    /// (v + sum(ADD)) * product(MULTIPLY). For independent rates use separate
    /// animations in an @ref AnimationGroup.
    ///
    /// @code
    ///     auto pulse = std::make_shared<Oscillator>(1.0f, 0.4f, 1.0f);
    ///     FieldBoundAnimation breathing(FieldId::NEON_RECT_INTENSITY, pulse);
    ///     breathing.Bind(FieldId::NEON_RECT_GLOW_RADIUS,
    ///                    std::make_shared<Remap>(pulse, 3.0f, 20.0f));
    ///
    ///     FieldIndex seg;
    ///     seg.item = 1; // the segment with id 1
    ///     breathing.Bind(FieldId::NEON_RECT_SEGMENT_POSITION, seg, lead);
    ///
    ///     FieldIndex stop = seg;
    ///     stop.stop = 0; // red, component 0, of that segment's first stop
    ///     breathing.Bind(FieldId::NEON_RECT_SEGMENT_STOP_COLOR, stop, 0, pulse);
    ///
    ///     FieldIndex lamp;
    ///     lamp.item = 1; // lamp slot 1, its angle ridden on what else moves it
    ///     breathing.Bind(FieldId::SPOTLIGHT_LAMP_ANGLE, lamp, 0, wobble, ComposeMode::ADD);
    ///     breathing.Play();
    /// @endcode
    class FieldBoundAnimation : public Animation
    {
    public:
        /// @brief One accepted binding: a channel, the modulator that drives it
        ///        and how the value combines (see @ref Bind).
        typedef struct FieldBinding
        {
            FieldId field;
            FieldIndex index;
            int component;
            ModulatorPtr modulator;
            ComposeMode mode;
            /// The table row of @c field, resolved once at Bind (static storage).
            const FieldDescriptor *descriptor;
            /// Set once a write found no element, so a pool a host shrank under
            /// this binding logs once rather than every frame; cleared when the
            /// binding writes again. Not part of the binding's identity.
            mutable bool missingLogged = false;
            /// Set once an ADD / MULTIPLY term was non-finite (and dropped), so
            /// a modulator that stays NaN logs once, not every frame.
            mutable bool nonFiniteLogged = false;
        } FieldBinding;

        // --- Construction ------------------------------------------------

        /// @brief Zero-binding animation. Extend via @ref Bind.
        /// @param duration Length of one cycle in seconds; 0 = modulator owns
        ///                 its own periodicity (matches @ref Animation base).
        /// @param mode     LOOP (default) or ONE_SHOT.
        explicit FieldBoundAnimation(float duration = 0.0f,
                                     PlaybackMode mode = PlaybackMode::LOOP)
        {
            SetDuration(duration);
            SetPlaybackMode(mode);
        }

        /// @brief One-binding convenience constructor (an OVERRIDE of a scalar
        ///        leaf that is not in a collection, or of element 0).
        FieldBoundAnimation(FieldId field,
                            ModulatorPtr modulator,
                            float duration = 0.0f,
                            PlaybackMode mode = PlaybackMode::LOOP)
            : FieldBoundAnimation(duration, mode)
        {
            Bind(field, std::move(modulator));
        }

        // --- Binding -----------------------------------------------------

        /// @brief Drive channel (@p field, @p index, @p component) with @p modulator.
        /// @param field     A FLOAT leaf, or a VEC2 / VEC3 / VEC4 leaf.
        /// @param index     The element, for a field in a collection: @c item for
        ///                  an arc or segment (its stable id, NOT its slot: the
        ///                  binding follows the light across a reorder or an erase;
        ///                  a missing id is a logged-once apply-time no-op), a
        ///                  lamp (its slot);
        ///                  the stops of an arc or segment take that light's id too;
        ///                  a shape: its id (never negative), 0 = the shape of the neon
        ///                  target rect (nothing when there is no such rect);
        ///                  @c stop for a colour stop. @c rect is ignored (the
        ///                  animation's neon target decides).
        /// @param component 0 for a FLOAT; 0..n-1 for a vector of n components.
        /// @param modulator Evaluated at the animation's elapsed time. Shared
        ///                  modulators drive several channels from one signal.
        /// @param mode      How the value combines with what is already there.
        /// @return true if the binding was accepted. A refusal (an unknown
        ///         field, a type that is not float, a read-only leaf, a component
        ///         past the vector, a null modulator, a bad mode) is logged at
        ///         ERROR and changes nothing: it is never applied.
        /// @note Bindings are evaluated in the order they were added. Binding the
        ///       same channel twice is allowed (OVERRIDE: the later one wins;
        ///       ADD / MULTIPLY: both contribute).
        bool Bind(FieldId field, const FieldIndex &index, int component,
                  ModulatorPtr modulator, ComposeMode mode = ComposeMode::OVERRIDE);

        /// @brief Bind component 0 of element @p index.
        bool Bind(FieldId field, const FieldIndex &index, ModulatorPtr modulator,
                  ComposeMode mode = ComposeMode::OVERRIDE)
        {
            return Bind(field, index, 0, std::move(modulator), mode);
        }

        /// @brief Bind a leaf that needs no index (a neon scalar of the target
        ///        rect, a lens-flare scalar), component 0.
        bool Bind(FieldId field, ModulatorPtr modulator, ComposeMode mode = ComposeMode::OVERRIDE)
        {
            return Bind(field, FieldIndex(), 0, std::move(modulator), mode);
        }

        /// @brief One write applied to each element a requirement adds: field
        ///        @c field (of the required collection), @c component, @c value.
        typedef struct SeedValue
        {
            FieldId field;
            int component;
            float value;
        } SeedValue;

        /// @brief Require @p collection to hold at least @p minCount elements
        ///        whenever this animation applies (see the class note).
        /// @param collection RECT_STOPS, ARC_STOPS, SEGMENT_STOPS or LAMPS: the
        ///                   vectors an animation may grow by count. ARCS and
        ///                   SEGMENTS are refused (use RequireLight: a count
        ///                   names whichever light sits at a slot), as is the
        ///                   rect group.
        /// @param parent     @c item names the arc / segment whose stops a
        ///                   *_STOPS collection is; nothing else is read (the
        ///                   rect is the animation's neon target).
        /// @param seed       Applied to each element this call adds, after the
        ///                   collection's default element; each field must belong
        ///                   to @p collection and be a float or a vector leaf.
        /// @return false (logged at ERROR, nothing changed) for a refused
        ///         collection, a negative count or a bad seed. A grow past the
        ///         collection's cap writes nothing at apply time (the first logs
        ///         once); a parent that is not there (a rect past the group) writes
        ///         nothing, silently.
        bool RequireElements(FieldCollection collection, const FieldIndex &parent,
                             int minCount, std::vector<SeedValue> seed = {});

        /// @brief Require the light with @p id to exist in the target rect's
        ///        ARCS or SEGMENTS whenever this animation applies.
        /// @details A missing light is appended (the collection's default element
        ///          under the id asked for, then the @p seed writes); a light that
        ///          exists is never touched, so two animations on ids 1 and 2 cannot
        ///          clobber each other and a reorder or an erase moves nothing they
        ///          write. Lights are required by id because a count names whichever
        ///          light sits at that slot (RequireElements refuses them). Like
        ///          RequireElements it snapshots the whole collection for the
        ///          standalone RESTORE and covers the bindings in it.
        /// @return false (logged, nothing changed) for a collection that holds no
        ///         lights, id 0 or an id above INT32_MAX, or a seed that does not fit.
        ///         An append past the cap writes nothing and logs once.
        bool RequireLight(FieldCollection collection, uint32_t id, std::vector<SeedValue> seed = {});

        /// @brief Replace the modulator of binding @p binding (index into
        ///        @ref GetBindings), keeping its channel and mode.
        /// @return false for an index past the bindings or a null modulator.
        bool SetBindingModulator(size_t binding, ModulatorPtr modulator);

        /// @brief Called with (this, new duration) when @ref SetDuration changes
        ///        the duration, so a recipe can rebuild the modulators whose
        ///        shape depends on it (a sine's frequency, an ease's length).
        ///        Not called for the duration set at construction.
        typedef std::function<void(FieldBoundAnimation &, float)> DurationRebuild;
        void SetDurationRebuild(DurationRebuild rebuild) { mDurationRebuild = std::move(rebuild); }

        // --- Introspection -----------------------------------------------

        /// @brief Read-only view of every accepted binding, in the order added.
        const std::vector<FieldBinding> &GetBindings() const { return mBindings; }

        /// @brief Number of accepted bindings.
        size_t GetBindingCount() const { return mBindings.size(); }

        /// @brief Drop every binding, requirement and the duration-rebuild hook
        ///        (leaves state / duration alone).
        void ClearBindings();

        // --- Drive -------------------------------------------------------

        /// @brief Evaluate every binding at @p elapsed and write into @p cfg.
        /// @details The requirements run first (see @ref RequireElements), then
        ///          each OVERRIDE binding writes at once. ADD / MULTIPLY bindings
        ///          are handed to @p composer (the @ref AnimationManager's, passed
        ///          down by @ref Animation::Apply) or, with nullptr, applied to the
        ///          value found, in binding order.
        void ApplyAt(Config &cfg, double elapsed, ChannelComposer *composer) const override;

        // --- RESTORE support ------------------------------------------
        // One saved float per OVERRIDE binding, read at the binding's own
        // channel (a binding inside a required collection saves none: the
        // requirement snapshots the whole vector instead). Call @ref CaptureBaseline BEFORE @ref Play so the snapshot
        // reflects the pre-animation value. Needed only for a STANDALONE Apply
        // (nullptr composer), which writes the snapshot once after the stop; under
        // an AnimationManager the base is rebuilt every frame and a stopped
        // RESTORE animation writes nothing. ADD / MULTIPLY bindings save nothing:
        // after a RESTORE they stop contributing and the value beneath shows.
        void CaptureBaseline(const Config &cfg) override;

    protected:
        void RestoreBaseline(Config &cfg) const override;
        void OnDurationChanged(float duration) override;

    public:
        /// With a duration-rebuild hook installed (every recipe that divides by its
        /// duration - an oscillator's frequency is 1 / duration), the duration must
        /// be positive: 0 would build an infinite frequency and write NaN. Without a
        /// hook 0 is the usual "the modulator owns its period".
        bool AcceptsDuration(float duration) const override
        {
            return Animation::AcceptsDuration(duration) && (!mDurationRebuild || duration > 0.0f);
        }

    private:
        /// A collection this animation grows, and what grows it.
        typedef struct ElementRequirement
        {
            FieldCollection collection;
            FieldIndex parent;
            int minCount;
            std::vector<SeedValue> seed;
            /// For a light requirement (@ref RequireLight): the id required.
            uint32_t id = 0;
            bool byId = false;
            mutable bool failedLogged = false;
        } ElementRequirement;

        bool isCovered(const FieldBinding &binding) const;
        void applyRequirement(Config &cfg, const ElementRequirement &requirement) const;

        /// What CaptureBaseline read for one binding (index-aligned with
        /// @c mBindings at that moment).
        typedef struct SavedChannel
        {
            bool captured = false;
            float value = 0.0f;
            /// The channel the value was read from. RestoreBaseline writes through
            /// THIS key, never one resolved again: a rect's shapeId that changed
            /// since the capture would otherwise send shape A's value to shape B.
            ChannelKey key;
        } SavedChannel;

        std::vector<FieldBinding> mBindings;
        std::vector<SavedChannel> mSaved;
        std::vector<ElementRequirement> mRequirements;
        /// Index-aligned with mRequirements at the last CaptureBaseline: writes
        /// the whole collection back.
        std::vector<std::function<void(Config &)>> mSavedCollections;
        DurationRebuild mDurationRebuild;
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_FIELD_BOUND_ANIMATION_H_
