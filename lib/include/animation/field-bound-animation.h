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
    /// @brief Animation whose per-frame behaviour is defined at runtime by
    ///        binding modulators to CHANNELS of the field table.
    ///
    /// A channel is one float of a @ref Config: a FLOAT leaf of the field table
    /// (config/config-fields.h), or one component of a VEC2 / VEC3 / VEC4 leaf,
    /// at the element a @ref FieldIndex names. There is one binding call,
    /// @ref Bind, for every animatable value in the library - a neon scalar, a
    /// segment's boost, an arc's start, a colour stop's green, a lamp's angle,
    /// a lamp tint's blue - because the table already says what each leaf is
    /// and where it sits (before B5 each kind of value had its own enum and its
    /// own Add* method, a hand-kept mirror of the table).
    ///
    /// Anything that is not a float is refused at @ref Bind: bool, int, uint,
    /// enum and read-only leaves. Animating those would be a step function
    /// disguised as a float, and the table already lets a host set them.
    ///
    /// ## The neon rect
    ///
    /// For a field under the neon rects (every collection but NONE and LAMPS) the
    /// rect is NOT @c index.rect: it is the animation's @ref GetNeonTarget, read
    /// on every Apply. That keeps the rule every animation already had (one rect
    /// per animation, an @ref AnimationGroup forwards its target to its
    /// children) and keeps @c neon-scale-check animation-target meaningful.
    /// @c index.rect is ignored. A rect past the group is a no-op, and the
    /// binding starts writing when the group grows.
    ///
    /// ## Lights are addressed by id
    ///
    /// For ARCS, SEGMENTS and the stop lists under them @c index.item is the
    /// light's stable id (Arc::id, SegmentBoost::id), not its slot: a list that
    /// is reindexed under a binding (an erase, a reorder) must not move it to
    /// another light. The id is looked up at apply time; a missing id is a
    /// logged-once no-op.
    ///
    /// ## Shapes are addressed by id
    ///
    /// For the SHAPES fields (a shape's outline, glow side, enable) @c index.item
    /// is the shape's id (Shape::id), and 0 means the shape the animation's neon
    /// target rect is drawn on (its @c shapeId, or the first shape when that is 0
    /// or dangling). With no rect at the target (past the group, an empty group)
    /// item 0 writes nothing, like every neon binding; a negative item is refused
    /// at Bind. The id is resolved when the
    /// channel is keyed, so a binding with item 0 and one naming that id are ONE
    /// channel: their ADD / MULTIPLY terms compose instead of overwriting. A
    /// missing id is a logged-once no-op.
    ///
    /// ## Missing elements
    ///
    /// Nothing is created. A binding whose element does not exist at apply time
    /// (an arc index past the arcs, a stop past the stops, a lamp that is not
    /// there) writes nothing and logs once until it writes again; it starts
    /// writing when the element appears.
    ///
    /// ## Requiring elements (structural presets)
    ///
    /// An animation that drives "segment 2" or "arc 0" on a config that does not
    /// have one yet can say so with @ref RequireElements (stops, lamps) or
    /// @ref RequireLight (arcs and segments, by id): before the bindings
    /// write, on every apply, the collection is grown to at least N elements (a
    /// new element is the collection's default element, then the @ref SeedValue
    /// writes). It never shrinks a longer vector and never touches an element
    /// that exists. Requirements apply in attach order like any other write, so
    /// two animations that need 2 and 4 segments leave 4, and the second's seed
    /// reaches only the elements it added. A requirement also changes the
    /// standalone RESTORE: it snapshots its collection WHOLE (growth, edits and
    /// all) and restores it whole, where a plain binding saves one float; a
    /// binding inside a required collection is covered by that snapshot and keeps
    /// no float of its own. Under an @ref AnimationManager nothing is snapshotted
    /// or restored: a stopped RESTORE animation writes nothing, so the elements it
    /// grew simply vanish, the base never having had them.
    /// The recipes of animation/animation-recipes.h are built from this.
    ///
    /// ## Composition
    ///
    /// Each binding has a @ref ComposeMode. OVERRIDE writes the value (the last
    /// writer wins, in attach order, as ever); ADD and MULTIPLY are applied after
    /// every animation has run: @c (v + sum(ADD)) * product(MULTIPLY), see
    /// @ref ComposeMode. Under a standalone RESTORE only OVERRIDE channels are restored; under a
    /// manager a stopped RESTORE animation writes nothing at all.
    ///
    /// The shared elapsed / duration / play state phase-locks all bindings - use
    /// this class for "one animation, several fields moving together" (a
    /// heartbeat that pulses intensity + glow + bloom in unison). For
    /// independent parallel animations with different rates, put separate
    /// instances into an @ref AnimationGroup.
    ///
    /// @code
    ///     auto pulse = std::make_shared<Oscillator>(1.0f, 0.4f, 1.0f);
    ///     FieldBoundAnimation breathing(FieldId::NEON_RECT_INTENSITY, pulse);
    ///     breathing.Bind(FieldId::NEON_RECT_GLOW_RADIUS,
    ///                    std::make_shared<Remap>(pulse, 3.0f, 20.0f));
    ///
    ///     // Two travelling segments, phase-locked (segments 0 and 1 must exist):
    ///     auto lead = std::make_shared<Oscillator>(1.0f / 3.0f, 0.0f, 1.0f, 0.0f, Waveform::SAWTOOTH);
    ///     FieldIndex seg0;
    ///     seg0.item = 0;
    ///     breathing.Bind(FieldId::NEON_RECT_SEGMENT_POSITION, seg0, lead);
    ///
    ///     // The red channel (component 0 of the colour) of segment 0's first stop:
    ///     FieldIndex stop0;
    ///     stop0.item = 0;
    ///     stop0.stop = 0;
    ///     breathing.Bind(FieldId::NEON_RECT_SEGMENT_STOP_COLOR, stop0, 0, pulse);
    ///
    ///     // A lamp's angle, ridden on top of whatever else moves it:
    ///     FieldIndex lamp1;
    ///     lamp1.item = 1;
    ///     breathing.Bind(FieldId::SPOTLIGHT_LAMP_ANGLE, lamp1, 0, wobble, ComposeMode::ADD);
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
