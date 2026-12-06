#ifndef _EDGE_LIGHTING_FIELD_BOUND_ANIMATION_H_
#define _EDGE_LIGHTING_FIELD_BOUND_ANIMATION_H_

#include "animation/animation.h"
#include "animation/channel-compose.h"
#include "animation/modulator.h"
#include "core/config-fields.h"
#include <utility>
#include <vector>

namespace EdgeLighting
{
    /// @brief Animation whose per-frame behaviour is defined at runtime by
    ///        binding modulators to CHANNELS of the field table.
    ///
    /// A channel is one float of a @ref Config: a FLOAT leaf of the field table
    /// (core/config-fields.h), or one component of a VEC2 / VEC3 / VEC4 leaf,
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
    /// ## The preserved pool is addressed by id
    ///
    /// For the two PRESERVED_* collections @c index.item is the entry's stable
    /// id (SegmentUtils::AcquireSegment), not its slot, exactly as the
    /// AddPreservedSegment* methods this replaces took one: a pool that is
    /// reindexed under a binding must not move it to another light. The id is
    /// looked up at apply time; a missing id is a silent no-op. (B6 of the
    /// redesign plan gives every light a stable id and ends the difference.)
    ///
    /// ## Missing elements
    ///
    /// Nothing is created. A binding whose element does not exist at apply time
    /// (an arc index past the arcs, a stop past the stops, a lamp that is not
    /// there) writes nothing and logs once until it writes again; it starts
    /// writing when the element appears.
    ///
    /// ## Composition
    ///
    /// Each binding has a @ref ComposeMode. OVERRIDE writes the value (the last
    /// writer wins, in attach order, as ever); ADD and MULTIPLY are applied after
    /// every animation has run: @c (v + sum(ADD)) * product(MULTIPLY), see
    /// @ref ComposeMode. Under RESTORE only OVERRIDE channels are restored.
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
        ///                  an arc, segment, preserved segment (its id) or lamp,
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

        // --- Introspection -----------------------------------------------

        /// @brief Read-only view of every accepted binding, in the order added.
        const std::vector<FieldBinding> &GetBindings() const { return mBindings; }

        /// @brief Number of accepted bindings.
        size_t GetBindingCount() const { return mBindings.size(); }

        /// @brief Drop every binding (leaves state / duration alone).
        void ClearBindings();

        // --- Drive -------------------------------------------------------

        /// @brief Evaluate every binding at @p elapsed and write into @p cfg.
        /// @details OVERRIDE bindings write at once. ADD / MULTIPLY bindings are
        ///          handed to the @ref ChannelComposer the enclosing
        ///          @ref AnimationManager::Apply installed, or - with none, as
        ///          when this animation is applied to a Config directly - applied
        ///          to the value found, in binding order.
        void ApplyAt(Config &cfg, double elapsed) const override;

        // --- RESTORE support ------------------------------------------
        // One saved float per OVERRIDE binding, read at the binding's own
        // channel. Call @ref CaptureBaseline BEFORE @ref Play so the snapshot
        // reflects the pre-animation value. ADD / MULTIPLY bindings save nothing:
        // after a RESTORE they stop contributing and the value beneath shows.
        void CaptureBaseline(const Config &cfg) override;

    protected:
        void RestoreBaseline(Config &cfg) const override;

    private:
        /// What CaptureBaseline read for one binding (index-aligned with
        /// @c mBindings at that moment).
        typedef struct SavedChannel
        {
            bool captured = false;
            float value = 0.0f;
        } SavedChannel;

        std::vector<FieldBinding> mBindings;
        std::vector<SavedChannel> mSaved;
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_FIELD_BOUND_ANIMATION_H_
