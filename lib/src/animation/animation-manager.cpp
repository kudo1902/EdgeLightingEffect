#include "animation/animation-manager.h"
#include <algorithm>

namespace EdgeLighting
{
    bool AnimationManager::Attach(const AnimationPtr &animation)
    {
        if (!animation || Contains(animation))
        {
            return false;
        }
        if (animation->mOwner.manager)
        {
            LOG_E("AnimationManager::Attach: '%s' is refused, it is attached to another effect or manager (it would run at double speed); detach it there first",
                  animation->GetName().c_str());
            return false;
        }
        mAnimations.push_back(animation);
        animation->mOwner.manager = this;
        return true;
    }

    bool AnimationManager::Detach(const AnimationPtr &animation)
    {
        auto it = std::find(mAnimations.begin(), mAnimations.end(), animation);
        if (it == mAnimations.end())
        {
            return false;
        }
        animation->mOwner.manager = nullptr;
        mAnimations.erase(it);
        return true;
    }

    void AnimationManager::DetachAll()
    {
        for (const AnimationPtr &animation : mAnimations)
        {
            animation->mOwner.manager = nullptr;
        }
        mAnimations.clear();
    }

    bool AnimationManager::Contains(const AnimationPtr &animation) const
    {
        return std::find(mAnimations.begin(), mAnimations.end(), animation) !=
               mAnimations.end();
    }

    void AnimationManager::Update(float dt)
    {
        // A callback calling Update again would overwrite the walk under the
        // loop below.
        if (mInUpdate)
        {
            return;
        }
        dt = SanitizeFrameDelta(dt);
        // Reset even if a callback throws, or every later Update would no-op.
        typedef struct WalkScope
        {
            AnimationManager &manager;
            explicit WalkScope(AnimationManager &m) : manager(m) { manager.mInUpdate = true; }
            ~WalkScope()
            {
                manager.mWalk.clear();
                manager.mInUpdate = false;
            }
        } WalkScope;
        WalkScope scope(*this);

        // Over a snapshot, because the ticks fire the animations' callbacks, and a
        // callback may attach or detach (see the class note). An animation detached
        // earlier in this walk is skipped; one attached during it waits for the
        // next Update.
        mWalk = mAnimations;
        for (const AnimationPtr &a : mWalk)
        {
            if (Contains(a))
            {
                a->Update(dt);
            }
        }
    }

    void AnimationManager::Apply(Config &target) const
    {
        // Layer every animation on top of the incoming base in attach order. The
        // ADD / MULTIPLY writes are collected meanwhile and resolved once, after
        // the last animation, so attach order cannot change them. The composer is a
        // local, so the manager holds no per-apply state.
        ChannelComposer composer;
        for (const AnimationPtr &a : mAnimations)
        {
            a->Apply(target, &composer);
        }
        composer.Resolve(target);
    }

} // namespace EdgeLighting
