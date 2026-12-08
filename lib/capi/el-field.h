/**
 * @file el-field.h
 * @brief The generic field surface of the EdgeLighting C API: typed get / set
 *        of any Config leaf by field id and index, collection sizes, and
 *        introspection. Derived from the C++ field table
 *        (core/config-fields.h); see docs/design/architecture-redesign-plan.md B3.
 */
#ifndef _EL_FIELD_H_
#define _EL_FIELD_H_

#include "el-types.h"

#ifdef __cplusplus
extern "C"
{
#endif

    /* ======================================================================
     * Field identity
     *
     * Every leaf of the effect's Config has one el_field_e. The values are
     * those of the C++ FieldId, fixed and append-only: a value is never
     * renumbered or reused. The enumerators are prefixed EL_CFG_. They are also what
     * @ref el_animation_bind takes to name a channel to animate. A path such as
     * "neon.rects[].arcs[].colorStops[].color" is in each enumerator's comment
     * and in @ref el_field_info.
     * ==================================================================== */

    /** @brief One leaf of the Config. */
    typedef enum el_field_e
    {
        EL_CFG_NEON_ENABLE = 0, /**< neon.enable */
        EL_CFG_NEON_RESOLUTION_SCALE = 1, /**< neon.resolutionScale */
        EL_CFG_NEON_RECT_GEOMETRY_WIDTH = 100, /**< neon.rects[].geometry.width */
        EL_CFG_NEON_RECT_GEOMETRY_HEIGHT = 101, /**< neon.rects[].geometry.height */
        EL_CFG_NEON_RECT_GEOMETRY_POSITION = 102, /**< neon.rects[].geometry.position */
        EL_CFG_NEON_RECT_GEOMETRY_CORNER_RADIUS = 103, /**< neon.rects[].geometry.cornerRadius */
        EL_CFG_NEON_RECT_GEOMETRY_WINDING = 104, /**< neon.rects[].geometry.winding */
        EL_CFG_NEON_RECT_ENABLE = 105, /**< neon.rects[].enable */
        EL_CFG_NEON_RECT_NUM_SAMPLES = 106, /**< neon.rects[].numSamples */
        EL_CFG_NEON_RECT_GRADIENT_LUT_SIZE = 107, /**< neon.rects[].gradientLutSize */
        EL_CFG_NEON_RECT_OPAQUE_MODE = 108, /**< neon.rects[].opaqueMode */
        EL_CFG_NEON_RECT_OPAQUE_COLOR = 109, /**< neon.rects[].opaqueColor */
        EL_CFG_NEON_RECT_OPAQUE_INSIDE_CUTOFF_ENABLE = 110, /**< neon.rects[].opaqueInsideCutoff.enable */
        EL_CFG_NEON_RECT_OPAQUE_INSIDE_CUTOFF_SIZE = 111, /**< neon.rects[].opaqueInsideCutoff.size */
        EL_CFG_NEON_RECT_OPAQUE_INSIDE_CUTOFF_SOFTNESS = 112, /**< neon.rects[].opaqueInsideCutoff.softness */
        EL_CFG_NEON_RECT_OPAQUE_OUTSIDE_CUTOFF_ENABLE = 113, /**< neon.rects[].opaqueOutsideCutoff.enable */
        EL_CFG_NEON_RECT_OPAQUE_OUTSIDE_CUTOFF_SIZE = 114, /**< neon.rects[].opaqueOutsideCutoff.size */
        EL_CFG_NEON_RECT_OPAQUE_OUTSIDE_CUTOFF_SOFTNESS = 115, /**< neon.rects[].opaqueOutsideCutoff.softness */
        EL_CFG_NEON_RECT_LINE_WIDTH = 116, /**< neon.rects[].lineWidth */
        EL_CFG_NEON_RECT_FILAMENT_FALLOFF = 117, /**< neon.rects[].filamentFalloff */
        EL_CFG_NEON_RECT_INTENSITY = 118, /**< neon.rects[].intensity */
        EL_CFG_NEON_RECT_GLOW_RADIUS = 119, /**< neon.rects[].glowRadius */
        EL_CFG_NEON_RECT_BLOOM_STRENGTH = 120, /**< neon.rects[].bloomStrength */
        EL_CFG_NEON_RECT_GLOW_SIDE = 121, /**< neon.rects[].glowSide */
        EL_CFG_NEON_RECT_GLOW_SIDE_SOFTNESS = 122, /**< neon.rects[].glowSideSoftness */
        EL_CFG_NEON_RECT_INSIDE_CUTOFF_ENABLE = 123, /**< neon.rects[].insideCutoff.enable */
        EL_CFG_NEON_RECT_INSIDE_CUTOFF_SIZE = 124, /**< neon.rects[].insideCutoff.size */
        EL_CFG_NEON_RECT_INSIDE_CUTOFF_SOFTNESS = 125, /**< neon.rects[].insideCutoff.softness */
        EL_CFG_NEON_RECT_OUTSIDE_CUTOFF_ENABLE = 126, /**< neon.rects[].outsideCutoff.enable */
        EL_CFG_NEON_RECT_OUTSIDE_CUTOFF_SIZE = 127, /**< neon.rects[].outsideCutoff.size */
        EL_CFG_NEON_RECT_OUTSIDE_CUTOFF_SOFTNESS = 128, /**< neon.rects[].outsideCutoff.softness */
        EL_CFG_NEON_RECT_BLEND_SPACE = 129, /**< neon.rects[].blendSpace */
        EL_CFG_NEON_RECT_HUE_ROTATION_RATE = 130, /**< neon.rects[].hueRotationRate */
        EL_CFG_NEON_RECT_COLOR_TRANSITION_DURATION = 131, /**< neon.rects[].colorTransitionDuration */
        EL_CFG_NEON_RECT_STOP_POSITION = 200, /**< neon.rects[].colorStops[].position */
        EL_CFG_NEON_RECT_STOP_COLOR = 201, /**< neon.rects[].colorStops[].color */
        EL_CFG_NEON_RECT_ARC_START = 300, /**< neon.rects[].arcs[].start */
        EL_CFG_NEON_RECT_ARC_LENGTH = 301, /**< neon.rects[].arcs[].length */
        EL_CFG_NEON_RECT_ARC_INTENSITY = 302, /**< neon.rects[].arcs[].intensity */
        EL_CFG_NEON_RECT_ARC_BLEND_SPACE = 303, /**< neon.rects[].arcs[].blendSpace */
        EL_CFG_NEON_RECT_ARC_STOP_POSITION = 304, /**< neon.rects[].arcs[].colorStops[].position */
        EL_CFG_NEON_RECT_ARC_STOP_COLOR = 305, /**< neon.rects[].arcs[].colorStops[].color */
        EL_CFG_NEON_RECT_ARC_ID = 306, /**< neon.rects[].arcs[].id (read-only identity) */
        EL_CFG_NEON_RECT_SEGMENT_POSITION = 400, /**< neon.rects[].segmentBoosts[].position */
        EL_CFG_NEON_RECT_SEGMENT_LENGTH = 401, /**< neon.rects[].segmentBoosts[].length */
        EL_CFG_NEON_RECT_SEGMENT_BOOST = 402, /**< neon.rects[].segmentBoosts[].boost */
        EL_CFG_NEON_RECT_SEGMENT_BLEND_SPACE = 403, /**< neon.rects[].segmentBoosts[].blendSpace */
        EL_CFG_NEON_RECT_SEGMENT_STOP_POSITION = 404, /**< neon.rects[].segmentBoosts[].colorStops[].position */
        EL_CFG_NEON_RECT_SEGMENT_STOP_COLOR = 405, /**< neon.rects[].segmentBoosts[].colorStops[].color */
        EL_CFG_NEON_RECT_SEGMENT_ID = 406, /**< neon.rects[].segmentBoosts[].id (read-only identity) */
        EL_CFG_NEON_RECT_PRESERVED_ID = 500, /**< neon.rects[].preservedSegmentBoosts[].id */
        EL_CFG_NEON_RECT_PRESERVED_POSITION = 501, /**< neon.rects[].preservedSegmentBoosts[].segment.position */
        EL_CFG_NEON_RECT_PRESERVED_LENGTH = 502, /**< neon.rects[].preservedSegmentBoosts[].segment.length */
        EL_CFG_NEON_RECT_PRESERVED_BOOST = 503, /**< neon.rects[].preservedSegmentBoosts[].segment.boost */
        EL_CFG_NEON_RECT_PRESERVED_BLEND_SPACE = 504, /**< neon.rects[].preservedSegmentBoosts[].segment.blendSpace */
        EL_CFG_NEON_RECT_PRESERVED_STOP_POSITION = 505, /**< neon.rects[].preservedSegmentBoosts[].segment.colorStops[].position */
        EL_CFG_NEON_RECT_PRESERVED_STOP_COLOR = 506, /**< neon.rects[].preservedSegmentBoosts[].segment.colorStops[].color */
        EL_CFG_DEBUG_ENABLE = 600, /**< debug.enable */
        EL_CFG_DEBUG_SHOW_GRADIENT_LUT = 601, /**< debug.showGradientLUT */
        EL_CFG_DEBUG_SHOW_COLOR_STOPS = 602, /**< debug.showColorStops */
        EL_CFG_DEBUG_SHOW_WIREFRAME = 603, /**< debug.showWireframe */
        EL_CFG_DEBUG_WIREFRAME_COLOR = 604, /**< debug.wireframeColor */
        EL_CFG_DEBUG_SHOW_SHARED_BUFFER = 605, /**< debug.showSharedBuffer */
        EL_CFG_DEBUG_SHARED_BUFFER_INSET_SIZE = 606, /**< debug.sharedBufferInsetSize */
        EL_CFG_DEBUG_OPAQUE_ONLY = 607, /**< debug.opaqueOnly */
        EL_CFG_DROPLETS_ENABLE = 700, /**< droplets.enable */
        EL_CFG_DROPLETS_AMOUNT = 701, /**< droplets.amount */
        EL_CFG_DROPLETS_SPEED = 702, /**< droplets.speed */
        EL_CFG_DROPLETS_LANES = 703, /**< droplets.lanes */
        EL_CFG_DROPLETS_BAND_WIDTH = 704, /**< droplets.bandWidth */
        EL_CFG_DROPLETS_BAND_OFFSET = 705, /**< droplets.bandOffset */
        EL_CFG_DROPLETS_TINT = 706, /**< droplets.tint */
        EL_CFG_LENS_FLARE_ENABLE = 800, /**< lensFlare.enable */
        EL_CFG_LENS_FLARE_PERIMETER_POSITION = 801, /**< lensFlare.perimeterPosition */
        EL_CFG_LENS_FLARE_PERIMETER_OFFSET = 802, /**< lensFlare.perimeterOffset */
        EL_CFG_LENS_FLARE_SIZE = 803, /**< lensFlare.size */
        EL_CFG_LENS_FLARE_COLOR = 804, /**< lensFlare.color */
        EL_CFG_LENS_FLARE_INTENSITY = 805, /**< lensFlare.intensity */
        EL_CFG_LENS_FLARE_SPREAD = 806, /**< lensFlare.spread */
        EL_CFG_LENS_FLARE_GHOST_SPACING = 807, /**< lensFlare.ghostSpacing */
        EL_CFG_LENS_FLARE_GHOST_SIZE = 808, /**< lensFlare.ghostSize */
        EL_CFG_LENS_FLARE_GHOST_OFFSET = 809, /**< lensFlare.ghostOffset */
        EL_CFG_LENS_FLARE_GHOST_COLOR = 810, /**< lensFlare.ghostColor */
        EL_CFG_LENS_FLARE_GHOST_TINT = 811, /**< lensFlare.ghostTint */
        EL_CFG_LENS_FLARE_FLARE_CENTER = 812, /**< lensFlare.flareCenter */
        EL_CFG_LENS_FLARE_RAY_DENSITY = 813, /**< lensFlare.rayDensity */
        EL_CFG_LENS_FLARE_ROTATION_RATE = 814, /**< lensFlare.rotationRate */
        EL_CFG_LENS_FLARE_RESOLUTION_SCALE = 815, /**< lensFlare.resolutionScale */
        EL_CFG_SPOTLIGHT_ENABLE = 900, /**< spotlight.enable */
        EL_CFG_SPOTLIGHT_RESOLUTION_SCALE = 901, /**< spotlight.resolutionScale */
        EL_CFG_SPOTLIGHT_CLIP_AREA_POSITION = 910, /**< spotlight.clipArea.position */
        EL_CFG_SPOTLIGHT_CLIP_AREA_WIDTH = 911, /**< spotlight.clipArea.width */
        EL_CFG_SPOTLIGHT_CLIP_AREA_HEIGHT = 912, /**< spotlight.clipArea.height */
        EL_CFG_SPOTLIGHT_CLIP_AREA_CORNER_RADIUS = 913, /**< spotlight.clipArea.cornerRadius */
        EL_CFG_SPOTLIGHT_CLIP_AREA_EDGE_SOFTNESS = 914, /**< spotlight.clipArea.edgeSoftness */
        EL_CFG_SPOTLIGHT_CLIP_AREA_MODE = 915, /**< spotlight.clipArea.mode */
        EL_CFG_SPOTLIGHT_LAMP_POSITION = 920, /**< spotlight.lamps[].position */
        EL_CFG_SPOTLIGHT_LAMP_ANGLE = 921, /**< spotlight.lamps[].angle */
        EL_CFG_SPOTLIGHT_LAMP_BEAM_ANGLE = 922, /**< spotlight.lamps[].beamAngle */
        EL_CFG_SPOTLIGHT_LAMP_THROW_LENGTH = 923, /**< spotlight.lamps[].throwLength */
        EL_CFG_SPOTLIGHT_LAMP_SPREAD_FALLOFF = 924, /**< spotlight.lamps[].spreadFalloff */
        EL_CFG_SPOTLIGHT_LAMP_APERTURE_WIDTH = 925, /**< spotlight.lamps[].apertureWidth */
        EL_CFG_SPOTLIGHT_LAMP_SOFTNESS = 926, /**< spotlight.lamps[].softness */
        EL_CFG_SPOTLIGHT_LAMP_INTENSITY = 927, /**< spotlight.lamps[].intensity */
        EL_CFG_SPOTLIGHT_LAMP_BLOOM = 928, /**< spotlight.lamps[].bloom */
        EL_CFG_SPOTLIGHT_LAMP_BLOOM_RADIUS = 929, /**< spotlight.lamps[].bloomRadius */
        EL_CFG_SPOTLIGHT_LAMP_COLOR_TEMP = 930, /**< spotlight.lamps[].colorTemp */
        EL_CFG_SPOTLIGHT_LAMP_TINT = 931, /**< spotlight.lamps[].tint */
        EL_CFG_SPOTLIGHT_LAMP_ENABLE = 932, /**< spotlight.lamps[].enable */
        EL_CFG_SPOTLIGHT_LAMP_CLIPPED = 933 /**< spotlight.lamps[].clipped */
    } el_field_e;

    /** @brief The value type of a field; selects which typed call reads and writes it.
     *  @details BOOL: el_effect_get/set_bool. INT, UINT and ENUM: _i32 (a UINT must
     *           fit in 0 .. INT32_MAX; the preserved segment id does in practice).
     *           FLOAT: _f32. VEC2 / VEC3 / VEC4: _vec2 / _vec3 / _vec4 (a colour is
     *           a VEC4, a position a VEC2). A call whose type does not match the
     *           field is refused with @ref EL_ERROR_TYPE_MISMATCH. */
    typedef enum el_field_type_e
    {
        EL_FIELD_TYPE_BOOL = 0,
        EL_FIELD_TYPE_INT = 1,
        EL_FIELD_TYPE_UINT = 2,
        EL_FIELD_TYPE_FLOAT = 3,
        EL_FIELD_TYPE_VEC2 = 4,
        EL_FIELD_TYPE_VEC3 = 5,
        EL_FIELD_TYPE_VEC4 = 6,
        EL_FIELD_TYPE_ENUM = 7
    } el_field_type_e;

    /** @brief Which vector a field sits under; selects which indices of
     *         @ref el_field_index_t address it. */
    typedef enum el_collection_e
    {
        EL_COLLECTION_NONE = 0,               /**< No vector: neon.enable, debug.*, droplets.* ... No index is read. */
        EL_COLLECTION_NEON_RECTS = 1,         /**< neon.rects[rect]. Only rect 0 is addressable and its count is fixed (see below). */
        EL_COLLECTION_ARCS = 2,               /**< neon.rects[rect].arcs[item] */
        EL_COLLECTION_SEGMENTS = 3,           /**< neon.rects[rect].segmentBoosts[item] */
        EL_COLLECTION_PRESERVED_SEGMENTS = 4, /**< neon.rects[rect].preservedSegmentBoosts[item]; resize refused (use el_effect_acquire/release_preserved_segment) */
        EL_COLLECTION_RECT_STOPS = 5,         /**< neon.rects[rect].colorStops[stop] */
        EL_COLLECTION_ARC_STOPS = 6,          /**< neon.rects[rect].arcs[item].colorStops[stop] */
        EL_COLLECTION_SEGMENT_STOPS = 7,      /**< neon.rects[rect].segmentBoosts[item].colorStops[stop] */
        EL_COLLECTION_PRESERVED_STOPS = 8,    /**< neon.rects[rect].preservedSegmentBoosts[item].segment.colorStops[stop] */
        EL_COLLECTION_LAMPS = 9               /**< spotlight.lamps[item] */
    } el_collection_e;

    /** @brief The indices that address a field inside its collections.
     *  @details Only the indices the field's collection uses are read; the
     *           others are ignored. @c rect is the neon rect (only 0 is
     *           accepted: the C ABI addresses the first rect, see the note on
     *           el_effect_set_bool), @c item an arc / segment / preserved
     *           segment / lamp, @c stop a colour stop of the rect, arc or
     *           segment. For the PRESERVED collections @c item is the pool SLOT
     *           in el_effect_set_* / get_*, but the entry's stable ID in
     *           @ref el_animation_bind (until B6 merges the pools). Every function takes a @c const el_field_index_t * and
     *           treats NULL as all zero, so a field outside every collection
     *           passes NULL. Out of range is refused, never clamped. */
    typedef struct el_field_index_t
    {
        int32_t rect;
        int32_t item;
        int32_t stop;
    } el_field_index_t;

    /** @brief A widget hint for a UI drawing a field from its description, for
     *         where the type and range alone pick the wrong control.
     *  @details Mirrors the C++ FieldHint (parity asserted in capi-internal.h).
     *           NONE: draw from type, range and enum names. COLOR: a VEC3 / VEC4
     *           colour in [0, 1], a picker. COLOR_HDR: a colour that may exceed 1
     *           (lens-flare colour and ghost colour, a lamp's tint), a picker with an HDR readout.
     *           APP_POSITION: a VEC2 in app pixels (origin top-left, +y down);
     *           the field has ONE soft range, so a UI ranges x over the
     *           viewport's width and y over its height itself. */
    typedef enum el_field_hint_e
    {
        EL_FIELD_HINT_NONE = 0,
        EL_FIELD_HINT_COLOR = 1,
        EL_FIELD_HINT_COLOR_HDR = 2,
        EL_FIELD_HINT_APP_POSITION = 3
    } el_field_hint_e;

    /** @brief What the library knows about one field.
     *  @details Layout, for P-Invoke / FFI hosts (every member is naturally
     *           aligned; offsets on a 64-bit target, size 72 with 4 bytes of
     *           tail padding): @c path 0 (pointer, 8), @c type 8 (int32),
     *           @c collection 12 (int32), @c min 16, @c max 24, @c softMin 32,
     *           @c softMax 40 (doubles), @c enumCount 48 (int32), @c readOnly 52
     *           (int32), @c help 56 (pointer, 8), @c hint 64 (int32).
     *           @c type, @c collection and @c hint hold @ref el_field_type_e,
     *           @ref el_collection_e and @ref el_field_hint_e values but are plain
     *           int32 on the wire. */
    typedef struct el_field_info_t
    {
        const char *path;         /**< Dotted C++ path, [] where a collection is entered. Static storage, ASCII. */
        int32_t type;             /**< An @ref el_field_type_e. */
        int32_t collection;       /**< An @ref el_collection_e. */
        double min;               /**< Valid range, per component for a VEC; what a set accepts. +/- FLT_MAX where unbounded (INT_MAX for an INT). */
        double max;
        double softMin;           /**< Useful range, for a UI's control; never enforced. min <= softMin <= softMax <= max. */
        double softMax;
        int32_t enumCount;        /**< Values of an ENUM field (valid 0 .. enumCount - 1); 0 otherwise. */
        int32_t readOnly;         /**< Non-zero for identity the host never sets (the preserved segment id): every set is EL_ERROR_NOT_SUPPORTED. */
        const char *help;         /**< One ASCII sentence: what the field does and its unit; a UI's tooltip. Static storage, never empty. */
        int32_t hint;             /**< An @ref el_field_hint_e. */
    } el_field_info_t;

    /** @brief What the library knows about one collection.
     *  @details Layout (size 24 on a 64-bit target): @c path 0 (pointer, 8),
     *           @c usesRect 8, @c usesItem 12, @c cap 16 (int32 each), 4 bytes
     *           of tail padding. */
    typedef struct el_collection_info_t
    {
        const char *path;    /**< "neon.rects[].arcs" ... Static storage. */
        int32_t usesRect;    /**< Non-zero when the PARENT index @c rect addresses it. */
        int32_t usesItem;    /**< Non-zero when the PARENT index @c item addresses it. */
        int32_t cap;         /**< Largest size el_effect_resize accepts (MAX_NEON_RECTS, MAX_ARCS, MAX_SEGMENT_BOOSTS, SPOT_MAX_LAMPS; 128 for colour stops). */
        int32_t hasIds;      /**< Non-zero when its elements carry a read-only id (arcs, segments): el_effect_find_by_id serves it. */
    } el_collection_info_t;

    /* ======================================================================
     * Typed access to the STAGING config
     *
     * Same semantics throughout the C API: a set mutates the
     * staging Config only and reaches the effect in el_effect_update; a get
     * reads staging back. All of these touch no GL and are therefore allowed
     * BEFORE el_effect_init* (they need only a non-null effect).
     *
     * One place decides every refusal, from the field's descriptor; a refused
     * set leaves staging untouched and a refused get writes nothing:
     *   EL_ERROR_INVALID_HANDLE   effect NULL
     *   EL_ERROR_INVALID_PARAMETER unknown field, NULL value pointer, a NaN or
     *                             infinite value (any component), a negative index
     *   EL_ERROR_TYPE_MISMATCH    the call's type is not the field's
     *   EL_ERROR_OUT_OF_RANGE     a value (any component) outside [min, max] (an
     *                             ENUM outside 0 .. enumCount - 1), or an index past
     *                             the collection's current size
     *   EL_ERROR_NOT_SUPPORTED    a set of a read-only field (an arc's or segment's id,
     *                             or the preserved segment id: identity handed out
     *                             by el_effect_resize or el_effect_acquire_preserved_segment), or rect != 0: the C ABI addresses only the first
     *                             neon rect, by the owner's decision (the multi-rect
     *                             entry points were removed until the feature
     *                             settles)
     * A NULL @p index is all zero, and is accepted only for a field outside every
     * collection (collection NONE); a field in a collection with a NULL index is
     * EL_ERROR_INVALID_PARAMETER, so a forgotten index is an error, not element 0.
     * A set is idempotent: writing the value already held is a no-op.
     *
     * The @p field and @p collection parameters are plain int32 on the wire
     * (the el_field_e / el_collection_e enumerators name the values): a foreign
     * integer is range-checked here, never assumed to be an enumerator.
     *
     * Logging: a refusal for a caller error (null pointer, unknown field or
     * collection, type mismatch, bad or negative index, non-finite value,
     * read-only or unsupported) logs at ERROR; a plain out-of-range value, an
     * index past the size, or a size past the cap logs at WARN, since
     * el_field_info / el_collection_info give the range up front.
     * ==================================================================== */

    EL_API el_result_e el_effect_set_bool(el_effect_handle_t effect, int32_t field, const el_field_index_t *index, el_bool_t value);
    EL_API el_result_e el_effect_get_bool(el_effect_handle_t effect, int32_t field, const el_field_index_t *index, el_bool_t *outValue);

    /** @brief INT, UINT and ENUM fields. A UINT above INT32_MAX reads back as EL_ERROR_OUT_OF_RANGE. */
    EL_API el_result_e el_effect_set_i32(el_effect_handle_t effect, int32_t field, const el_field_index_t *index, int32_t value);
    EL_API el_result_e el_effect_get_i32(el_effect_handle_t effect, int32_t field, const el_field_index_t *index, int32_t *outValue);

    EL_API el_result_e el_effect_set_f32(el_effect_handle_t effect, int32_t field, const el_field_index_t *index, float value);
    EL_API el_result_e el_effect_get_f32(el_effect_handle_t effect, int32_t field, const el_field_index_t *index, float *outValue);

    /** @brief Vector fields; @p value / @p outValue hold 2, 3 or 4 floats. */
    EL_API el_result_e el_effect_set_vec2(el_effect_handle_t effect, int32_t field, const el_field_index_t *index, const float *value);
    EL_API el_result_e el_effect_get_vec2(el_effect_handle_t effect, int32_t field, const el_field_index_t *index, float *outValue);
    EL_API el_result_e el_effect_set_vec3(el_effect_handle_t effect, int32_t field, const el_field_index_t *index, const float *value);
    EL_API el_result_e el_effect_get_vec3(el_effect_handle_t effect, int32_t field, const el_field_index_t *index, float *outValue);
    EL_API el_result_e el_effect_set_vec4(el_effect_handle_t effect, int32_t field, const el_field_index_t *index, const float *value);
    EL_API el_result_e el_effect_get_vec4(el_effect_handle_t effect, int32_t field, const el_field_index_t *index, float *outValue);

    /* ======================================================================
     * Collections
     * ==================================================================== */

    /** @brief Size of a collection. @p parent supplies the indices of the vectors
     *         above it (a rect for arcs, a rect and an arc for an arc's stops);
     *         NULL = all zero (accepted here: the parent indices are optional
     *         for a collection that needs none). EL_ERROR_OUT_OF_RANGE when a parent index is past its
     *         vector, EL_ERROR_INVALID_PARAMETER for EL_COLLECTION_NONE or a
     *         negative index, EL_ERROR_NOT_SUPPORTED for rect != 0. */
    EL_API el_result_e el_effect_get_count(el_effect_handle_t effect, int32_t collection, const el_field_index_t *parent, int32_t *outCount);

    /** @brief Resize a collection to @p n. New elements are default-constructed
     *         (the C++ default of the element; a colour stop is all zero), kept
     *         elements are untouched, a shrink drops the tail.
     *  @details Refused: n < 0 (EL_ERROR_INVALID_PARAMETER), n above the cap
     *           (EL_ERROR_OUT_OF_RANGE), EL_COLLECTION_NEON_RECTS and
     *           EL_COLLECTION_PRESERVED_SEGMENTS (EL_ERROR_NOT_SUPPORTED: one rect
     *           by the owner's decision, and the preserved pool is managed by
     *           el_effect_acquire_preserved_segment / release). Nothing changes
     *           on a refusal. */
    EL_API el_result_e el_effect_resize(el_effect_handle_t effect, int32_t collection, const el_field_index_t *parent, int32_t n);

    /** @brief Erase one element of a collection; the later elements shift down.
     *  @details The other half of el_effect_resize: an element's id is read-only
     *           (EL_CFG_NEON_RECT_ARC_ID / _SEGMENT_ID), so a host cannot remove
     *           element k by copying later ones down and shrinking - ids must stay
     *           with their lights - and this call is the way to remove a middle one.
     *           @p parent is as for el_effect_get_count; @p index is the element's
     *           index in that vector. Refused, nothing changing:
     *           EL_ERROR_INVALID_HANDLE (effect NULL), EL_ERROR_INVALID_PARAMETER
     *           (unknown collection, negative @p index or parent index),
     *           EL_ERROR_NOT_SUPPORTED (EL_COLLECTION_NEON_RECTS, rect != 0),
     *           EL_ERROR_OUT_OF_RANGE (a parent index or @p index past its vector).
     *           Indices after @p index move down by one; ids do not change. */
    EL_API el_result_e el_effect_erase(el_effect_handle_t effect, int32_t collection, const el_field_index_t *parent, int32_t index);

    /** @brief Index of the arc or segment carrying @p id.
     *  @details For EL_COLLECTION_ARCS and EL_COLLECTION_SEGMENTS (see
     *           el_collection_info_t::hasIds). Writes @p outIndex on success only.
     *           EL_ERROR_INVALID_HANDLE (effect NULL), EL_ERROR_INVALID_PARAMETER
     *           (NULL @p outIndex, unknown collection, @p id 0 - 0 means "no
     *           identity" - or a negative parent index), EL_ERROR_NOT_SUPPORTED (a
     *           collection without ids, rect != 0), EL_ERROR_OUT_OF_RANGE (a
     *           parent index past its vector, or NO light carries @p id: an absent
     *           id is a miss like an index past the size, which a host tells apart
     *           from a bad call). The index is valid until the next erase or
     *           resize. A host adds a light with el_effect_resize (n + 1) and reads
     *           the new light's id from the id field at index n. */
    EL_API el_result_e el_effect_find_by_id(el_effect_handle_t effect, int32_t collection, const el_field_index_t *parent,
                                            uint32_t id, int32_t *outIndex);

    /* ======================================================================
     * Introspection (no effect needed)
     * ==================================================================== */

    /** @brief Number of fields. */
    EL_API el_result_e el_field_count(int32_t *outCount);
    /** @brief The @p i-th field, in id order. EL_ERROR_INVALID_PARAMETER past the count. */
    EL_API el_result_e el_field_at(int32_t i, int32_t *outField);
    /** @brief Describe a field. EL_ERROR_INVALID_PARAMETER for a value that names none. */
    EL_API el_result_e el_field_info(int32_t field, el_field_info_t *outInfo);
    /** @brief The display name of one value of an ENUM field ("Clockwise", "Keep inside").
     *  @details Static storage, ASCII, in value order; the combo-box text. The
     *           value is 0 .. enumCount - 1 (@ref el_field_info). Refusals leave
     *           @p outName untouched: EL_ERROR_INVALID_PARAMETER for a NULL
     *           @p outName or a field that names none (as el_field_info),
     *           EL_ERROR_TYPE_MISMATCH for a field that is not an ENUM (as a typed
     *           get of the wrong type), EL_ERROR_OUT_OF_RANGE for a value outside
     *           0 .. enumCount - 1. */
    EL_API el_result_e el_field_enum_name(int32_t field, int32_t value, const char **outName);
    /** @brief Describe a collection (not EL_COLLECTION_NONE). */
    EL_API el_result_e el_collection_info(int32_t collection, el_collection_info_t *outInfo);

#ifdef __cplusplus
} // extern "C"
#endif

#endif // _EL_FIELD_H_
