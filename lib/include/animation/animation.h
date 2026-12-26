#ifndef _EDGE_LIGHTING_ANIMATION_H_
#define _EDGE_LIGHTING_ANIMATION_H_

#include "animation/clock.h"
#include "config/config.h"
#include "util/log-util.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <utility>

namespace EdgeLighting
{
    class ChannelComposer; // animation/channel-compose.h
    class AnimationManager; // animation/animation-manager.h

    /// @defgroup animations Animations
    /// @brief What maps modulator output onto @ref Config fields.
    ///
    /// A @ref Modulator is a pure time -> float; an @ref Animation owns its
    /// modulators, its own play state and elapsed time, and writes into a
    /// @ref Config. Groups run several in parallel.
    ///
    /// @{

    /// @brief How an animation behaves once it finishes one cycle
    ///        (@ref Animation::GetDuration long): LOOP repeats forever, elapsed
    ///        wrapping at the duration; ONE_SHOT completes and fires
    ///        @ref Animation::OnComplete. At duration 0 the modulator owns the
    ///        period and elapsed runs on (a ONE_SHOT of duration 0 completes on
    ///        its first Update).
    typedef enum class PlaybackMode
    {
        LOOP,    ///< Elapsed wraps at duration; never completes.
        ONE_SHOT ///< Runs for one cycle (= duration) then completes.
    } PlaybackMode;

    /// @brief What a STOPPED animation writes (after @ref Animation::Stop or a
    ///        one-shot's completion). A never-played animation writes nothing,
    ///        whatever its end action.
    /// RESTORE depends on where the animation is applied (@ref Animation::Apply):
    /// under an @ref AnimationManager, whose target is rebuilt from the base each
    /// frame, it writes nothing, so the base - later host edits included - shows
    /// through; applied standalone to a persistent config, the first Apply after
    /// the stop writes the @ref Animation::CaptureBaseline snapshot once.
    typedef enum class EndAction
    {
        HOLD_CURRENT = 0, ///< Field settles at @c ApplyAt(cfg, elapsed-at-stop) - wherever the animation was paused/stopped. (Default.)
        HOLD_END,         ///< Field settles at @c ApplyAt(cfg, mDuration).
        HOLD_START,       ///< Field settles at @c ApplyAt(cfg, 0) - the modulator's t=0 value.
        RESTORE           ///< Field settles at the value beneath: under an AnimationManager nothing is written (the base shows); applied standalone, the @ref Animation::CaptureBaseline snapshot (taken BEFORE Play) is written once on the first Apply after the stop. The snapshot needs a subclass override of @ref Animation::CaptureBaseline / @ref Animation::RestoreBaseline; the base default is a no-op.
    } EndAction;

    /// @brief An animation's own play state, independent of other animations
    ///        and of the effect's @ref Clock.
    /// STOPPED: initially, and after @ref Animation::Stop or a one-shot's
    /// completion (elapsed kept, clamped to the duration on completion; Apply
    /// writes per @ref EndAction once it has run). PLAYING: Update advances
    /// elapsed by dt times the speed. PAUSED: elapsed frozen, Apply holds the
    /// value. @ref Animation::Play from STOPPED restarts at 0. Completion is
    /// STOPPED plus @ref Animation::OnComplete, not a state of its own.
    typedef enum class AnimationState
    {
        STOPPED,
        PLAYING,
        PAUSED
    } AnimationState;

    /// @brief Base class for all animations.
    ///
    /// Two-phase: @ref Update advances elapsed while PLAYING, @ref Apply
    /// writes into a @ref Config - @ref ApplyAt at the current elapsed while
    /// PLAYING or PAUSED, per @ref EndAction while STOPPED. @ref Play, @ref Pause,
    /// @ref Stop move between the states (@ref AnimationState); @ref Reset writes
    /// the t = 0 value and zeroes elapsed without changing state. The duration is
    /// one cycle; a subclass whose modulators depend on it rebuilds them in
    /// @ref OnDurationChanged. @ref OnComplete fires once when a ONE_SHOT
    /// finishes, @ref OnStateChanged on every transition; a callback may replace
    /// itself or attach and detach animations, since managers and groups walk a
    /// snapshot of their list.
    ///
    /// @code
    ///     auto pulse = MakeIntensityPulse(0.5f);
    ///     pulse->Play();
    ///     // per frame:
    ///     pulse->Update(dt);
    ///     pulse->Apply(cfg);
    ///     // chain: when this one-shot completes, start the next
    ///     pulse->OnComplete = [next]() { next->Play(); };
    /// @endcode
    class Animation
    {
    public:
        // --- Construction ------------------------------------------------

        /// @brief Construct a looping animation with duration 0.
        /// @details Initial state is @c STOPPED and @c mHasRun is false, so
        ///          @ref Apply is a no-op until the caller calls @ref Play.
        ///          If you want the modulator's t=0 output baked into the
        ///          config immediately, call @ref Reset once at setup - it
        ///          writes @c ApplyAt(cfg, 0) without changing state.
        Animation() = default;

        /// @brief Construct a one-shot animation that ends after @p duration seconds.
        explicit Animation(float duration)
            : mMode(PlaybackMode::ONE_SHOT), mDuration(duration) {}

        virtual ~Animation() = default;

        // --- Control -----------------------------------------------------

        /// @brief Enter the @c PLAYING state.
        /// @details From @c STOPPED, elapsed is reset to 0 (so a completed
        ///          one-shot restarts from the beginning, and the settled
        ///          HOLD_* state parked at the stop-time value is dropped).
        ///          From @c PAUSED, elapsed continues from its frozen value
        ///          (there is no separate "Resume" method - @c Play from
        ///          @c PAUSED *is* resume). From @c PLAYING, this is a no-op
        ///          (no state change, no callback).
        virtual void Play()
        {
            if (mState == AnimationState::PLAYING)
            {
                return;
            }
            if (mState == AnimationState::STOPPED)
            {
                mElapsed = 0.0;
            }
            transitionTo(AnimationState::PLAYING);
        }

        /// @brief Freeze elapsed at its current value; @ref Apply keeps writing it.
        /// @note Only valid from @c PLAYING; no-op otherwise.
        virtual void Pause()
        {
            if (mState != AnimationState::PLAYING)
            {
                return;
            }
            transitionTo(AnimationState::PAUSED);
        }

        /// @brief Enter the @c STOPPED state; @ref Apply then writes per @ref EndAction.
        /// @details Symmetric with the natural one-shot completion path in
        ///          @ref Update. @c mElapsed is preserved so @ref GetProgress
        ///          and @c HOLD_CURRENT read the stop-time value; @c mHasRun
        ///          is set so subsequent @ref Apply calls honour the end
        ///          action. No-op if already @c STOPPED.
        virtual void Stop()
        {
            if (mState == AnimationState::STOPPED)
            {
                return;
            }
            mHasRun = true;
            mRestorePending = true;
            transitionTo(AnimationState::STOPPED);
        }

        /// @brief Zero elapsed and write the modulator's t=0 value into @p cfg.
        /// @details Works from any state; the state itself is unchanged.
        ///          Use as "rewind while playing" (Playing stays Playing,
        ///          the animation replays from the beginning) or as
        ///          "restore baseline while stopped" (Stopped stays Stopped
        ///          but the config field is put back to the modulator's
        ///          initial output). Clearing @c mHasRun matches the "has
        ///          never played" semantics so any @c HOLD_* / RESTORE end
        ///          action goes dormant until the next real @ref Play.
        virtual void Reset(Config &cfg)
        {
            mElapsed = 0.0;
            mHasRun = false;
            ApplyAt(cfg, 0.0, nullptr);
        }

        // --- Drive -------------------------------------------------------

        /// @brief Advance elapsed by @p dt when Playing; may transition
        ///        Playing -> Stopped for a completed one-shot.
        /// @param dt Frame delta in seconds.
        /// @details No-op when Paused or Stopped (elapsed is frozen).
        ///          Speed is folded in: elapsed accumulates
        ///          @c dt * @ref GetSpeed, in double - see @c mElapsed.
        virtual void Update(float dt)
        {
            if (mState != AnimationState::PLAYING)
            {
                return;
            }
            dt = SanitizeFrameDelta(dt);
            mElapsed += static_cast<double>(dt) * static_cast<double>(mSpeed);
            // Duration semantics: mDuration is the length of ONE animation
            // cycle, uniform across both modes.
            //   LOOP     - wrap mElapsed at mDuration so ApplyAt sees a
            //              periodic signal that resets every cycle.
            //   ONE_SHOT - complete after exactly one cycle, transitioning to
            //              Stopped and firing OnComplete once.
            //   mDuration == 0 opts out: the modulator is expected to own its
            //   own periodicity (e.g. an internal Oscillator with its own
            //   period) and elapsed advances monotonically. All existing
            //   Oscillator-based subclasses fall into this path.
            if (mDuration > 0.0f)
            {
                if (mMode == PlaybackMode::LOOP)
                {
                    mElapsed = std::fmod(mElapsed, static_cast<double>(mDuration));
                }
                else if (mMode == PlaybackMode::ONE_SHOT && mElapsed >= mDuration)
                {
                    complete();
                }
            }
            else if (mMode == PlaybackMode::ONE_SHOT)
            {
                // A one-shot of duration 0 is a cycle of no length: it ends on
                // its first Update. (A LOOP of duration 0 keeps its meaning:
                // the modulator owns the period.) Decided on the member, not
                // on GetPlaybackMode, so a group - whose own mode is LOOP - is
                // unaffected.
                complete();
            }
        }

        /// @brief Write the animation's current value into @p cfg, applying any
        ///        ADD / MULTIPLY channel at once (see @ref Apply with a composer).
        void Apply(Config &cfg) const { Apply(cfg, nullptr); }

        /// @brief Write the animation's current value into @p cfg: @ref ApplyAt at
        ///        the current elapsed while PLAYING or PAUSED, per @ref EndAction
        ///        while STOPPED, nothing if it never played.
        /// @param composer Where the ADD / MULTIPLY channels are collected
        ///        (@ref ChannelComposer), or nullptr to apply them at once. It also
        ///        says what @p cfg is: non-null, a frame rebuilt from the base (an
        ///        @ref AnimationManager's overlay), so a stopped RESTORE writes
        ///        nothing; nullptr, a persistent config, so a stopped RESTORE restores
        ///        its snapshot on the first Apply after the stop and never again. A
        ///        caller applying to a scratch config passes nullptr, so nothing
        ///        written there reaches another frame's composer.
        /// @note Virtual so @ref AnimationGroup can forward to its children (with
        ///       the same composer) whatever its own state.
        virtual void Apply(Config &cfg, ChannelComposer *composer) const
        {
            if (mState != AnimationState::STOPPED)
            {
                ApplyAt(cfg, mElapsed, composer);
                return;
            }
            if (!mHasRun)
            {
                return;
            }
            switch (mEndAction)
            {
            case EndAction::HOLD_CURRENT:
            {
                ApplyAt(cfg, mElapsed, composer);
                return;
            }
            case EndAction::HOLD_END:
            {
                ApplyAt(cfg, mDuration, composer);
                return;
            }
            case EndAction::HOLD_START:
            {
                ApplyAt(cfg, 0.0, composer);
                return;
            }
            case EndAction::RESTORE:
            {
                if (composer != nullptr)
                {
                    return; // overlay rebuilt from the base: the base is the restored value
                }
                if (mRestorePending)
                {
                    mRestorePending = false;
                    RestoreBaseline(cfg);
                }
                return;
            }
            }
        }

        // --- Neon target -------------------------------------------------

        /// @brief Which neon rect this animation writes: an index into
        ///        @c Config::neon.rects, default 0.
        /// Reached through @c Config::GetNeonRect(GetNeonTarget()): a target past
        /// the group writes nothing until the group grows to it. Read on every
        /// Apply; change it while STOPPED, since a RESTORE snapshot is taken from the
        /// rect targeted at @ref CaptureBaseline. An @ref AnimationGroup forwards it
        /// to the children it holds now; a child added later keeps its own. Layers
        /// other than the neon ignore it.
        virtual void SetNeonTarget(int index) { mNeonTarget = index; }
        int GetNeonTarget() const { return mNeonTarget; }

        // --- Composition -------------------------------------------------

        /// @brief Whether this animation is @p target or holds it, at any depth.
        /// @details Lets @ref AnimationGroup::Add refuse a child that would close
        ///          a loop. The default is right for an animation that holds no
        ///          other; one that does overrides it to ask each of them.
        virtual bool Reaches(const Animation *target) const { return this == target; }

        // --- Introspection -----------------------------------------------

        AnimationState GetState() const { return mState; }
        /// Seconds of play since @ref Play from Stopped, wrapped at the
        /// duration in LOOP mode - a double, see @c mElapsed.
        double GetElapsed() const { return mElapsed; }
        bool IsPlaying() const { return mState == AnimationState::PLAYING; }
        bool IsPaused() const { return mState == AnimationState::PAUSED; }
        bool IsStopped() const { return mState == AnimationState::STOPPED; }

        /// @brief Directly overwrite the elapsed accumulator.
        /// @details Normally elapsed is advanced by @ref Update. Explicit
        ///          setting is useful for scrubbing / testing and for
        ///          stateless callers that track elapsed themselves. Does
        ///          NOT change state or trigger @ref OnComplete on its own -
        ///          the next @ref Update tick will complete a one-shot whose
        ///          elapsed has crossed @ref GetDuration.
        /// @param elapsed Seconds; a negative value counts as 0.
        /// @return false, changing nothing and logging, for an @p elapsed that is
        ///         not finite: a looping animation would stay at NaN.
        bool SetElapsed(double elapsed)
        {
            if (!std::isfinite(elapsed))
            {
                LOG_E("Animation::SetElapsed: %f is refused (it must be finite); elapsed kept at %f", elapsed, mElapsed);
                return false;
            }
            mElapsed = std::max(0.0, elapsed);
            return true;
        }

        /// @brief Normalised playback position in @c [0, 1].
        /// @details @c elapsed / @c duration - the reciprocal of a duration
        ///          slider for timeline UIs. Loop mode wraps elapsed at
        ///          duration in @ref Update so a playing looper lives in
        ///          @c [0, 1). A completed one-shot reports 1 (elapsed is
        ///          clamped to duration on completion). An explicitly
        ///          @ref Stop -ped animation reports the stop-time position.
        ///          A never-played animation reports 0.
        /// @returns 0 when @ref GetDuration is 0 - the animation's modulator
        ///          owns its own periodicity and there is no natural
        ///          normalisation.
        float GetProgress() const
        {
            const float d = GetDuration();
            return (d > 0.0f) ? static_cast<float>(mElapsed / static_cast<double>(d)) : 0.0f;
        }

        /// @brief Set the normalised playback position.
        /// @param progress Clamped to @c [0, 1] before scaling; values outside
        ///                 that range are silently pulled in.
        /// @details Same "does not change state" caveat as @ref SetElapsed -
        ///          a @c ONE_SHOT animation set past its end still needs an
        ///          @ref Update tick to fire @ref OnComplete. No-op when
        ///          @ref GetDuration is 0 (modulator owns its periodicity).
        /// @return false, changing nothing, where @ref GetDuration is 0 or
        ///         @p progress is NaN (logged): a one-shot would never complete.
        bool SetProgress(float progress)
        {
            const float d = GetDuration();
            if (d <= 0.0f)
            {
                return false;
            }
            if (std::isnan(progress))
            {
                LOG_E("Animation::SetProgress: NaN is refused; elapsed kept at %f", mElapsed);
                return false;
            }
            mElapsed = static_cast<double>(std::clamp(progress, 0.0f, 1.0f)) * static_cast<double>(d);
            return true;
        }

        // --- Identity ----------------------------------------------------
        //
        // Optional human-readable label - the animation carries it so UI code
        // (row headers) and callback lambdas (OnComplete / OnStateChanged
        // logging) don't need a parallel name vector keyed to attach order.
        // Empty by default; set once at construction and left alone.

        void SetName(std::string name) { mName = std::move(name); }
        const std::string &GetName() const { return mName; }

        // --- Playback mode / duration / speed ----------------------------

        /// @brief Current playback mode (loop vs one-shot).
        /// @note Virtual so composite animations (e.g. @ref AnimationGroup)
        ///       can derive it from their children.
        virtual PlaybackMode GetPlaybackMode() const { return mMode; }

        /// @brief Set the playback mode. Does NOT touch the duration.
        /// @return false, changing nothing and logging an error, on an animation
        ///         that does not own its playback settings (@ref AnimationGroup).
        bool SetPlaybackMode(PlaybackMode mode)
        {
            if (!acceptsPlaybackSetting("SetPlaybackMode"))
            {
                return false;
            }
            mMode = mode;
            return true;
        }

        /// @brief Length of one animation cycle in seconds.
        /// @details In @c LOOP mode, elapsed wraps at this value so the
        ///          modulator sees a periodic signal. In @c ONE_SHOT mode,
        ///          the animation completes after one cycle. A value of 0
        ///          opts out - the modulator owns its own periodicity and
        ///          elapsed advances monotonically. Virtual so composite
        ///          animations can derive it from their children.
        virtual float GetDuration() const { return mDuration; }

        /// @brief Set the wall-clock duration in seconds. Does NOT touch the mode.
        /// @details Triggers @ref OnDurationChanged so subclasses can rebuild
        ///          any duration-dependent internal modulators (e.g. an
        ///          @ref Ease whose visual transition must match the
        ///          completion latch).
        /// @return false, changing nothing and logging an error, when
        ///         @ref AcceptsDuration refuses @p duration (non-finite, negative,
        ///         or a value the animation divides by); true otherwise, including
        ///         when the duration did not change.
        bool SetDuration(float duration)
        {
            if (!OwnsPlaybackSettings())
            {
                acceptsPlaybackSetting("SetDuration");
                return false;
            }
            if (!AcceptsDuration(duration))
            {
                LOG_E("Animation::SetDuration: %f is refused (the animation needs a finite, non-negative duration, and a recipe a positive one); duration kept at %f",
                      static_cast<double>(duration), static_cast<double>(mDuration));
                return false;
            }
            if (duration != mDuration)
            {
                mDuration = duration;
                OnDurationChanged(duration);
            }
            return true;
        }

        /// @brief Whether @ref SetDuration takes @p duration. The default: finite and
        ///        not negative. An animation that divides by its duration refuses 0
        ///        too (see FieldBoundAnimation).
        virtual bool AcceptsDuration(float duration) const
        {
            return std::isfinite(duration) && duration >= 0.0f;
        }

        /// @brief Set the playback rate multiplier.
        /// @details 1.0 = normal speed (default), 2.0 = double, 0.5 = half.
        ///          Setting it to 0 keeps the animation Playing but freezes
        ///          elapsed accumulation - semantically equivalent to Pause
        ///          for the value, but the state stays Playing. Use
        ///          @ref Pause when you want the state to reflect it. A
        ///          negative speed counts as 0.
        /// @return false, changing nothing, where @ref OwnsPlaybackSettings is
        ///         false or @p speed is not finite (logged): an infinite one would
        ///         leave the elapsed time NaN for good.
        bool SetSpeed(float speed)
        {
            if (!acceptsPlaybackSetting("SetSpeed"))
            {
                return false;
            }
            if (!std::isfinite(speed))
            {
                LOG_E("Animation::SetSpeed: %f is refused (it must be finite); speed kept at %f",
                      static_cast<double>(speed), static_cast<double>(mSpeed));
                return false;
            }
            mSpeed = std::max(0.0f, speed);
            return true;
        }

        /// @brief Current playback rate multiplier. 1.0 = normal.
        float GetSpeed() const { return mSpeed; }

        // --- End-action policy -------------------------------------------

        /// @brief What to do with the target field once the animation stops.
        /// @details See @ref EndAction for the full menu. Symmetric across
        ///          natural one-shot completion and manual @ref Stop - both
        ///          paths route through the same STOPPED-Apply dispatch.
        ///          Takes effect the next frame; the current running value
        ///          is unaffected.
        /// @return false, changing nothing, where @ref OwnsPlaybackSettings is false.
        bool SetEndAction(EndAction action)
        {
            if (!acceptsPlaybackSetting("SetEndAction"))
            {
                return false;
            }
            mEndAction = action;
            return true;
        }

        /// @brief Current end-action policy.
        EndAction GetEndAction() const { return mEndAction; }

        // --- RESTORE snapshot (opt-in per subclass) ----------------------
        // Only the standalone path (Apply with a nullptr composer) uses these: call
        // CaptureBaseline(cfg) BEFORE Play, and the first Apply after a stop calls
        // RestoreBaseline. The base versions do nothing, so a subclass that does
        // not override them makes a standalone RESTORE a no-op; the field-bound
        // recipes capture per channel.

        /// @brief Snapshot whatever fields RestoreBaseline needs, from cfg.
        ///        Base is a no-op; override in subclasses that use RESTORE.
        virtual void CaptureBaseline(const Config & /*cfg*/) {}

        // --- Callbacks (public data) -------------------------------------
        //
        // Fired while the effect updates, for an animation attached to one: attach,
        // detach, play or stop animations from here, but not SetConfig, Render or
        // another structural call on the effect, which it refuses until Update
        // returns. Set a flag and make that call after Update.

        /// @brief Fired exactly once when a @c ONE_SHOT completes its cycle.
        /// @note Never fires for @c LOOP animations. Prefer for the
        ///       common "chain B after A" case.
        std::function<void()> OnComplete;

        /// @brief Fired on every state transition, with (previous, current).
        /// @note Lets UI code observe all state changes (including the
        ///       auto Playing -> Stopped edge that also fires OnComplete)
        ///       with a single callback.
        std::function<void(AnimationState /*prev*/, AnimationState /*now*/)> OnStateChanged;

    protected:
        /// @brief Subclass hook - write the modulators' value at @p elapsed into @p cfg.
        /// @details @ref Apply routes through here for PLAYING / PAUSED and
        ///          for the STOPPED @c HOLD_* dispatches; @ref Reset invokes
        ///          it with @c elapsed = 0. Subclasses should keep this pure
        ///          (no side effects other than writing @p cfg).
        /// @param elapsed Seconds, a double: unbounded when the duration is 0.
        ///                Hand it to a @ref Modulator as it is, which reduces
        ///                it in double; narrow it only where the animation's
        ///                own duration bounds it.
        /// @param composer See @ref Apply; nullptr applies ADD / MULTIPLY at once.
        virtual void ApplyAt(Config &cfg, double elapsed, ChannelComposer *composer) const = 0;

        /// @brief Whether this animation's own speed, playback mode, end action
        ///        and duration mean anything. True for a plain animation; false
        ///        for a composite (@ref AnimationGroup), whose four are derived
        ///        from, or belong to, its children - its setters refuse (return
        ///        false, log once per call) rather than succeed and do nothing.
        virtual bool OwnsPlaybackSettings() const { return true; }

        /// @brief Hook for subclasses to rebuild duration-dependent state.
        /// @details Called by @ref SetDuration when the duration actually
        ///          changes. Default is a no-op.
        virtual void OnDurationChanged(float /*newDuration*/) {}

        /// @brief Write the previously-snapshotted field(s) back into cfg.
        /// @details Called from a standalone STOPPED-Apply (nullptr composer),
        ///          once per stop, when @ref GetEndAction == @c RESTORE. Never
        ///          called under an @ref AnimationManager. Base is a no-op. Protected because only the
        ///          base's own @ref Apply invokes it - subclasses override
        ///          to write their saved field(s) back.
        virtual void RestoreBaseline(Config & /*cfg*/) const {}

    private:
        /// Natural one-shot completion, symmetric with Stop(): clamp the
        /// elapsed overshoot to duration for a clean GetProgress = 1, mark
        /// mHasRun, transition and fire OnComplete once. Which value
        /// STOPPED-Apply writes is decided by mEndAction, not by mElapsed.
        void complete()
        {
            mElapsed = mDuration;
            mHasRun = true;
            mRestorePending = true;
            transitionTo(AnimationState::STOPPED);
            if (OnComplete)
            {
                // A copy, so the callback may clear or replace OnComplete - a C
                // host unregistering itself, say - without destroying the
                // callable it is running in.
                const std::function<void()> onComplete = OnComplete;
                onComplete();
            }
        }

        /// True when the setter @p what applies; else logs and returns false.
        bool acceptsPlaybackSetting(const char *what) const
        {
            if (OwnsPlaybackSettings())
            {
                return true;
            }
            LOG_E("Animation::%s: refused - an AnimationGroup has no speed, playback mode, end action or duration of its own; set it on the children", what);
            return false;
        }

        void transitionTo(AnimationState next)
        {
            AnimationState prev = mState;
            if (prev == next)
            {
                return;
            }
            mState = next;
            if (OnStateChanged)
            {
                // A copy, for OnComplete's reason (see Update).
                const std::function<void(AnimationState, AnimationState)> onStateChanged = OnStateChanged;
                onStateChanged(prev, next);
            }
        }

    private:
        friend class AnimationManager; // sets mOwner

        /// The manager an animation is attached to. It stays with the object: a copy
        /// is attached to nothing, and an assignment moves no attachment.
        typedef struct OwnerRef
        {
            const AnimationManager *manager = nullptr;
            OwnerRef() = default;
            OwnerRef(const OwnerRef &) {}
            OwnerRef &operator=(const OwnerRef &) { return *this; }
        } OwnerRef;

        OwnerRef mOwner;
        int mNeonTarget = 0; ///< see SetNeonTarget

        // Default state is STOPPED - a newly-constructed animation does
        // nothing on Apply (mHasRun is false too) until the caller
        // explicitly Play()s it. Callers that want the modulator's t=0
        // baseline written into the config (typical "seed the field so a
        // Stopped animation still shows its initial value") should call
        // @ref Reset(cfg) once at setup - that triggers @c ApplyAt(cfg, 0)
        // without changing state.
        AnimationState mState = AnimationState::STOPPED;
        /// Seconds of play. A DOUBLE, for the reason the Clock's time is one:
        /// LOOP mode wraps it at the duration, but a duration of 0 - the
        /// modulator owns its periodicity, FieldBoundAnimation's default - is
        /// never wrapped, and a float accumulator then advanced 10 s of 60 fps
        /// frames by 9.375 s after a day of uptime, 18.75 s after six, and not
        /// at all past 2^19 s (~6.07 days).
        double mElapsed = 0.0;
        PlaybackMode mMode = PlaybackMode::LOOP;
        float mDuration = 0.0f;
        float mSpeed = 1.0f;
        EndAction mEndAction = EndAction::HOLD_CURRENT;
        bool mHasRun = false; ///< True once the animation has advanced past Play at least once.
        /// A stop (Stop() or natural one-shot completion) whose RESTORE has not yet
        /// been written by a standalone Apply. Play() and Reset() need not clear it:
        /// it is read only while STOPPED with mHasRun set, and every route to that
        /// state sets it afresh.
        /// The pending restore belongs to the animation, not to a target: applied
        /// standalone to two persistent configs, only the first gets the restore. Mutable: Apply is const. Only the
        /// standalone path (nullptr composer) reads or clears it; the manager path
        /// never touches it, so concurrent manager applies stay mutation-free.
        mutable bool mRestorePending = false;
        std::string mName;    ///< Optional label; see SetName / GetName.
    };

    /// @brief Shared owning reference to an Animation.
    using AnimationPtr = std::shared_ptr<Animation>;

    /// @}

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_ANIMATION_H_
