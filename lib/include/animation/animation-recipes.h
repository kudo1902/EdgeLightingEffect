#ifndef _EDGE_LIGHTING_ANIMATION_RECIPES_H_
#define _EDGE_LIGHTING_ANIMATION_RECIPES_H_

#include "animation/easing-function.h"
#include "animation/field-bound-animation.h"
#include "animation/modulator.h"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace EdgeLighting
{
    /// @defgroup animation_recipes Animation recipes
    /// @brief Ready-made animations, as functions that return a configured
    ///        @ref FieldBoundAnimation.
    ///
    /// Before B5c of docs/design/architecture-redesign-plan.md each of these was
    /// an @ref Animation subclass with its own copy of "find the rect, write the
    /// field, snapshot it for RESTORE". They are recipes now: a recipe binds a
    /// modulator to a channel of the field table and, for the ones that grow a
    /// vector, requires the elements (@ref FieldBoundAnimation::RequireElements).
    /// Everything a recipe returns is an ordinary @ref FieldBoundAnimation, so it
    /// can be given more bindings, attached, grouped, targeted at a rect and
    /// composed (ADD / MULTIPLY) like any other.
    ///
    /// Each takes the parameters, with the defaults, of the class it replaced and
    /// renders the same frames bit for bit (`neon-scale-check presets` is the
    /// gate). A recipe that depends on its duration (the sine's frequency, an
    /// ease's length) installs a rebuild hook, so @ref Animation::SetDuration
    /// mid-flight retimes it as it always did.
    ///
    /// | Replaced class | Recipe |
    /// | -------------- | ------ |
    /// | IntensityPulse, IntensityStrobe | @ref MakeIntensityPulse, @ref MakeIntensityStrobe |
    /// | IntensityFadeIn, IntensityFadeOut | @ref MakeIntensityFadeIn, @ref MakeIntensityFadeOut |
    /// | GlowRadiusBreath, BloomPulse | @ref MakeGlowRadiusBreath, @ref MakeBloomPulse |
    /// | HueRotationReverse, HueRotationEaseReverse | @ref MakeHueRotationReverse, @ref MakeHueRotationEaseReverse |
    /// | SegmentTravel, SegmentBounce | @ref MakeSegmentTravel, @ref MakeSegmentBounce |
    /// | OutlineTracer, OutlineCollapse, ArcWipe | @ref MakeOutlineTracer, @ref MakeOutlineCollapse, @ref MakeArcWipe |
    /// | IntensityCurve, GlowRadiusCurve, BloomStrengthCurve, HueRotationRateCurve | the four @c Make*Curve |
    ///
    /// @{

    /// @brief Shared owning reference to a recipe's result.
    using FieldBoundAnimationPtr = std::shared_ptr<FieldBoundAnimation>;

    // --- neon.intensity ----------------------------------------------------

    /// @brief Sine-wave breathe on @c intensity (looping). @ref Animation::SetDuration
    ///        retimes the breathing period.
    /// @param duration Seconds per cycle.
    /// @param min      Minimum intensity.
    /// @param max      Maximum intensity.
    FieldBoundAnimationPtr MakeIntensityPulse(float duration = 1.0f, float min = 0.4f, float max = 1.0f);

    /// @brief Square-wave on/off strobe on @c intensity (looping).
    /// @param duration     Seconds per on+off cycle.
    /// @param offIntensity Value while off.
    /// @param onIntensity  Value while on.
    FieldBoundAnimationPtr MakeIntensityStrobe(float duration = 0.25f, float offIntensity = 0.0f,
                                               float onIntensity = 1.0f);

    /// @brief One-shot eased fade of @c intensity from 0 up to @p targetIntensity.
    FieldBoundAnimationPtr MakeIntensityFadeIn(float targetIntensity = 1.0f, float duration = 0.4f,
                                               EasingFunction::Curve curve = EasingFunction::OutCubic);

    /// @brief One-shot eased fade of @c intensity from @p startIntensity down to 0.
    FieldBoundAnimationPtr MakeIntensityFadeOut(float startIntensity = 1.0f, float duration = 0.4f,
                                                EasingFunction::Curve curve = EasingFunction::InCubic);

    // --- neon.glowRadius, neon.bloomStrength -------------------------------

    /// @brief Sine breathe on @c glowRadius (looping), in pixels.
    FieldBoundAnimationPtr MakeGlowRadiusBreath(float duration = 2.0f, float minRadius = 4.0f,
                                                float maxRadius = 12.0f);

    /// @brief Sine breathe on @c bloomStrength (looping).
    FieldBoundAnimationPtr MakeBloomPulse(float duration = 1.5f, float min = 0.1f, float max = 0.6f);

    // --- neon.hueRotationRate ----------------------------------------------

    /// @brief Flip the sign of @c hueRotationRate every half cycle, abruptly.
    /// @param baseRate Absolute rotation rate in cycles per second.
    /// @param duration Seconds for one forward-backward cycle (the sign flips at half).
    FieldBoundAnimationPtr MakeHueRotationReverse(float baseRate = 0.5f, float duration = 8.0f);

    /// @brief Ease the hue rotation direction with a triangle wave (no abrupt flip).
    /// @param maxRate  Largest absolute rotation rate.
    /// @param duration Seconds for one forward-backward cycle.
    FieldBoundAnimationPtr MakeHueRotationEaseReverse(float maxRate = 0.5f, float duration = 6.0f);

    // --- Segments ----------------------------------------------------------

    /// @brief Spin a bright Gaussian peak around the perimeter: a sawtooth on
    ///        position of the segment with id @p id, its length and boost held.
    /// @details Requires that segment to exist: a missing one is appended under
    ///          @p id, seeded with @p length and @p boost; one that exists is
    ///          never touched. Only the driven light is added (before B6b an
    ///          @c index added every slot up to it). Under RESTORE the whole
    ///          vector comes back. Id 0 is refused (logged): the animation drives
    ///          nothing.
    /// @param duration Seconds for one revolution.
    /// @param length   Width of the peak [0, 1].
    /// @param boost    Peak brightness.
    /// @param id       The stable id of the segment to drive (>= 1; the first
    ///                 segment a resize adds has id 1).
    FieldBoundAnimationPtr MakeSegmentTravel(float duration = 3.0f, float length = 0.15f,
                                             float boost = 4.0f, uint32_t id = 1);

    /// @brief Swing the bright spot back and forth: a triangle wave on the
    ///        position; otherwise @ref MakeSegmentTravel.
    FieldBoundAnimationPtr MakeSegmentBounce(float duration = 4.0f, float length = 0.20f,
                                             float boost = 4.0f, uint32_t id = 1);

    // --- Arcs --------------------------------------------------------------

    /// @brief One-shot: sweep the length of the arc with id @p arcId (1: the
    ///        default arc's) from 0 to @p maxLength, held at the end. Does not
    ///        touch its start. Requires that arc: a rect without an arc of that
    ///        id gets a NEW one appended under it, never the host's own arc
    ///        under another id - address the host's arc by its id. Id 0 is
    ///        refused (logged): the animation drives nothing.
    /// @param maxLength May exceed 1: the coverage saturates, so the head keeps
    ///                  wrapping past the tail while the whole outline stays lit.
    FieldBoundAnimationPtr MakeOutlineTracer(float duration = 2.0f,
                                             EasingFunction::Curve curve = EasingFunction::OutCubic,
                                             float maxLength = 1.0f, uint32_t arcId = 1);

    /// @brief One-shot: sweep the length of the arc with id @p arcId from 1 to 0,
    ///        held. Requires that arc (see @ref MakeOutlineTracer).
    FieldBoundAnimationPtr MakeOutlineCollapse(float duration = 2.0f,
                                               EasingFunction::Curve curve = EasingFunction::InCubic,
                                               uint32_t arcId = 1);

    /// @brief One-shot three-phase wipe on the arc with id @p arcId: grow, chase, shrink.
    /// @details The head and the tail move at one constant speed across the
    ///          phases. With total duration D, @c totalDist the head's forward
    ///          sweep from @p startPos to @p endPos (@p endPos <= @p startPos goes
    ///          around through 0, so equal is a full loop) and @c effMax
    ///          @p maxLength clamped to @c totalDist: speed = (totalDist + effMax)
    ///          / D, t1 = t3 = effMax / speed, t2 = D - 2 t1. @p curve eases the
    ///          whole timeline. Requires that arc (see @ref MakeOutlineTracer). Switch to LOOP with
    ///          @ref Animation::SetPlaybackMode for a repeating chase.
    FieldBoundAnimationPtr MakeArcWipe(float duration = 2.0f, float startPos = 0.0f,
                                       float endPos = 1.0f, float maxLength = 0.25f,
                                       EasingFunction::Curve curve = EasingFunction::Linear,
                                       uint32_t arcId = 1);

    // --- One field, any modulator ------------------------------------------
    // The one-argument form loops forever (duration 0: the modulator owns its
    // periodicity); the two-argument form is a one-shot of that duration.

    /// @brief Drive @c intensity with @p mod.
    FieldBoundAnimationPtr MakeIntensityCurve(ModulatorPtr mod);
    FieldBoundAnimationPtr MakeIntensityCurve(ModulatorPtr mod, float duration);

    /// @brief Drive @c glowRadius with @p mod.
    FieldBoundAnimationPtr MakeGlowRadiusCurve(ModulatorPtr mod);
    FieldBoundAnimationPtr MakeGlowRadiusCurve(ModulatorPtr mod, float duration);

    /// @brief Drive @c bloomStrength with @p mod.
    FieldBoundAnimationPtr MakeBloomStrengthCurve(ModulatorPtr mod);
    FieldBoundAnimationPtr MakeBloomStrengthCurve(ModulatorPtr mod, float duration);

    /// @brief Drive @c hueRotationRate with @p mod.
    FieldBoundAnimationPtr MakeHueRotationRateCurve(ModulatorPtr mod);
    FieldBoundAnimationPtr MakeHueRotationRateCurve(ModulatorPtr mod, float duration);

    /// @}

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_ANIMATION_RECIPES_H_
