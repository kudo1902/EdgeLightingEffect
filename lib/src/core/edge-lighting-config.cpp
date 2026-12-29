// EdgeLightingEffect: the base config, the active config the animations composite
// over it, and the colour transitions stamped on it.

#include "core/edge-lighting.h"
#include "core/dispatch-scope.h"
#include "animation/animation-manager.h"
#include "config/config-fields.h"
#include "util/color-utils.h"
#include "util/log-util.h"
#include <algorithm>
#include <utility> // std::swap - refreshActiveConfig swaps the composite scratch

namespace EdgeLighting
{
    namespace
    {
        /// Floor every shape's width and height at 0. An animated size may pass it (an
        /// ease that overshoots while it shrinks a shape), and no layer can draw a
        /// negative one: the neon's perimeter would reach its floor, and the coverage
        /// bake would loop once per lap of a straight measured in it.
        void floorShapeSizes(Config &config)
        {
            for (Shape &shape : config.shapes)
            {
                shape.geometry.width = std::max(shape.geometry.width, 0.0f);
                shape.geometry.height = std::max(shape.geometry.height, 0.0f);
            }
        }
    } // namespace

    void EdgeLightingEffect::SetConfig(const Config &config)
    {
        // From a renderer's callback this would swap mActiveConfig under the
        // caller, which holds pointers into it.
        if (refuseWhileDispatching("SetConfig"))
        {
            return;
        }
        healIfStale();
        // The base never holds a cross-fade overlay: it is derived, and a host that
        // hands back GetActiveConfig() would otherwise store a stale one.
        bool hasOverlay = false;
        for (const NeonRectConfig &rect : config.neon.rects)
        {
            hasOverlay = hasOverlay || rect.colorTransition != ColorTransition();
        }
        // The base is always sane: a NaN or out-of-range value is replaced or
        // clamped here, on a copy, so GetConfig() returns what the renderers see.
        const bool needsSanitizing = NeedsSanitizing(config);
        // A shape reference to an id no shape has yet would move onto that shape
        // the day a grow hands the id out: it goes to 0 now.
        const bool dangling = HasDanglingShapeReferences(config);
        // A copied shape carries its original's id: the later one gets a new id,
        // and nothing is repointed to it.
        const bool duplicateIds = HasDuplicateShapeIds(config);
        if (hasOverlay || needsSanitizing || dangling || duplicateIds)
        {
            Config stripped = config;
            for (NeonRectConfig &rect : stripped.neon.rects)
            {
                rect.colorTransition = ColorTransition();
            }
            SanitizeConfig(stripped);
            // References first: a copy's fresh id may be the one a dangling reference
            // names, which would then move onto the copy.
            const size_t repointed = RepointDanglingShapeReferences(stripped);
            const size_t reassigned = ResolveDuplicateShapeIds(stripped);
            // Once per change, so compared after both: a host that sets the same config
            // every frame stores the same repaired copy and says nothing the second time.
            const bool changed = !(stripped == mBaseConfig);
            if (reassigned != 0 && changed)
            {
                LOG_W("EdgeLightingEffect: SetConfig gave %zu shape(s) a new id, their id being another shape's.",
                      reassigned);
            }
            if (repointed != 0 && changed)
            {
                LOG_W("EdgeLightingEffect: SetConfig repointed %zu shape reference(s) naming an id no shape has to 0 "
                      "(the first shape).",
                      repointed);
            }
            setBaseConfig(stripped);
            return;
        }
        setBaseConfig(config);
    }

    void EdgeLightingEffect::setBaseConfig(const Config &config)
    {
        if (config == mBaseConfig)
        {
            return;
        }
        mBaseConfig = config;
        refreshActiveConfig();
    }

    const Config &EdgeLightingEffect::GetConfig() const { return mBaseConfig; }
    const Config &EdgeLightingEffect::GetActiveConfig() const { return mActiveConfig; }

    bool EdgeLightingEffect::Attach(const AnimationPtr &a) { return mAnimationManager->Attach(a); }
    bool EdgeLightingEffect::Detach(const AnimationPtr &a) { return mAnimationManager->Detach(a); }
    AnimationManager &EdgeLightingEffect::GetAnimationManager() { return *mAnimationManager; }
    const AnimationManager &EdgeLightingEffect::GetAnimationManager() const { return *mAnimationManager; }

    void EdgeLightingEffect::refreshActiveConfig()
    {
        // Copy-ASSIGN into the member scratch, never a local copy-construct: it
        // reuses the vectors' capacity, so this path allocates nothing once warm.
        // Built even with no animation attached, since the cross-fade overlay is
        // stamped into the composite.
        mScratchConfig = mBaseConfig;
        if (mAnimationManager->GetCount() != 0)
        {
            mAnimationManager->Apply(mScratchConfig);
            // An animation may write a NaN or infinity: never let one reach a
            // renderer. Finite overshoots of a row (a recipe's float rounding) pass
            // through, except a shape's size below 0. The base is clean already, so
            // only an animated frame is walked.
            SanitizeConfig(mScratchConfig, SanitizeMode::NON_FINITE_ONLY);
            floorShapeSizes(mScratchConfig);
        }
        stampColorTransitions(mScratchConfig);
        if (mScratchConfig == mActiveConfig)
        {
            return;
        }
        // SWAP, not move-assign: a move would leave the scratch with empty vectors
        // to allocate again next frame, where the swap hands it the outgoing
        // config's buffers.
        std::swap(mActiveConfig, mScratchConfig);

        // Lost: the config is kept, the renderers are told at the restore.
        if (mContextLost)
        {
            return;
        }
        DispatchScope dispatch(mDispatchDepth);
        for (auto &renderer : mRenderers)
        {
            renderer->OnConfigChanged(mActiveConfig);
        }
    }

    void EdgeLightingEffect::stampColorTransitions(Config &config)
    {
        std::vector<NeonRectConfig> &rects = config.neon.rects;
        // Keyed by rect INDEX, as the renderers' instances are: removing rect 1 of
        // 3 makes index 1 take rect 2's stops and fade from its old ring.
        mFades.resize(rects.size());
        for (size_t i = 0; i < rects.size(); ++i)
        {
            NeonRectConfig &rect = rects[i];
            RectFade &fade = mFades[i];
            const int size = ColorUtils::ClampRingSize(rect.gradientLutSize);

            // The same triple GradientRingLUT's bake guards on, read from the
            // ACTIVE composite so an animated stop colour is seen as it always was.
            const bool changed = !fade.valid || size != fade.size || rect.blendSpace != fade.space ||
                                 rect.colorStops != fade.stops;
            if (changed)
            {
                std::vector<float> to = ColorUtils::BakeRing(rect.colorStops, rect.blendSpace, size);
                ColorTransition overlay;
                // A fade starts only from a ring that exists at the same width,
                // while the clock runs and a duration asks for one. Anything else
                // snaps: the first ring, a width change, duration 0, and an edit
                // made while the clock is PAUSED, which would otherwise show no
                // response at all. A fade already in flight when the clock paused
                // stays, frozen where it was.
                const bool fades = fade.valid && size == fade.size && mClock.IsPlaying() &&
                                   rect.colorTransitionDuration > 0.0f;
                if (fades)
                {
                    // A fade still in flight is CHASED, not restarted: the new one
                    // starts from the ring on screen, which was evaluated at
                    // mLastUpdateClock. Its start is capped at the clock now, so a
                    // seek back cannot put it in the future.
                    const double start = std::min(mLastUpdateClock, mClock.GetTime());
                    std::vector<float> shown;
                    bool landed = true;
                    if (fade.overlay.Active())
                    {
                        landed = EvaluateRing(fade.overlay, fade.to, mLastUpdateClock, shown);
                    }
                    else
                    {
                        shown = fade.to;
                    }
                    overlay.from = std::move(shown);
                    overlay.startTime = start;
                    overlay.duration = rect.colorTransitionDuration;
                    overlay.chase = !landed;
                }
                fade.stops = rect.colorStops;
                fade.space = rect.blendSpace;
                fade.size = size;
                fade.to = std::move(to);
                fade.overlay = std::move(overlay);
                fade.valid = true;
            }
            else if (fade.overlay.Active() &&
                     (mClock.GetTime() < fade.overlay.startTime ||
                      EvaluateRing(fade.overlay, fade.to, mClock.GetTime(), mFadeScratch)))
            {
                // Also dropped when the clock now stands BEFORE the fade's start
                // (SetTime, Stop, Reset): kept, it would show the old colours until the
                // clock came round to the start again.

                // Landed: clear it, or it would show its `from` again whenever the
                // clock goes back before its start. The ring is then `to` exactly,
                // so no pixel moves.
                fade.overlay = ColorTransition();
            }
            // Unconditionally, empty included: the composite is rebuilt from
            // the base each refresh and must never carry a stale or host-made overlay.
            rect.colorTransition = fade.overlay;
        }
    }

} // namespace EdgeLighting
