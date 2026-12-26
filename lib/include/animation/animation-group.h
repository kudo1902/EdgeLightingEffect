#ifndef _EDGE_LIGHTING_ANIMATION_GROUP_H_
#define _EDGE_LIGHTING_ANIMATION_GROUP_H_

// AnimationGroup: an Animation that holds others and forwards to them.

#include "animation/animation.h"
#include "util/log-util.h"
#include <algorithm>
#include <memory>
#include <vector>

namespace EdgeLighting
{
    /// @addtogroup animations
    /// @{

    /// @brief Animations updated and applied together, in the order added (a
    ///        later child writes over an earlier one).
    /// @details @ref Add and @ref Remove work live. @ref Play, @ref Pause,
    ///          @ref Stop, @ref Reset and @ref CaptureBaseline are broadcast;
    ///          @ref Update and @ref Apply forwarded. The group's state, mode and
    ///          duration are derived from the children (PLAYING if any plays, LOOP
    ///          if any loops, the longest duration, 0 if any loops), so it refuses
    ///          its own speed, playback mode, end action and duration (the setters
    ///          return false and log): set those on the children. Sequence children
    ///          with their own @ref OnComplete.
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
        /// @return false, adding nothing and logging an error, for a null
        ///         @p animation, a child this group already has (it would advance
        ///         twice a frame) or one that holds this group (itself, or a group
        ///         further down): every walk of the children would never end.
        /// @note Only this group's own children are checked. An animation reached
        ///       twice some other way - under two groups, or attached to a manager
        ///       as well - is accepted, and still advances once per path.
        bool Add(AnimationPtr animation)
        {
            if (!animation)
            {
                LOG_E("AnimationGroup::Add: null animation refused");
                return false;
            }
            if (animation->Reaches(this))
            {
                LOG_E("AnimationGroup::Add: animation refused, it contains this group (a loop would never finish updating)");
                return false;
            }
            if (std::find(mAnimations.begin(), mAnimations.end(), animation) != mAnimations.end())
            {
                LOG_E("AnimationGroup::Add: animation refused, it is already a child of this group (it would run at double speed)");
                return false;
            }
            mAnimations.push_back(std::move(animation));
            return true;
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

        bool Reaches(const Animation *target) const override
        {
            return this == target || std::any_of(mAnimations.begin(), mAnimations.end(),
                                                 [target](const AnimationPtr &a) { return a->Reaches(target); });
        }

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
