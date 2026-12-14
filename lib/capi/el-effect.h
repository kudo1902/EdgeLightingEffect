/**
 * @file el-effect.h
 * @brief Effect lifecycle, clock control, layer order and
 *        animation attachment for the EdgeLighting C API. The effect's
 *        configuration is read and written through the generic field surface
 *        in el-field.h.
 */
#ifndef _EL_EFFECT_H_
#define _EL_EFFECT_H_

#include "el-types.h"

#ifdef __cplusplus
extern "C"
{
#endif

    /* ======================================================================
     * Configuration lives in el-field.h
     *
     * Every setter there mutates the effect's STAGING @c Config; the staging
     * config reaches the effect in @ref el_effect_update, the only call that
     * applies it. Every getter reads staging back, not the animation-overlaid
     * active config. Nothing in this file reads or writes a config field.
     * ==================================================================== */



    /** @name Lifecycle
     *  Create, initialise, tick, render, and destroy an effect. Every call
     *  in this section must run on the thread that owns the GL context.
     *  @{ */

    /** @brief Allocate a new effect handle with default staging config.
     *  @returns A fresh handle on success, @c NULL on allocation failure.
     *  @note The effect has no GL resources yet - call @ref el_effect_init
     *        once a GL context is current before calling render/update. */
    EL_API el_effect_handle_t el_effect_create(void);

    /** @brief Destroy an effect handle.
     *  @details Releases GL resources allocated by @ref el_effect_init and
     *           any C++ owned state. Passing @c NULL returns
     *           @ref EL_ERROR_INVALID_HANDLE. */
    EL_API el_result_e el_effect_destroy(el_effect_handle_t effect);

    /** @brief Initialise every renderer layer under the current GL context.
     *  @details Convenience wrapper for @ref el_effect_init_with_renderers with
     *           @ref EL_RENDERER_ALL - registers the full stack in the default
     *           order, bottom first: neon, droplets, lens flare, spotlight,
     *           debug.
     *  @returns @ref EL_ERROR_INIT_FAILED if a renderer fails to initialise
     *           (usually a shader compile / link error - see native log). */
    EL_API el_result_e el_effect_init(el_effect_handle_t effect);

    /** @brief Initialise a selected subset of renderer layers under the current GL context.
     *  @param effect       Effect handle.
     *  @param rendererMask OR of @ref el_renderer_flags_e bits naming the
     *                      layers to register. @ref EL_RENDERER_NONE registers
     *                      nothing (render becomes a no-op until layers are
     *                      added C++-side); @ref EL_RENDERER_ALL is the full
     *                      stack.
     *  @details The mask decides which layers are registered, not their order:
     *           they go in the default order (neon, droplets, lens flare,
     *           spotlight, debug - bottom first) whatever bits are combined.
     *           To choose the order, use @ref el_effect_init_with_renderer_order
     *           instead, or reorder afterwards with
     *           @ref el_effect_set_renderer_order. An omitted
     *           layer is never constructed and pays no GL cost. Prefer this
     *           over @ref el_effect_init when a host only needs some layers
     *           (e.g. neon alone) and wants to skip the others' shader compiles.
     *
     *           Each layer has exactly one bit, and any bit outside
     *           @ref el_renderer_flags_e registers nothing - so a mask gets the
     *           layers its known bits name and no more. Note those values were
     *           renumbered when the deprecated aliases were removed: pass the
     *           named constants, not numbers carried over from the old ABI.
     *  @returns @ref EL_ERROR_INIT_FAILED if an included renderer fails to
     *           initialise (usually a shader compile / link error - see native
     *           log). */
    EL_API el_result_e el_effect_init_with_renderers(el_effect_handle_t effect, uint32_t rendererMask);

    /** @brief Initialise the named renderer layers, in the order given.
     *  @param effect Effect handle.
     *  @param order  Layers to register, BOTTOM FIRST: @c order[0] draws first
     *                and every later entry composites over it. Each entry is
     *                exactly one @ref el_renderer_flags_e layer bit, named at
     *                most once. Combined masks and @ref EL_RENDERER_ALL are
     *                refused, since they do not say where their layers go. May
     *                be @c NULL when @p count is 0.
     *  @param count  Number of entries in @p order. 0 registers nothing, like
     *                @ref EL_RENDERER_NONE.
     *  @details The ordered form of @ref el_effect_init_with_renderers:
     *           registers exactly the listed layers, and only they pay any GL
     *           cost. Order is appearance, not just bookkeeping - the layers
     *           composite by blending, so a layer only lands on what was drawn
     *           before it. For example, putting @ref EL_RENDERER_SPOTLIGHT
     *           BELOW @ref EL_RENDERER_NEON stops the cones adding onto the
     *           neon: the neon then composites over them by its own coverage.
     *           One consequence to plan for: the neon's opaque fill, when on,
     *           then paints over any cone inside the rect.
     *
     *           Any order is accepted. @ref EL_RENDERER_DEBUG is meant to go
     *           last, since its overlays annotate the layers under them.
     *
     *           Calling this again on an initialised handle rebuilds the whole
     *           stack. The staging config is kept.
     *  @returns @ref EL_ERROR_INVALID_PARAMETER if @p order is malformed
     *           (nothing is registered and any previous stack is left as it
     *           was); @ref EL_ERROR_INIT_FAILED if a renderer fails to
     *           initialise, in which case that layer is dropped, the rest keep
     *           running, and @ref el_effect_get_renderer_count reports the
     *           survivors. */
    EL_API el_result_e el_effect_init_with_renderer_order(el_effect_handle_t effect,
                                                          const uint32_t *order, int32_t count);

    /** @brief Reorder the registered layers without re-initialising any of them.
     *  @param order Every registered layer exactly once, BOTTOM FIRST - a
     *               permutation of what @ref el_effect_get_renderer_at
     *               reports. This only moves layers; it cannot add or drop one.
     *  @param count Number of entries in @p order; must equal
     *               @ref el_effect_get_renderer_count.
     *  @details Cheap: nothing is recompiled or reallocated, and it takes
     *           effect on the next @ref el_effect_render. Safe to call every
     *           frame, though there is rarely a reason to.
     *  @returns @ref EL_ERROR_INVALID_HANDLE before the effect is initialised;
     *           @ref EL_ERROR_INVALID_PARAMETER if @p order is not a
     *           permutation of the registered layers, in which case the current
     *           order is kept. */
    EL_API el_result_e el_effect_set_renderer_order(el_effect_handle_t effect,
                                                    const uint32_t *order, int32_t count);

    /** @brief Number of layers currently registered. 0 before init. */
    EL_API el_result_e el_effect_get_renderer_count(el_effect_handle_t effect, int32_t *outCount);

    /** @brief The layer at a position in the compositing order.
     *  @param index    0 = bottom (drawn first), count - 1 = top.
     *  @param outLayer Receives that layer's single @ref el_renderer_flags_e bit.
     *  @returns @ref EL_ERROR_INVALID_PARAMETER if @p index is out of range. */
    EL_API el_result_e el_effect_get_renderer_at(el_effect_handle_t effect, int32_t index,
                                                 uint32_t *outLayer);

    /** @brief Pull the effect's base config back into the effect's staging config.
     *  @details Snapshots the last-authored values (what @c SetConfig
     *           received) - does NOT include animation overlays. Use this
     *           to re-sync the staging config after external mutation
     *           (e.g. presets applied inside the effect).
     *  @returns @ref EL_ERROR_INVALID_HANDLE before the effect is initialised. */
    EL_API el_result_e el_effect_capture(el_effect_handle_t effect);

    /** @brief Apply staging config then tick clock, animations, and renderers.
     *  @param deltaTime Seconds since the last @c update call. Values <= 0
     *                   still process animations but advance no time.
     *  @returns @ref EL_ERROR_INVALID_HANDLE before the effect is initialised. */
    EL_API el_result_e el_effect_update(el_effect_handle_t effect, float deltaTime);

    /** @brief Draw every enabled renderer at the given viewport size.
     *  @returns @ref EL_ERROR_INVALID_HANDLE before the effect is initialised. */
    EL_API el_result_e el_effect_render(el_effect_handle_t effect,
                                        int32_t viewportWidth, int32_t viewportHeight);

    /** @brief Draw every enabled renderer into a rectangle of a named framebuffer.
     *  @details For a host that draws the effect into PART of a larger target
     *           (a panel of its window). Binds @p targetFbo, sets the viewport
     *           to the rectangle and draws; every layer is clipped to it, and
     *           the frame is the one @ref el_effect_render draws into a whole
     *           target, pixel for pixel. The host's scissor, blend and write-mask
     *           state stay the host's. Leaves @p targetFbo and the viewport bound.
     *  @param targetFbo GL framebuffer name (0 = the default framebuffer).
     *  @param originX   Left edge of the effect's frame in the target, px.
     *  @param originY   Bottom edge (y up), px.
     *  @param width     Frame width, px.
     *  @param height    Frame height, px.
     *  @returns @ref EL_ERROR_INVALID_HANDLE for a NULL or uninitialised effect;
     *           @ref EL_ERROR_INVALID_PARAMETER for a width or height <= 0 or a
     *           negative origin. */
    EL_API el_result_e el_effect_render_to(el_effect_handle_t effect, uint32_t targetFbo,
                                           int32_t originX, int32_t originY,
                                           int32_t width, int32_t height);

    /** @} */

    /** @name Clock control
     *  The effect's shared clock feeds all attached animations. Pausing it
     *  freezes every animation simultaneously without changing their
     *  individual states.
     *  @{ */

    /** @brief Start the effect's clock (default state after init).
     *  @details Attached animations advance in lockstep with
     *           @ref el_effect_update while the clock is playing.
     *  @returns @ref EL_ERROR_INVALID_HANDLE before the effect is initialised,
     *           as do @ref el_effect_clock_pause and
     *           @ref el_effect_clock_is_playing - the clock is the effect's. */
    EL_API el_result_e el_effect_clock_play(el_effect_handle_t effect);

    /** @brief Freeze the effect's clock.
     *  @details @ref el_effect_update still runs, but the clock and every
     *           animation stand still, and so does everything that moves with
     *           time: hue rotation, droplets, flare rays and a colour
     *           cross-fade in flight. A colour-stop edit made while paused
     *           shows at once, without a fade. */
    EL_API el_result_e el_effect_clock_pause(el_effect_handle_t effect);

    /** @brief Report whether the effect's clock is currently playing. */
    EL_API el_result_e el_effect_clock_is_playing(el_effect_handle_t effect,
                                                  el_bool_t *outPlaying);

    /** @} */

    /** @name Animation management
     *  Attach animation handles to the effect. Attach does NOT transfer
     *  ownership - the caller still owns the handle and must destroy it.
     *  Order of attach is the order of Apply per frame (later writes win).
     *
     *  Attach and the detach calls return @ref EL_ERROR_INVALID_HANDLE before
     *  the effect is initialised; the count reports 0 and contains reports
     *  false then, as @ref el_effect_get_renderer_count does. All of them are
     *  safe to call from an animation's own callback, which fires inside
     *  @ref el_effect_update: an animation attached there is first advanced
     *  on the next update, and one detached there is not advanced again.
     *  @{ */

    /** @brief Attach an animation. Duplicates and null handles are ignored. */
    EL_API el_result_e el_effect_attach_animation(el_effect_handle_t effect, el_animation_handle_t anim);
    /** @brief Detach an animation by identity. */
    EL_API el_result_e el_effect_detach_animation(el_effect_handle_t effect, el_animation_handle_t anim);
    /** @brief Detach every animation currently attached to the effect. */
    EL_API el_result_e el_effect_detach_all_animations(el_effect_handle_t effect);
    /** @brief Number of animations currently attached. */
    EL_API el_result_e el_effect_get_animation_count(el_effect_handle_t effect, int32_t *outCount);
    /** @brief Whether @p anim is currently attached to @p effect. */
    EL_API el_result_e el_effect_contains_animation(el_effect_handle_t effect,
                                                    el_animation_handle_t anim, el_bool_t *outContains);

    /** @} */

#ifdef __cplusplus
} // extern "C"
#endif

#endif // _EL_EFFECT_H_
