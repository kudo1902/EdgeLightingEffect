/**
 * @file el-effect.h
 * @brief Effect lifecycle, clock control, layer order, preserved segments and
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
     * active config. Nothing in this file reads or writes a config field
     * except the preserved segment pool below.
     * ==================================================================== */

    /** @name Preserved segment boosts (id-issued, index-addressed)
     *  @details A **second, independent** pool of hotspots, apart from the
     *  transient segments of EL_COLLECTION_SEGMENTS. A bulk operation on that
     *  pool (a resize to 0, an index-based animation) cannot wipe or overwrite
     *  an entry another caller cared about, because preserved entries live
     *  outside it.
     *
     *  Usage: @ref el_effect_acquire_preserved_segment once to reserve an entry
     *  and get its id. Every field of the entry is then read and written
     *  through the generic surface in EL_COLLECTION_PRESERVED_SEGMENTS, by its
     *  position in the pool (@c el_field_index_t::item); the id is the stable
     *  identity and is readable as EL_CFG_NEON_RECT_PRESERVED_ID, so a host
     *  finds its entry by scanning the pool for its id. A release removes the
     *  entry and shifts later entries down, so an item index is only valid
     *  until the next release; the id never changes for an entry's lifetime.
     *  (An animation binding, @ref el_animation_bind, addresses a preserved
     *  entry by its ID in @c item, not by slot, so a release cannot move it
     *  to another entry; until B6 merges the pools, the two calls differ.)
     *  Ids are unique among live entries, but a released id may be reused by a
     *  later acquire. The renderer composites the preserved and transient
     *  pools together (preserved take shader-slot priority), capped at
     *  @c NeonRectConfig::MAX_SEGMENT_BOOSTS_CAP total.
     *  @{ */

    /** @brief Reserve a preserved segment and return its id (stable for the
     *         entry's lifetime; may be reused by a later acquire once released).
     *  @param outId Receives the id (always >= 1) on success.
     *  @return @ref EL_ERROR_INVALID_PARAMETER if the preserved pool is already
     *          at @c NeonRectConfig::MAX_SEGMENT_BOOSTS_CAP. The new entry starts
     *          with default params (boost 0) - set them through the field
     *          surface at its item index. */
    EL_API el_result_e el_effect_acquire_preserved_segment(el_effect_handle_t effect, uint32_t *outId);

    /** @brief Release a preserved segment by id.
     *  @details Frees the id for reuse and shifts later entries down by one.
     *  @return @ref EL_ERROR_INVALID_PARAMETER if no live entry has @p id. */
    EL_API el_result_e el_effect_release_preserved_segment(el_effect_handle_t effect, uint32_t id);

    /** @brief Find the pool position of a preserved segment by id.
     *  @details Reads the STAGING config's first rect (no GL, allowed before
     *  @ref el_effect_init). @p outIndex is the @c item for the
     *  @c EL_CFG_NEON_RECT_PRESERVED_* fields and for
     *  @c EL_COLLECTION_PRESERVED_STOPS. The index is valid only until the next
     *  acquire or release (a release shifts later entries down); the pool merge
     *  planned as B6 may revisit this call.
     *  @return @ref EL_ERROR_INVALID_HANDLE for a null handle or an empty neon
     *  rect group, @ref EL_ERROR_INVALID_PARAMETER for a null @p outIndex or an
     *  id no live entry has. @p outIndex is left untouched on every refusal. */
    EL_API el_result_e el_effect_find_preserved_segment(el_effect_handle_t effect, uint32_t id, int32_t *outIndex);

    /** @} */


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
     *  @details @ref el_effect_update still runs but the reported deltaTime
     *           to animations is 0 - the shader also stops advancing its
     *           internal time (hue rotation, etc.). */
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
