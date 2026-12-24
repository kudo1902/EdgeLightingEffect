#ifndef _EDGE_LIGHTING_ANIMATION_GROUP_H_
#define _EDGE_LIGHTING_ANIMATION_GROUP_H_

// AnimationGroup: an Animation that holds others and forwards to them. Split
// out of animation.h on 2026-12-24; animation.h holds the Animation base.

#include "animation/animation.h"
#include <memory>
#include <vector>

namespace EdgeLighting
{
    /// @addtogroup animations
    /// @{

    /// @brief Container of animations updated and applied in registration order.
    ///
    /// @details Behaviour:
    /// - @ref Add / @ref Remove work live - children can be added or removed
    ///   while the group's other children keep running.
    /// - @ref Play / @ref Pause / @ref Stop / @ref Reset are broadcast to
    ///   every child (convenience for "control everything at once"); each
    ///   child can also be controlled individually via its own methods.
    /// - @ref Update / @ref Apply are forwarded to every child.
    /// - The group REFUSES its own speed, playback mode, end action and
    ///   duration (@c SetSpeed, @c SetPlaybackMode, @c SetEndAction and
    ///   @c SetDuration return false, change nothing and log an error): the
    ///   latter two derived values below are read from the children, and a
    ///   group-level speed or end action would have to rescale or re-dispatch
    ///   every child, which each child already does for itself. Set them on the
    ///   children. @ref CaptureBaseline, @ref Play, @ref Pause, @ref Stop and
    ///   @ref Reset are broadcast.
    /// - Group state / duration / mode are derived aggregates:
    ///     * Playing if any child is Playing (else Paused > Stopped).
    ///     * Mode is LOOP if any child loops, else ONE_SHOT.
    ///     * Duration is the longest child duration (0 if any child loops).
    ///
    /// Later-added children write their fields on top of earlier ones - the
    /// natural "base → modulation" layering.  Prefer @ref OnComplete on
    /// individual children for sequencing (chain B to fire when A finishes).
    class AnimationGroup : public Animation
    {
    public:
        // --- Construction ------------------------------------------------

        AnimationGroup() = default;

        /// @brief Set this group's target and every current child's (see
        ///        @ref Animation::SetNeonTarget for why it forwards).
        void SetNeonTarget(int index) override
        {
            Animation::SetNeonTarget(index);
            for (const AnimationPtr &child : mAnimations)
            {
                if (child)
                {
                    child->SetNeonTarget(index);
                }
            }
        }

        // --- Composition -------------------------------------------------

        /// @brief Append a child. Added children start in whatever state they
        ///        already carry (typically Stopped - call @c child->Play() or
        ///        @ref Play on the group to start them).
        void Add(AnimationPtr animation)
        {
            if (animation)
            {
                mAnimations.push_back(std::move(animation));
            }
        }

        /// @brief Detach a child (by shared_ptr identity). The child keeps
        ///        running if the caller still holds a reference.
        /// @return true if the child was found and removed.
        bool Remove(const AnimationPtr &animation)
        {
            auto it = std::find(mAnimations.begin(), mAnimations.end(), animation);
            if (it == mAnimations.end())
            {
                return false;
            }
            mAnimations.erase(it);
            return true;
        }

        void Clear() { mAnimations.clear(); }
        bool IsEmpty() const { return mAnimations.empty(); }
        size_t GetSize() const { return mAnimations.size(); }
        const std::vector<AnimationPtr> &GetChildren() const { return mAnimations; }

        // --- Broadcast control ------------------------------------------
        //
        // These override the base's control methods to also fan out to every
        // child. The base's per-animation state still tracks the group's own
        // state (so `IsPlaying()` on the group reflects the last broadcast
        // command), but child states can drift if a child is controlled
        // individually.

        //
        // Each of them, and Update, reaches the children's callbacks
        // (OnStateChanged, OnComplete), which may Add or Remove children - so
        // they walk a snapshot (forEachChild), and skip a child removed
        // earlier in the walk. A child added during one is first reached by
        // the next call.

        void Play() override
        {
            Animation::Play();
            forEachChild([](Animation &a)
                         { a.Play(); });
        }

        void Pause() override
        {
            Animation::Pause();
            forEachChild([](Animation &a)
                         { a.Pause(); });
        }

        void Stop() override
        {
            Animation::Stop();
            forEachChild([](Animation &a)
                         { a.Stop(); });
        }

        void Reset(Config &cfg) override
        {
            Animation::Reset(cfg);
            forEachChild([&cfg](Animation &a)
                         { a.Reset(cfg); });
        }

        // --- Drive -------------------------------------------------------

        /// @note A nested call, from a child's callback, does nothing: it would
        ///       overwrite the walk under the outer one.
        void Update(float dt) override
        {
            if (mInUpdate)
            {
                return;
            }
            dt = SanitizeFrameDelta(dt);
            Animation::Update(dt);
            // The per-frame walk reuses a member snapshot, so it allocates
            // nothing once warm; reset even if a callback throws.
            typedef struct WalkScope
            {
                AnimationGroup &group;
                explicit WalkScope(AnimationGroup &g) : group(g) { group.mInUpdate = true; }
                ~WalkScope()
                {
                    group.mWalk.clear();
                    group.mInUpdate = false;
                }
            } WalkScope;
            WalkScope scope(*this);
            mWalk = mAnimations;
            for (const auto &a : mWalk)
            {
                if (contains(a))
                {
                    a->Update(dt);
                }
            }
        }

        /// @brief Forward Apply to every child unconditionally.
        /// @details Overrides the base Apply's Stopped dispatch: the group's
        ///          own state is a broadcast convenience, not a gate on
        ///          children. A Playing child in a Stopped group must still
        ///          write to config, otherwise Play on the child does
        ///          nothing when the group defaults to Stopped. Each child's
        ///          own Apply performs its own state check.
        using Animation::Apply;
        void Apply(Config &cfg, ChannelComposer *composer) const override
        {
            for (const auto &a : mAnimations)
            {
                a->Apply(cfg, composer);
            }
        }

        /// @brief Forward the snapshot to every child, so a standalone RESTORE
        ///        of a child has one (the group has no baseline of its own).
        void CaptureBaseline(const Config &cfg) override
        {
            forEachChild([&cfg](Animation &a)
                         { a.CaptureBaseline(cfg); });
        }

        // --- Derived introspection --------------------------------------

        PlaybackMode GetPlaybackMode() const override
        {
            for (const auto &a : mAnimations)
            {
                if (a->GetPlaybackMode() == PlaybackMode::LOOP)
                {
                    return PlaybackMode::LOOP;
                }
            }
            return mAnimations.empty() ? PlaybackMode::LOOP : PlaybackMode::ONE_SHOT;
        }

        float GetDuration() const override
        {
            float maxD = 0.0f;
            for (const auto &a : mAnimations)
            {
                if (a->GetPlaybackMode() == PlaybackMode::LOOP)
                {
                    return 0.0f;
                }
                maxD = std::max(maxD, a->GetDuration());
            }
            return maxD;
        }

    protected:
        /// A group's settings are its children's: see the class comment.
        bool OwnsPlaybackSettings() const override { return false; }

        /// @brief Forward Apply to every child in registration order.
        /// @details Each child's @ref Apply performs its own state check
        ///          (Stopped children are handled inside Animation::Apply
        ///          per the child's own end action).
        void ApplyAt(Config &cfg, double /*elapsed*/, ChannelComposer *composer) const override
        {
            for (const auto &a : mAnimations)
            {
                a->Apply(cfg, composer);
            }
        }

    private:
        /// Whether @p animation is still a child.
        bool contains(const AnimationPtr &animation) const
        {
            return std::find(mAnimations.begin(), mAnimations.end(), animation) != mAnimations.end();
        }

        /// @p fn on every child, over a snapshot taken now, skipping one
        /// removed during the walk. For the broadcasts, which are not per
        /// frame, so a local copy is fine.
        template <typename Fn>
        void forEachChild(Fn fn)
        {
            const std::vector<AnimationPtr> walk = mAnimations;
            for (const auto &a : walk)
            {
                if (contains(a))
                {
                    fn(*a);
                }
            }
        }

    private:
        std::vector<AnimationPtr> mAnimations;
        std::vector<AnimationPtr> mWalk; ///< Update's snapshot of mAnimations; empty outside it.
        bool mInUpdate = false;          ///< True while Update walks mWalk.
    };

    /// @}

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_ANIMATION_GROUP_H_
