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
    /// What maps modulator output onto @ref Config fields.
    ///
    /// A @ref Modulator is a pure time -> float; an @ref Animation owns its
    /// modulators, its own play state and elapsed time, and writes into a
    /// @ref Config. Groups run several in parallel.
    ///
    /// @{

    /// How an animation behaves once it finishes one cycle (@ref Animation::GetDuration long).
    /// At duration 0 the modulator owns the period and elapsed runs on; a ONE_SHOT of duration 0
    /// completes on its first Update.
    typedef enum class PlaybackMode
    {
        LOOP,    ///< Elapsed wraps at duration; never completes.
        ONE_SHOT ///< Completes after one cycle and fires @ref Animation::OnComplete.
    } PlaybackMode;

    /// What a STOPPED animation writes (after @ref Animation::Stop or a
    /// one-shot's completion). A never-played animation writes nothing,
    /// whatever its end action.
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

    /// An animation's own play state, independent of other animations and of the effect's
    /// @ref Clock.
    /// STOPPED: initially, and after @ref Animation::Stop or a one-shot's completion (elapsed
    /// kept, clamped to the duration on completion; Apply writes per @ref EndAction once it has
    /// run). PLAYING: Update advances elapsed by dt times the speed. PAUSED: elapsed frozen,
    /// Apply holds the value. @ref Animation::Play from STOPPED restarts at 0. Completion is
    /// STOPPED plus @ref Animation::OnComplete, not a state of its own.
    typedef enum class AnimationState
    {
        STOPPED,
        PLAYING,
        PAUSED
    } AnimationState;

    /// Base class for all animations.
    ///
    /// Two-phase: @ref Update advances elapsed while PLAYING, @ref Apply writes into a
    /// @ref Config - @ref ApplyAt at the current elapsed while PLAYING or PAUSED, per
    /// @ref EndAction while STOPPED. @ref Reset writes the t = 0 value and zeroes elapsed
    /// without changing state. The duration is one cycle; a subclass whose modulators depend
    /// on it rebuilds them in @ref OnDurationChanged. @ref OnComplete fires once when a
    /// ONE_SHOT finishes, @ref OnStateChanged on every transition; a callback may replace
    /// itself or attach and detach animations, since managers and groups walk a snapshot of
    /// their list.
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

        /// Construct a looping animation with duration 0, STOPPED: @ref Apply is a no-op until
        /// @ref Play. To write the t=0 value into a config before that, call @ref Reset once.
        Animation() = default;

        /// Construct a one-shot animation that ends after @p duration seconds.
        explicit Animation(float duration)
            : mMode(PlaybackMode::ONE_SHOT), mDuration(duration) {}

        virtual ~Animation() = default;

        // --- Control -----------------------------------------------------

        /// Enter the @c PLAYING state. From @c STOPPED elapsed restarts at 0; from @c PAUSED it
        /// resumes; from @c PLAYING this is a no-op (no callback).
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

        /// Freeze elapsed; @ref Apply keeps writing it. No-op unless @c PLAYING.
        virtual void Pause()
        {
            if (mState != AnimationState::PLAYING)
            {
                return;
            }
            transitionTo(AnimationState::PAUSED);
        }

        /// Enter the @c STOPPED state; @ref Apply then writes per @ref EndAction. Elapsed is kept
        /// for @ref GetProgress and @c HOLD_CURRENT. No-op if already @c STOPPED.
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

        /// Zero elapsed and write the t=0 value into @p cfg, from any state; the state is
        /// unchanged. The animation counts as never played again, so no @c HOLD_* / RESTORE end
        /// action applies until it is next stopped.
        virtual void Reset(Config &cfg)
        {
            rewind();
            ApplyAt(cfg, 0.0, nullptr);
        }

        // --- Drive -------------------------------------------------------

        /// Advance elapsed by @p dt times @ref GetSpeed while PLAYING; a completed one-shot
        /// goes STOPPED.
        /// @param dt Frame delta in seconds.
        virtual void Update(float dt)
        {
            if (mState != AnimationState::PLAYING)
            {
                return;
            }
            dt = SanitizeFrameDelta(dt);
            mElapsed += static_cast<double>(dt) * static_cast<double>(mSpeed);
            // mDuration is one cycle: LOOP wraps at it, ONE_SHOT completes after it. 0 means
            // the modulator owns its period and elapsed only grows.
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
                // A one-shot of duration 0 ends on its first Update. Decided on the member, not on
                // GetPlaybackMode, so a group - whose own mode is LOOP - is unaffected.
                complete();
            }
        }

        /// Write the current value into @p cfg, applying any ADD / MULTIPLY channel at once
        /// (see @ref Apply with a composer).
        void Apply(Config &cfg) const { Apply(cfg, nullptr); }

        /// Write the current value into @p cfg: @ref ApplyAt at the current elapsed while
        /// PLAYING or PAUSED, per @ref EndAction while STOPPED, nothing if it never played.
        /// @param composer Where ADD / MULTIPLY channels are collected (@ref ChannelComposer),
        ///        or nullptr to apply them at once. It also says what @p cfg is: non-null, a
        ///        frame rebuilt from the base (an @ref AnimationManager's overlay), so a stopped
        ///        RESTORE writes nothing; nullptr, a persistent config, so a stopped RESTORE
        ///        writes its snapshot on the first Apply after the stop only. A caller applying
        ///        to a scratch config passes nullptr, so nothing written there reaches another
        ///        frame's composer.
        /// @note Virtual so @ref AnimationGroup can forward to its children whatever its own
        ///       state.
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

        /// Which neon rect this animation writes: an index into @c Config::neon.rects, default 0.
        /// A target past the group writes nothing until the group grows to it. Read on every
        /// Apply; change it while STOPPED, since a RESTORE snapshot is taken from the rect
        /// targeted at @ref CaptureBaseline. An @ref AnimationGroup forwards it to the children it
        /// holds now; a child added later keeps its own. Layers other than the neon ignore it.
        virtual void SetNeonTarget(int index) { mNeonTarget = index; }
        int GetNeonTarget() const { return mNeonTarget; }

        // --- Composition -------------------------------------------------

        /// Whether this animation is @p target or holds it, at any depth, so
        /// @ref AnimationGroup::Add can refuse a loop. An animation that holds others overrides
        /// this to ask each of them.
        virtual bool Reaches(const Animation *target) const { return this == target; }

        // --- Introspection -----------------------------------------------

        AnimationState GetState() const { return mState; }
        /// Seconds of play since @ref Play from Stopped, wrapped at the
        /// duration in LOOP mode - a double, see @c mElapsed.
        double GetElapsed() const { return mElapsed; }
        bool IsPlaying() const { return mState == AnimationState::PLAYING; }
        bool IsPaused() const { return mState == AnimationState::PAUSED; }
        bool IsStopped() const { return mState == AnimationState::STOPPED; }

        /// Overwrite elapsed (scrubbing, testing). Does not change state or fire
        /// @ref OnComplete - the next @ref Update completes a one-shot that is past
        /// @ref GetDuration.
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

        /// Normalised playback position in @c [0, 1]: elapsed / duration. A completed one-shot
        /// reports 1, a stopped one its stop-time position, a never-played one 0.
        /// @returns 0 when @ref GetDuration is 0 (the modulator owns its period).
        float GetProgress() const
        {
            const float d = GetDuration();
            return (d > 0.0f) ? static_cast<float>(mElapsed / static_cast<double>(d)) : 0.0f;
        }

        /// Set the normalised playback position. Like @ref SetElapsed it does not change state.
        /// @param progress Clamped to @c [0, 1].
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
        // Optional label for UI rows and callback logging. Empty by default.

        void SetName(std::string name) { mName = std::move(name); }
        const std::string &GetName() const { return mName; }

        // --- Playback mode / duration / speed ----------------------------

        /// Virtual so @ref AnimationGroup can derive it from its children.
        virtual PlaybackMode GetPlaybackMode() const { return mMode; }

        /// Set the playback mode. Does NOT touch the duration.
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

        /// Length of one cycle in seconds; 0 means the modulator owns its period and elapsed
        /// only grows. Virtual so @ref AnimationGroup can derive it from its children.
        virtual float GetDuration() const { return mDuration; }

        /// Set the duration in seconds; the mode is untouched. A change calls
        /// @ref OnDurationChanged so subclasses can rebuild duration-dependent modulators.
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

        /// Whether @ref SetDuration takes @p duration. The default: finite and
        /// not negative. An animation that divides by its duration refuses 0
        /// too (see FieldBoundAnimation).
        virtual bool AcceptsDuration(float duration) const
        {
            return std::isfinite(duration) && duration >= 0.0f;
        }

        /// Set the playback rate multiplier, 1 = normal. 0 freezes elapsed but the state stays
        /// PLAYING (use @ref Pause to have the state say so). A negative speed counts as 0.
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

        float GetSpeed() const { return mSpeed; }

        // --- End-action policy -------------------------------------------

        /// What to write once stopped, by @ref Stop or by a one-shot completing (see
        /// @ref EndAction).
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

        EndAction GetEndAction() const { return mEndAction; }

        // --- RESTORE snapshot (opt-in per subclass) ----------------------
        // Only the standalone path (Apply with a nullptr composer) uses these: call
        // CaptureBaseline(cfg) BEFORE Play, and the first Apply after a stop calls
        // RestoreBaseline. The base versions do nothing, so a subclass that does
        // not override them makes a standalone RESTORE a no-op; the field-bound
        // recipes capture per channel.

        /// Snapshot the fields RestoreBaseline writes back.
        virtual void CaptureBaseline(const Config & /*cfg*/) {}

        // --- Callbacks (public data) -------------------------------------
        //
        // Fired while the effect updates, for an animation attached to one: attach,
        // detach, play or stop animations from here, but not SetConfig, Render or
        // another structural call on the effect, which it refuses until Update
        // returns. Set a flag and make that call after Update.

        /// Fired once when a @c ONE_SHOT completes its cycle, never for @c LOOP.
        std::function<void()> OnComplete;

        /// Fired on every state transition, the completion edge included.
        std::function<void(AnimationState /*prev*/, AnimationState /*now*/)> OnStateChanged;

    protected:
        /// Subclass hook: write the value at @p elapsed into @p cfg, with no other side effect.
        /// @param elapsed Seconds, a double: unbounded when the duration is 0.
        ///                Hand it to a @ref Modulator as it is, which reduces
        ///                it in double; narrow it only where the animation's
        ///                own duration bounds it.
        /// @param composer See @ref Apply; nullptr applies ADD / MULTIPLY at once.
        virtual void ApplyAt(Config &cfg, double elapsed, ChannelComposer *composer) const = 0;

        /// Whether this animation's own speed, playback mode, end action and duration mean
        /// anything. False for a composite (@ref AnimationGroup): its setters return false and
        /// log.
        virtual bool OwnsPlaybackSettings() const { return true; }

        /// The state half of @ref Reset - elapsed 0 and never played, writing nothing.
        void rewind()
        {
            mElapsed = 0.0;
            mHasRun = false;
        }

        /// Called by @ref SetDuration when the duration changes.
        virtual void OnDurationChanged(float /*newDuration*/) {}

        /// Write the snapshotted fields back. Called once per stop, from a standalone STOPPED
        /// Apply under @c RESTORE; never under an @ref AnimationManager.
        virtual void RestoreBaseline(Config & /*cfg*/) const {}

    private:
        /// One-shot completion, like Stop() but with elapsed clamped to the duration.
        void complete()
        {
            mElapsed = mDuration;
            mHasRun = true;
            mRestorePending = true;
            transitionTo(AnimationState::STOPPED);
            if (OnComplete)
            {
                // A copy, so the callback may clear or replace OnComplete without destroying
                // the callable it is running in.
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
                // A copy, for OnComplete's reason (see complete()).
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

        AnimationState mState = AnimationState::STOPPED;
        /// Seconds of play. A double, as the Clock's time: a duration of 0 is never wrapped,
        /// and a float accumulator loses frame steps after long uptime.
        double mElapsed = 0.0;
        PlaybackMode mMode = PlaybackMode::LOOP;
        float mDuration = 0.0f;
        float mSpeed = 1.0f;
        EndAction mEndAction = EndAction::HOLD_CURRENT;
        bool mHasRun = false; ///< Set by a stop or a completion, cleared by Reset().
        /// A stop whose RESTORE no standalone Apply has written yet. Play() and Reset() need
        /// not clear it: it is read only while STOPPED with mHasRun set, and every route to that
        /// state sets it afresh. It belongs to the animation, not to a target: applied standalone
        /// to two persistent configs, only the first gets the restore. Mutable because Apply is
        /// const; the manager path (non-null composer) never touches it.
        mutable bool mRestorePending = false;
        std::string mName;    ///< Optional label; see SetName / GetName.
    };

    /// Shared owning reference to an Animation.
    using AnimationPtr = std::shared_ptr<Animation>;

    /// @}

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_ANIMATION_H_
