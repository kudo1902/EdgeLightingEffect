#ifndef _EDGE_LIGHTING_ANIMATION_MANAGER_H_
#define _EDGE_LIGHTING_ANIMATION_MANAGER_H_

#include "animation/animation.h"
#include "animation/channel-compose.h"
#include "config/config.h"
#include <vector>

namespace EdgeLighting
{
    /// @brief The animations that overlay a @ref Config "Config": a plain list, no
    ///            base
    ///        config and no effect. @ref EdgeLightingEffect embeds one.
    ///
    /// @code
    ///     manager.Update(clockDelta); // tick every animation
    ///     Config active = base;       // a config rebuilt from the base...
    ///     manager.Apply(active);      // ...with every animation layered on it
    /// @endcode
    ///
    /// @ref Apply must be handed a config rebuilt from the base every time: ADD
    /// terms would accumulate on a persistent one, and a stopped RESTORE animation
    /// writes nothing, relying on the base being underneath. Direct writes and
    /// OVERRIDE bindings apply in attach order (last wins); ADD and MULTIPLY are
    /// collected per channel and resolved after the last animation (see
    /// @ref ComposeMode), so attach order cannot change them. An
    /// @ref AnimationGroup attaches as one unit. @ref Update walks a snapshot of
    /// the list, so a callback may attach (advanced from the next Update) or
    /// detach (kept alive until the walk ends); a nested Update is ignored.
    class AnimationManager
    {
    public:
        AnimationManager() = default;
        ~AnimationManager() { DetachAll(); }

        // Not copied: an animation is attached to one manager.
        AnimationManager(const AnimationManager &) = delete;
        AnimationManager &operator=(const AnimationManager &) = delete;

        // --- Attach / detach ---------------------------------------------

        /// @brief Attach a standalone animation.
        /// @details The animation keeps whatever play state it carries - call
        ///          @c anim->Play() to start it.
        /// @return true if it was added. False for null and for one already attached
        ///         here, both ignored, and for one attached to another manager (so to
        ///         another effect), which is logged: each would advance it, and it
        ///         would run at double speed. Detach it there first.
        /// @note Only what is attached is checked: a child of an attached group may
        ///       still be attached on its own, and then advances twice.
        bool Attach(const AnimationPtr &animation);

        /// @brief Detach by shared_ptr identity.
        /// @return true if it was attached and removed.
        bool Detach(const AnimationPtr &animation);

        /// @brief Detach every animation.
        void DetachAll();

        /// @brief True if @p animation is currently attached.
        bool Contains(const AnimationPtr &animation) const;

        /// @brief Number of attached animations.
        size_t GetCount() const { return mAnimations.size(); }

        /// @brief Attached animation at @p index, in attach order.
        /// @note Bounds are the caller's responsibility (see @ref GetCount).
        const AnimationPtr &GetAnimation(size_t index) const
        {
            return mAnimations[index];
        }

        // --- Drive -------------------------------------------------------
        //
        // Mirror the two-phase Animation::Update / Animation::Apply split: one
        // advances time, the other writes the current values into a config.

        /// @brief Advance every attached animation by @p dt (forwards to each
        ///        @ref Animation::Update).
        /// @param dt Time to advance (typically the effect clock's delta, so a
        ///           paused clock freezes every animation).
        /// @note Safe against callbacks that attach or detach - see the class
        ///       note. A nested call, from a callback, does nothing.
        void Update(float dt);

        /// @brief Apply every attached animation onto @p target in attach order
        ///        (forwards to each @ref Animation::Apply), then resolve the
        ///        collected ADD / MULTIPLY terms (see the class note). Stopped
        ///        animations no-op, leaving @p target's field at its incoming
        ///        (base) value.
        void Apply(Config &target) const;

    private:
        std::vector<AnimationPtr> mAnimations;
        /// What @ref Update walks: a copy of @c mAnimations taken as it
        /// starts, so the callbacks it fires can change the list. A member,
        /// copy-assigned, so the per-frame walk reuses its capacity and
        /// allocates nothing; cleared after the walk, so it never keeps a
        /// detached animation alive past the Update that detached it.
        std::vector<AnimationPtr> mWalk;
        /// True while @ref Update walks @c mWalk - a nested Update from a
        /// callback would overwrite it under the walk.
        bool mInUpdate = false;
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_ANIMATION_MANAGER_H_
