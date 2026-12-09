/**
 * @file el-animation.h
 * @brief Animation lifecycle, factories, control, callbacks, and field-bound
 *        bindings for the EdgeLighting C API.
 */
#ifndef _EL_ANIMATION_H_
#define _EL_ANIMATION_H_

#include "el-field.h"
#include "el-types.h"

#ifdef __cplusplus
extern "C"
{
#endif

    /* ======================================================================
     * Animation lifecycle and factories
     * ==================================================================== */

    /** @name Preset factory
     *  Build a named preset animation. Prefer the dedicated factories below
     *  when you want to override the internal parameters.
     *  @{ */

    /** @brief Build an animation from an @ref el_animation_preset_e.
     *  @returns A fresh animation handle on success, @c NULL on failure. */
    EL_API el_animation_handle_t el_animation_create(el_animation_preset_e preset);

    /** @brief Destroy an animation handle. Detach first if attached.
     *  @details Clears the animation's callbacks, so neither fires again with
     *           the userData they were given. An animation destroyed while
     *           still attached keeps running in the effect and can then be
     *           removed only by @ref el_effect_detach_all_animations. */
    EL_API el_result_e el_animation_destroy(el_animation_handle_t anim);

    /** @} */

    /** @name Neon animation factories
     *  Each factory returns a preconfigured animation ready to
     *  @ref el_effect_attach_animation and @ref el_animation_play.
     *  All handles must be destroyed with @ref el_animation_destroy.
     *  @{ */

    /** @brief Sinusoidal intensity pulse looping at @p duration seconds.
     *  @param duration     Period of one full pulse (seconds).
     *  @param minIntensity Trough intensity multiplier.
     *  @param maxIntensity Crest intensity multiplier. */
    EL_API el_animation_handle_t el_animation_create_intensity_pulse(float duration,
                                                                     float minIntensity, float maxIntensity);

    /** @brief Square-wave intensity strobe.
     *  @param duration     Period of one on+off cycle (seconds).
     *  @param offIntensity Intensity during the "off" half.
     *  @param onIntensity  Intensity during the "on" half. */
    EL_API el_animation_handle_t el_animation_create_intensity_strobe(float duration,
                                                                      float offIntensity, float onIntensity);

    /** @brief One-shot intensity fade-in.
     *  @param targetIntensity Final intensity value.
     *  @param duration        Length of the transition (seconds).
     *  @param easing          Easing curve applied to the interpolation. */
    EL_API el_animation_handle_t el_animation_create_intensity_fade_in(float targetIntensity,
                                                                       float duration, el_easing_e easing);

    /** @brief One-shot intensity fade-out from @p startIntensity to 0. */
    EL_API el_animation_handle_t el_animation_create_intensity_fade_out(float startIntensity,
                                                                        float duration, el_easing_e easing);

    /** @brief Sinusoidal glow-radius breath looping at @p duration seconds. */
    EL_API el_animation_handle_t el_animation_create_glow_radius_breath(float duration,
                                                                        float minRadius, float maxRadius);

    /** @brief Sinusoidal bloom-strength pulse looping at @p duration seconds. */
    EL_API el_animation_handle_t el_animation_create_bloom_pulse(float duration,
                                                                 float minStrength, float maxStrength);

    /** @brief Hue-rotation reversal: rate ramps from -peak to +peak (or v.v.)
     *         under a square-shaped envelope. */
    EL_API el_animation_handle_t el_animation_create_hue_rotation_reverse(float peakRate,
                                                                          float duration);

    /** @brief Hue-rotation reversal shaped by a smooth ease-in/ease-out curve. */
    EL_API el_animation_handle_t el_animation_create_hue_rotation_ease_reverse(float peakRate,
                                                                               float duration);

    /** @brief Single segment travelling once around the perimeter. */
    EL_API el_animation_handle_t el_animation_create_segment_travel(float duration,
                                                                    float length, float boost);

    /** @brief Single segment ping-ponging back and forth on the perimeter. */
    EL_API el_animation_handle_t el_animation_create_segment_bounce(float duration,
                                                                    float length, float boost);

    /** @brief One-shot outline tracer - arc[0] length grows from 0 to
     *         @p maxLength (default 1 = full perimeter; may exceed 1 to keep
     *         the head wrapping past the tail). */
    EL_API el_animation_handle_t el_animation_create_outline_tracer(float duration,
                                                                    el_easing_e easing,
                                                                    float maxLength);

    /** @brief One-shot arc wipe - arc[0] grows from @p startPosition to
     *         @p endPosition, capped at @p maxLength. */
    EL_API el_animation_handle_t el_animation_create_arc_wipe(float duration,
                                                              float startPosition, float endPosition, float maxLength,
                                                              el_easing_e easing);

    /** @} */

    /** @name Animation control
     *  Play, pause, stop, reset, update, and apply. Each animation carries
     *  its own play state and elapsed accumulator - pausing one does not
     *  affect any other. Explicit Update / Apply are only needed for
     *  detached animations; attached animations are driven automatically by
     *  @ref el_effect_update.
     *  @{ */

    /** @brief Enter the PLAYING state.
     *  @details From STOPPED, elapsed is reset to 0 (a completed one-shot
     *           restarts from the beginning). From PAUSED, elapsed continues
     *           - there is no separate "resume". From PLAYING, this is a
     *           no-op. */
    EL_API el_result_e el_animation_play(el_animation_handle_t anim);

    /** @brief Freeze elapsed at its current value. Apply keeps writing it.
     *  @details Valid from PLAYING only; no-op otherwise. */
    EL_API el_result_e el_animation_pause(el_animation_handle_t anim);

    /** @brief Enter the STOPPED state.
     *  @details Symmetric with natural one-shot completion. The next Apply
     *           dispatches on the animation's end-action. */
    EL_API el_result_e el_animation_stop(el_animation_handle_t anim);

    /** @brief Zero elapsed and write the modulator's t=0 value into the
     *         effect's staging config. Does NOT change state. */
    EL_API el_result_e el_animation_reset(el_animation_handle_t anim, el_effect_handle_t effect);

    /** @brief Advance the animation by @p dt seconds (only if PLAYING). */
    EL_API el_result_e el_animation_update(el_animation_handle_t anim, float dt);

    /** @brief Write the animation's current value into the effect's staging
     *         config. Called automatically by @ref el_effect_update for
     *         attached animations. Applied here (a persistent config, not an
     *         overlay rebuilt each frame) a stopped RESTORE animation writes its
     *         baseline once, on the first call after the stop; later calls write
     *         nothing, so a field edited afterwards stays edited. */
    EL_API el_result_e el_animation_apply(el_animation_handle_t anim, el_effect_handle_t effect);

    /** @} */

    /** @name Animation introspection and tuning
     *  Read/write play state, elapsed, progress, duration, speed, and end
     *  action. Setters take effect on the next frame.
     *  @{ */

    /** @brief Read the animation's current @ref el_animation_state_e. */
    EL_API el_result_e el_animation_get_state(el_animation_handle_t anim,
                                              el_animation_state_e *outState);

    /** @brief Read the animation's elapsed accumulator (seconds). */
    EL_API el_result_e el_animation_get_elapsed(el_animation_handle_t anim, float *outElapsed);
    /** @brief Directly overwrite the elapsed accumulator.
     *  @details Useful for scrubbing / testing. Does NOT change state or
     *           trigger completion callbacks - the next @ref el_animation_update
     *           tick will complete a one-shot whose elapsed has crossed
     *           its duration. Negative values are clamped to 0. */
    EL_API el_result_e el_animation_set_elapsed(el_animation_handle_t anim, float elapsed);

    /** @brief Normalised playback position (elapsed / duration) in [0, 1].
     *         Returns 0 when the animation's duration is 0 (its modulator
     *         owns its own periodicity). */
    EL_API el_result_e el_animation_get_progress(el_animation_handle_t anim, float *outProgress);
    /** @brief Set the normalised playback position; @p progress is clamped to
     *         [0, 1] before scaling. No-op when the animation's duration is 0.
     *         Same "does not change state" caveat as @ref el_animation_set_elapsed. */
    EL_API el_result_e el_animation_set_progress(el_animation_handle_t anim, float progress);

    /** @brief Read the animation's end-action policy. */
    EL_API el_result_e el_animation_get_end_action(el_animation_handle_t anim,
                                                   el_end_action_e *outAction);
    /** @brief Set the animation's end-action policy.
     *  @details Takes effect on the frame after stop - the currently running
     *           value is untouched. See @ref el_end_action_e for the menu. */
    EL_API el_result_e el_animation_set_end_action(el_animation_handle_t anim,
                                                   el_end_action_e action);

    /** @brief Snapshot the effect's staging config for later RESTORE.
     *  @details Must be called BEFORE @ref el_animation_play if the animation
     *           uses @ref EL_END_ACTION_RESTORE and is applied through
     *           @ref el_animation_apply. An animation attached to the effect
     *           needs no snapshot: its RESTORE writes nothing and the effect's
     *           base config shows through. Silently no-ops on
     *           animations whose subclass does not implement CaptureBaseline. */
    EL_API el_result_e el_animation_capture_baseline(el_animation_handle_t anim,
                                                     el_effect_handle_t effect);

    /** @brief Read the animation's playback mode (loop vs. one-shot). */
    EL_API el_result_e el_animation_get_playback_mode(el_animation_handle_t anim,
                                                      el_playback_mode_e *outMode);
    /** @brief Set the animation's playback mode. Does NOT touch duration. */
    EL_API el_result_e el_animation_set_playback_mode(el_animation_handle_t anim,
                                                      el_playback_mode_e mode);

    /** @brief Read the length of one animation cycle (seconds). */
    EL_API el_result_e el_animation_get_duration(el_animation_handle_t anim, float *outSeconds);
    /** @brief Set the length of one animation cycle (seconds).
     *  @details 0 means the internal modulator owns its own periodicity. */
    EL_API el_result_e el_animation_set_duration(el_animation_handle_t anim, float seconds);

    /** @brief Read the playback speed multiplier (1.0 = normal). */
    EL_API el_result_e el_animation_get_speed(el_animation_handle_t anim, float *outSpeed);
    /** @brief Set the playback speed multiplier.
     *  @details 1.0 = normal, 2.0 = double, 0.5 = half. 0 keeps the state
     *           PLAYING but freezes elapsed - use @ref el_animation_pause if
     *           you want the state to reflect it. Negative values are
     *           clamped to 0. */
    EL_API el_result_e el_animation_set_speed(el_animation_handle_t anim, float speed);

    /** @} */

    /* ======================================================================
     * Animation callbacks (C function pointer + user data)
     * ==================================================================== */

    /** @brief Fired once when a ONE_SHOT animation completes its cycle.
     *  @details Called on the effect thread from inside
     *           @ref el_effect_update. Never fires for LOOP animations. */
    typedef void (*el_animation_on_completed_callback)(void *userData);

    /** @brief Fired on every animation state transition.
     *  @param previous The state before the transition.
     *  @param current  The state after the transition.
     *  @param userData Opaque pointer supplied at registration. */
    typedef void (*el_animation_on_state_changed_callback)(el_animation_state_e previous,
                                                           el_animation_state_e current,
                                                           void *userData);

    /** @brief Set (or clear, with @c callback == NULL) the completion callback. */
    EL_API el_result_e el_animation_set_on_complete_callback(el_animation_handle_t anim,
                                                             el_animation_on_completed_callback callback, void *userData);
    /** @brief Set (or clear, with @c callback == NULL) the state-changed callback. */
    EL_API el_result_e el_animation_set_on_state_changed_callback(el_animation_handle_t anim,
                                                                  el_animation_on_state_changed_callback callback, void *userData);

    /* ======================================================================
     * Field-bound animations
     *
     * A field-bound animation carries a list of channel bindings. A channel is
     * one float of the effect's Config: a FLOAT leaf of the field table
     * (@ref el_field_e), or one component of a VEC2 / VEC3 / VEC4 leaf, at the
     * element an @ref el_field_index_t names. Each frame every binding's
     * modulator is evaluated with the animation's elapsed and the result is
     * combined into the channel by the binding's @ref el_compose_mode_e. Use
     * this for "one animation, several fields moving together" - phase-locked
     * pulses on intensity + glow + bloom, coordinated segment motion, etc.
     *
     * ONE call binds every animatable value (there used to be one per kind of
     * value, each with its own enum, mirroring the field table by hand): what a
     * field is, where it sits and what range it has is the field table's to say,
     * and @ref el_field_info already reports it.
     * ==================================================================== */

    /** @name Field-bound animation construction
     *  @{ */

    /** @brief Empty field-bound animation. Extend with @ref el_animation_bind.
     *         Duration defaults to 0 (modulator owns periodicity) and mode to
     *         LOOP. */
    EL_API el_animation_handle_t el_animation_create_field_bound(void);

    /** @brief Bind a channel of the effect's config to a modulator.
     *  @param anim      A handle from @ref el_animation_create_field_bound.
     *  @param field     An @ref el_field_e value naming a FLOAT, VEC2, VEC3 or
     *                   VEC4 leaf (the same numbers @ref el_effect_set_f32 takes).
     *  @param index     The element, for a field in a collection (NULL for a
     *                   field that is in none): @c item for an arc or segment is
     *                   the light's stable id (@ref el_effect_find_by_id maps an
     *                   id to a slot; the binding follows the light across a
     *                   reorder or an erase, and one whose light is missing
     *                   writes nothing), the same id for the stops of an arc or
     *                   segment; a preserved segment's id; a lamp's slot.
     *                   @c stop is a colour stop's slot.
     *                   @c rect must be 0 (the C ABI addresses the first neon
     *                   rect only); the rect an animation writes is its neon
     *                   target, never @c rect. For EL_COLLECTION_PRESERVED_SEGMENTS
     *                   and EL_COLLECTION_PRESERVED_STOPS fields @c item is the
     *                   entry's stable id (@ref el_effect_acquire_preserved_segment),
     *                   as the by-id bindings this replaces took one.
     *  @param component 0 for a FLOAT; 0..n-1 for a vector of n components
     *                   (a colour stop's colour is red 0, green 1, blue 2,
     *                   alpha 3; a lamp's position is x 0, y 1; its tint is
     *                   red 0, green 1, blue 2).
     *  @param mod       Modulator supplying the values; shared across bindings
     *                   it drives several channels from one signal.
     *  @param mode      An @ref el_compose_mode_e. OVERRIDE writes the value (the
     *                   last writer wins); ADD and MULTIPLY are applied after
     *                   every animation of the effect has run, as
     *                   (v + sum of ADD) * product of MULTIPLY, where v is the
     *                   channel after every OVERRIDE write - so attach order
     *                   cannot change them. @ref el_animation_apply, with no
     *                   effect to collect into, applies them at once to the
     *                   value it finds. A stopped animation whose end action is
     *                   RESTORE restores only its OVERRIDE channels (once, via
     *                   el_animation_apply; attached to an effect it writes
     *                   nothing).
     *  @return EL_SUCCESS; EL_ERROR_INVALID_HANDLE for a bad @p anim or @p mod;
     *         EL_ERROR_INVALID_PARAMETER for an animation that is not
     *         field-bound, an unknown @p field, a NULL @p index for a field in
     *         a collection, a negative index or a bad @p mode;
     *         EL_ERROR_TYPE_MISMATCH for a bool, int, uint or enum field;
     *         EL_ERROR_NOT_SUPPORTED for a read-only field or a rect other than
     *         0; EL_ERROR_OUT_OF_RANGE for a component the field does not
     *         have. A refused call binds nothing.
     *  @note  The element need not exist yet (there is no config to count
     *         against): a binding whose arc, segment, stop or lamp is not there
     *         at apply time writes nothing, logs once, and starts writing when
     *         the element appears.
     *  @note  Driving a lamp field that changes its EXTENT - position, angle,
     *         beam angle, throw, aperture, intensity - makes the spotlight
     *         layer rebuild its vertex buffer on every frame the value moves.
     *         Bounded and small, but not free the way a pure shader uniform is. */
    EL_API el_result_e el_animation_bind(el_animation_handle_t anim, int32_t field,
                                         const el_field_index_t *index, int32_t component,
                                         el_modulator_handle_t mod, int32_t mode);

    /** @} */

#ifdef __cplusplus
} // extern "C"
#endif

#endif // _EL_ANIMATION_H_
