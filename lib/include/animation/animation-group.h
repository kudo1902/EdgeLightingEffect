#ifndef _EDGE_LIGHTING_ANIMATION_GROUP_H_
#define _EDGE_LIGHTING_ANIMATION_GROUP_H_

#include "animation/animation.h"
#include "util/log-util.h"
#include <algorithm>
#include <memory>
#include <vector>

namespace EdgeLighting
{
    /// @addtogroup animations
    /// @{

    /// Animations updated and applied together, in the order added (a later child writes over
    /// an earlier one). @ref Play, @ref Pause, @ref Stop, @ref Reset and @ref CaptureBaseline
    /// are broadcast; @ref Update and @ref Apply forwarded. The group's state, mode and
    /// duration are derived from the children (PLAYING if any plays, LOOP if any loops, the
    /// longest duration, 0 if any loops), so it refuses its own speed, playback mode, end
    /// action and duration (the setters return false and log): set those on the children.
    /// Sequence children with their own @ref OnComplete.
    class AnimationGroup : public Animation
    {
    public:
        // --- Construction ------------------------------------------------

        AnimationGroup() = default;

        /// Sets every current child's target too.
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

        /// Append a child, in whatever play state it has.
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

        /// Detach a child (by shared_ptr identity).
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
        // Each also fans out to every child. The group's own state is the last command
        // broadcast; a child controlled individually can drift from it.

        //
        // Each of them, and Update, reaches the children's callbacks, which may Add or
        // Remove children - so they walk a snapshot and skip a child removed earlier in
        // the walk. A child added during one is first reached by the next call.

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
            // Not Animation::Reset, which would write every child a second time.
            rewind();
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
            // A member snapshot, so the per-frame walk allocates nothing once warm; reset
            // even if a callback throws.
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

        /// Forward Apply to every child, whatever the group's state: a child played on its
        /// own must still write. Each child's Apply checks its own state.
        using Animation::Apply;
        void Apply(Config &cfg, ChannelComposer *composer) const override
        {
            for (const auto &a : mAnimations)
            {
                a->Apply(cfg, composer);
            }
        }

        /// Forward the snapshot to every child, so a standalone RESTORE
        /// of a child has one (the group has no baseline of its own).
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

        /// Forward Apply to every child, in the order added.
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
