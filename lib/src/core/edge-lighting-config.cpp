// EdgeLightingEffect: the base config, the active config the animations
// composite over it, and the colour transitions stamped on it (C3).

#include "core/edge-lighting.h"
#include "core/dispatch-scope.h"
#include "animation/animation-manager.h"
#include "config/config-fields.h"
#include "util/color-utils.h"
#include "util/log-util.h"
#include <utility> // std::swap - refreshActiveConfig swaps the composite scratch

namespace EdgeLighting
{

    void EdgeLightingEffect::SetConfig(const Config &config)
    {
        // From a renderer's callback this would swap mActiveConfig under the
        // caller, which holds pointers into it (I121).
        if (refuseWhileDispatching("SetConfig"))
        {
            return;
        }
        healIfStale();
        // The base never holds a cross-fade overlay: it is derived and
        // stamped into the active config, and a host that hands back
        // GetActiveConfig() would otherwise store a stale one that the
        // equality check below then treats as an edit.
        bool hasOverlay = false;
        for (const NeonRectConfig &rect : config.neon.rects)
        {
            hasOverlay = hasOverlay || rect.colorTransition != ColorTransition();
        }
        // The base is always sane (I118): a NaN or out-of-range value is replaced
        // or clamped here, on a copy, so GetConfig() returns what the renderers
        // see. A clean config with no overlay is not copied.
        const bool needsSanitizing = NeedsSanitizing(config);
        // A shape reference to an id no shape has yet would move onto that
        // shape the day a grow hands the id out (I123): it goes to 0 now.
        const bool dangling = HasDanglingShapeReferences(config);
        // A copied shape carries its original's id: the later one gets a new
        // id, and nothing is repointed to it (I130).
        const bool duplicateIds = HasDuplicateShapeIds(config);
        if (hasOverlay || needsSanitizing || dangling || duplicateIds)
        {
            Config stripped = config;
            for (NeonRectConfig &rect : stripped.neon.rects)
            {
                rect.colorTransition = ColorTransition();
            }
            SanitizeConfig(stripped);
            const size_t reassigned = ResolveDuplicateShapeIds(stripped);
            if (reassigned != 0 && !(stripped == mBaseConfig))
            {
                LOG_W("EdgeLightingEffect: SetConfig gave %zu shape(s) a new id, their id being another shape's.",
                      reassigned);
            }
            const size_t repointed = RepointDanglingShapeReferences(stripped);
            // Once per change: a host that sets the same config every frame
            // stores the same repointed copy and says nothing the second time.
            if (repointed != 0 && !(stripped == mBaseConfig))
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

    void EdgeLightingEffect::Attach(const AnimationPtr &a) { mAnimationManager->Attach(a); }
    bool EdgeLightingEffect::Detach(const AnimationPtr &a) { return mAnimationManager->Detach(a); }
    AnimationManager &EdgeLightingEffect::GetAnimationManager() { return *mAnimationManager; }
    const AnimationManager &EdgeLightingEffect::GetAnimationManager() const { return *mAnimationManager; }

    void EdgeLightingEffect::refreshActiveConfig()
    {
        // Copy-ASSIGN into the member scratch, never a local copy-construct
        // - the assignment reuses the vector capacity already in there, so
        // this whole path allocates nothing once it has run a frame. See
        // mScratchConfig for the measurements behind that. Built even with no
        // animation attached, since the cross-fade overlay is stamped into
        // the composite and the base never holds it.
        mScratchConfig = mBaseConfig;
        if (mAnimationManager->GetCount() != 0)
        {
            mAnimationManager->Apply(mScratchConfig);
            // An animation may write a NaN or infinity (a modulator gone bad): never
            // let one reach a renderer. Finite overshoots of a row (a recipe's float
            // rounding, an arc length of 1.0033) pass through, as they always did.
            // The base is clean already, so only an animated frame is walked.
            // Allocates nothing.
            SanitizeConfig(mScratchConfig, SanitizeMode::NON_FINITE_ONLY);
        }
        stampColorTransitions(mScratchConfig);
        if (mScratchConfig == mActiveConfig)
        {
            return;
        }
        // SWAP, not move-assign. A move would leave the scratch holding
        // moved-from (empty) vectors, and the next frame's assignment would
        // then have to allocate all of them again - which is the cost this
        // is here to remove. The swap hands the scratch the buffers the
        // outgoing active config owned: already allocated, already the
        // right size for the config it is about to be handed again.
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
        // Keyed by rect INDEX, as the renderers' instances are: removing rect 1
        // of 3 makes index 1 take rect 2's stops and fade from its old ring,
        // exactly as the instance at that index always did. There are no rect
        // ids to key on.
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
                // while the clock runs and a duration asks for one. Anything
                // else snaps: the first ring, a width change (rings of two
                // lengths cannot be blended), duration 0, and - owner decision
                // D4 - an edit made while the clock is PAUSED, since a paused
                // fade would show no response to a colour pick at all. A fade
                // already in flight when the clock paused stays in flight,
                // frozen where it was (its overlay is untouched below).
                const bool fades = fade.valid && size == fade.size && mClock.IsPlaying() &&
                                   rect.colorTransitionDuration > 0.0f;
                if (fades)
                {
                    // The ring on screen now is the old overlay at the time the
                    // renderers last drew; a fade still in flight there is
                    // CHASED, not restarted (V34).
                    //
                    // The ring DRAWN was evaluated at mLastUpdateClock, so that
                    // is where it is read from; the new fade's start is capped
                    // at the clock now, so a seek back cannot put it in the
                    // future. After a seek back the two differ, and seeding from
                    // the ring at `start` would show a ring nobody saw.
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
                // Also dropped when the clock now stands BEFORE the fade's
                // start (SetTime, Stop, Reset moved it back) with the fade
                // still in flight (I130): left in place it would show the old
                // colours until the clock came round to the start again,
                // replaying a change nobody is making now. An edit made later
                // seeds its own chase from the ring last drawn, as before.

                // Landed: clear it. A landed overlay left in place would show
                // its `from` again whenever the clock goes back before the
                // fade's start (Stop, Reset, SetTime), replaying a colour
                // change nobody made; and it would be evaluated and compared
                // every frame for nothing. Cleared, the ring is `to` exactly -
                // what EvaluateRing returned for the landed fade - so no pixel
                // moves; it costs one OnConfigChanged, on this frame.
                fade.overlay = ColorTransition();
            }
            // Unconditionally, empty included: the composite is rebuilt from
            // the base each refresh and must never carry a stale or host-made overlay.
            rect.colorTransition = fade.overlay;
        }
    }

} // namespace EdgeLighting
