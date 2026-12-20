#ifndef _EDGE_LIGHTING_CONFIG_FIELDS_H_
#define _EDGE_LIGHTING_CONFIG_FIELDS_H_

#include "core/config.h"

#include <cstddef>
#include <cstdint>
#include <limits>

namespace EdgeLighting
{
    /// The field table: ONE descriptor per LEAF field of @ref Config, written by
    /// hand (R2 of docs/design/architecture-redesign-plan.md). It is the single
    /// machine-readable list of what a Config holds, so that later steps can
    /// derive from it what is hand-mirrored today: equality (B2), the C ABI
    /// (B3), the demo UI (B4) and the animations' bindings (B5).
    ///
    /// A "leaf" is a value with no members of its own: a bool, an int, a float,
    /// a glm vector or an enum. Structs (RectGeometry, Cutoff, ...) and the
    /// vectors that hold collections (rects, arcs, segmentBoosts,
    /// colorStops, lamps) are not leaves; their leaves
    /// are described under a dotted path, with [] marking a collection.
    ///
    /// C++17 cannot enumerate a struct's members, so nothing in the compiler
    /// proves the table covers them. Two checks stand in: the size tripwire in
    /// tests/config-fields-test.cpp (a static_assert per Config sub-struct; it
    /// catches most additions, NOT one that fits in a struct's padding) and the
    /// completeness ctest, tools/check-config-fields.py, which dumps config.h's
    /// record layouts with clang, expands them to leaf paths and fails on any
    /// path the table lacks or has extra. The ctest is the real check.

    /// Identity of one leaf. The values are fixed numbers, grouped in blocks
    /// with gaps per layer so a mirror (B3's el_field_e) can be append-only: a
    /// new field takes the next free value of its block, an existing value is
    /// never reused or renumbered. There is no "count" value; the table's size
    /// is GetFieldDescriptors.
    typedef enum class FieldId : uint16_t
    {
        // --- neon layer: 0.. ---
        NEON_ENABLE = 0,
        NEON_RESOLUTION_SCALE = 1,

        // --- shapes (E1; one Shape, addressed by FieldIndex::item): 50.. ---
        // The rect geometry ids 100..104 and the glow side ids 121, 122 were
        // retired when these moved here; they are never reused.
        SHAPE_ID = 50, ///< read-only identity (B6)
        SHAPE_ENABLE = 51,
        SHAPE_GEOMETRY_WIDTH = 52,
        SHAPE_GEOMETRY_HEIGHT = 53,
        SHAPE_GEOMETRY_POSITION = 54,
        SHAPE_GEOMETRY_CORNER_RADIUS = 55,
        SHAPE_GEOMETRY_WINDING = 56,
        SHAPE_GLOW_SIDE = 57,
        SHAPE_GLOW_SIDE_SOFTNESS = 58,

        // --- neon rect (one NeonRectConfig, addressed by FieldIndex::rect): 100.. ---
        NEON_RECT_ENABLE = 105,
        NEON_RECT_NUM_SAMPLES = 106,
        NEON_RECT_GRADIENT_LUT_SIZE = 107,
        NEON_RECT_OPAQUE_MODE = 108,
        NEON_RECT_OPAQUE_COLOR = 109,
        NEON_RECT_OPAQUE_INSIDE_CUTOFF_ENABLE = 110,
        NEON_RECT_OPAQUE_INSIDE_CUTOFF_SIZE = 111,
        NEON_RECT_OPAQUE_INSIDE_CUTOFF_SOFTNESS = 112,
        NEON_RECT_OPAQUE_OUTSIDE_CUTOFF_ENABLE = 113,
        NEON_RECT_OPAQUE_OUTSIDE_CUTOFF_SIZE = 114,
        NEON_RECT_OPAQUE_OUTSIDE_CUTOFF_SOFTNESS = 115,
        NEON_RECT_LINE_WIDTH = 116,
        NEON_RECT_FILAMENT_FALLOFF = 117,
        NEON_RECT_INTENSITY = 118,
        NEON_RECT_GLOW_RADIUS = 119,
        NEON_RECT_BLOOM_STRENGTH = 120,
        NEON_RECT_INSIDE_CUTOFF_ENABLE = 123,
        NEON_RECT_INSIDE_CUTOFF_SIZE = 124,
        NEON_RECT_INSIDE_CUTOFF_SOFTNESS = 125,
        NEON_RECT_OUTSIDE_CUTOFF_ENABLE = 126,
        NEON_RECT_OUTSIDE_CUTOFF_SIZE = 127,
        NEON_RECT_OUTSIDE_CUTOFF_SOFTNESS = 128,
        NEON_RECT_BLEND_SPACE = 129,
        NEON_RECT_HUE_ROTATION_RATE = 130,
        NEON_RECT_COLOR_TRANSITION_DURATION = 131,
        NEON_RECT_SHAPE_ID = 132,

        // --- neon rect's own colour stops (FieldIndex::rect, ::stop): 200.. ---
        NEON_RECT_STOP_POSITION = 200,
        NEON_RECT_STOP_COLOR = 201,

        // --- arcs (FieldIndex::rect, ::item) and their stops (+ ::stop): 300.. ---
        NEON_RECT_ARC_START = 300,
        NEON_RECT_ARC_LENGTH = 301,
        NEON_RECT_ARC_INTENSITY = 302,
        NEON_RECT_ARC_BLEND_SPACE = 303,
        NEON_RECT_ARC_STOP_POSITION = 304,
        NEON_RECT_ARC_STOP_COLOR = 305,
        NEON_RECT_ARC_ID = 306, ///< read-only identity (B6)

        // --- segment boosts (rect, item) and their stops (+ stop): 400.. ---
        NEON_RECT_SEGMENT_POSITION = 400,
        NEON_RECT_SEGMENT_LENGTH = 401,
        NEON_RECT_SEGMENT_BOOST = 402,
        NEON_RECT_SEGMENT_BLEND_SPACE = 403,
        NEON_RECT_SEGMENT_STOP_POSITION = 404,
        NEON_RECT_SEGMENT_STOP_COLOR = 405,
        NEON_RECT_SEGMENT_ID = 406, ///< read-only identity (B6)

        // --- debug: 600.. ---
        DEBUG_ENABLE = 600,
        DEBUG_SHOW_GRADIENT_LUT = 601,
        DEBUG_SHOW_COLOR_STOPS = 602,
        DEBUG_SHOW_WIREFRAME = 603,
        DEBUG_WIREFRAME_COLOR = 604,
        DEBUG_SHOW_SHARED_BUFFER = 605,
        DEBUG_SHARED_BUFFER_INSET_SIZE = 606,
        DEBUG_OPAQUE_ONLY = 607,
        DEBUG_SHAPE = 608,
        DEBUG_RECT = 609,

        // --- droplets: 700.. ---
        DROPLETS_ENABLE = 700,
        DROPLETS_AMOUNT = 701,
        DROPLETS_SPEED = 702,
        DROPLETS_LANES = 703,
        DROPLETS_BAND_WIDTH = 704,
        DROPLETS_BAND_OFFSET = 705,
        DROPLETS_TINT = 706,
        DROPLETS_FOLLOW_SHAPE = 707,

        // --- lens flare: 800.. ---
        LENS_FLARE_ENABLE = 800,
        LENS_FLARE_PERIMETER_POSITION = 801,
        LENS_FLARE_PERIMETER_OFFSET = 802,
        LENS_FLARE_SIZE = 803,
        LENS_FLARE_COLOR = 804,
        LENS_FLARE_INTENSITY = 805,
        LENS_FLARE_SPREAD = 806,
        LENS_FLARE_GHOST_SPACING = 807,
        LENS_FLARE_GHOST_SIZE = 808,
        LENS_FLARE_GHOST_OFFSET = 809,
        LENS_FLARE_GHOST_COLOR = 810,
        LENS_FLARE_GHOST_TINT = 811,
        LENS_FLARE_FLARE_CENTER = 812,
        LENS_FLARE_RAY_DENSITY = 813,
        LENS_FLARE_ROTATION_RATE = 814,
        LENS_FLARE_RESOLUTION_SCALE = 815,
        LENS_FLARE_FOLLOW_SHAPE = 816,

        // --- spotlight layer, clip area and lamps: 900.. ---
        SPOTLIGHT_ENABLE = 900,
        SPOTLIGHT_RESOLUTION_SCALE = 901,
        SPOTLIGHT_CLIP_FOLLOWS_SHAPE = 902,
        SPOTLIGHT_CLIP_SHAPE = 903,
        SPOTLIGHT_CLIP_AREA_POSITION = 910,
        SPOTLIGHT_CLIP_AREA_WIDTH = 911,
        SPOTLIGHT_CLIP_AREA_HEIGHT = 912,
        SPOTLIGHT_CLIP_AREA_CORNER_RADIUS = 913,
        SPOTLIGHT_CLIP_AREA_EDGE_SOFTNESS = 914,
        SPOTLIGHT_CLIP_AREA_MODE = 915,
        SPOTLIGHT_LAMP_POSITION = 920,
        SPOTLIGHT_LAMP_ANGLE = 921,
        SPOTLIGHT_LAMP_BEAM_ANGLE = 922,
        SPOTLIGHT_LAMP_THROW_LENGTH = 923,
        SPOTLIGHT_LAMP_SPREAD_FALLOFF = 924,
        SPOTLIGHT_LAMP_APERTURE_WIDTH = 925,
        SPOTLIGHT_LAMP_SOFTNESS = 926,
        SPOTLIGHT_LAMP_INTENSITY = 927,
        SPOTLIGHT_LAMP_BLOOM = 928,
        SPOTLIGHT_LAMP_BLOOM_RADIUS = 929,
        SPOTLIGHT_LAMP_COLOR_TEMP = 930,
        SPOTLIGHT_LAMP_TINT = 931,
        SPOTLIGHT_LAMP_ENABLE = 932,
        SPOTLIGHT_LAMP_CLIPPED = 933
    } FieldId;

    /// The C++ type of a leaf, which is also how @c FieldDescriptor::locate's
    /// result is to be read.
    typedef enum class FieldType
    {
        BOOL,  ///< bool
        INT,   ///< int
        UINT,  ///< uint32_t (Arc::id, SegmentBoost::id, Shape::id and the shape references)
        FLOAT, ///< float
        VEC2,  ///< glm::vec2
        VEC3,  ///< glm::vec3
        VEC4,  ///< glm::vec4
        ENUM   ///< an enum class; stored as its int-sized underlying value, 0 .. enumCount-1
    } FieldType;

    /// Which vector a leaf sits under. The indices that address it are a
    /// FieldIndex: @c rect for everything below NEON_RECTS, @c item for the
    /// arc / segment / lamp, @c stop for a colour stop.
    typedef enum class FieldCollection
    {
        NONE,               ///< No collection: Config's own layers (neon.enable, debug.*, ...)
        NEON_RECTS,         ///< neon.rects[rect].<leaf>
        ARCS,               ///< neon.rects[rect].arcs[item].<leaf>
        SEGMENTS,           ///< neon.rects[rect].segmentBoosts[item].<leaf>
        RECT_STOPS,         ///< neon.rects[rect].colorStops[stop].<leaf>
        ARC_STOPS,          ///< neon.rects[rect].arcs[item].colorStops[stop].<leaf>
        SEGMENT_STOPS,      ///< neon.rects[rect].segmentBoosts[item].colorStops[stop].<leaf>
        LAMPS,              ///< spotlight.lamps[item].<leaf>
        SHAPES              ///< shapes[item].<leaf> (E1; addressed by item, like a lamp)
    } FieldCollection;

    /// The indices a locator reads; the ones the field's collection does not use
    /// are ignored.
    typedef struct FieldIndex
    {
        int rect = 0; ///< Index into neon.rects
        int item = 0; ///< Index into arcs / segmentBoosts / lamps (an animation puts the light's id here instead, see FieldBoundAnimation)
        int stop = 0; ///< Index into a colorStops vector
    } FieldIndex;

    /// The struct that DIRECTLY holds a leaf, whatever its path: the unit a
    /// per-struct operator== is written over (B2). A Cutoff or a ColorStop sits
    /// under several parents (four cutoffs, three colour-stop vectors); its owner
    /// is CUTOFF / COLOR_STOP and the path says which parent.
    typedef enum class FieldOwner
    {
        NEON,             ///< NeonConfig
        NEON_RECT,        ///< NeonRectConfig
        RECT_GEOMETRY,    ///< RectGeometry
        CUTOFF,           ///< Cutoff
        COLOR_STOP,       ///< ColorStop
        ARC,              ///< Arc
        SEGMENT_BOOST,    ///< SegmentBoost
        DEBUG_CONFIG,     ///< DebugConfig
        DROPLETS,         ///< DropletsConfig
        LENS_FLARE,       ///< LensFlareConfig
        SPOTLIGHT,        ///< SpotlightConfig
        CLIP_AREA,        ///< ClipArea
        SPOT_LIGHT,       ///< SpotLight
        SHAPE,            ///< Shape
        CONFIG            ///< Config itself: it has no leaves, only the shape list and the five layer structs as children
    } FieldOwner;

    /// Number of FieldOwner values (CONFIG is the last).
    constexpr int FIELD_OWNER_COUNT = static_cast<int>(FieldOwner::CONFIG) + 1;

    /// A widget hint for a UI that draws a field from the table (B4), for the
    /// places where the field's type and range alone pick the wrong control. A
    /// hint is added only where a real widget in the demos needs it: nothing
    /// here is speculative, and a field with no row below is drawn from its
    /// type, range and enumNames alone.
    typedef enum class FieldHint : uint8_t
    {
        /// Draw from the type and range: a checkbox, a slider, a combo, a vector of sliders.
        NONE = 0,
        /// A VEC3 or VEC4 that is a colour in [0, 1] (alpha, if a VEC4, is shown
        /// as a preview or a bar): a colour picker, not three unrelated sliders.
        /// Needed because a VEC4 is also a plain 4-vector in principle, and the
        /// table's range for a colour can be unbounded above (droplets.tint) while
        /// the picker stays in [0, 1].
        COLOR,
        /// A colour that may exceed 1 (lensFlare.color, lensFlare.ghostColor, a
        /// lamp's tint): a picker with the HDR flag and float readout. Values above
        /// 1 are legal and brighten the result (the lamp folds it into its bound,
        /// the ghost table into each ghost's colour).
        COLOR_HDR,
        /// A VEC2 in app pixels, origin top-left, +y down (the rect's position,
        /// a lamp's, the clip area's). The table has ONE soft range per field,
        /// which cannot say that x runs over the viewport's width and y over its
        /// height - the demos range them differently - so the UI ranges each axis
        /// itself and keeps the table's range as the fallback for a host that
        /// has no viewport.
        APP_POSITION
    } FieldHint;

    /// Marks a side of min / max as unbounded. Finite on purpose: exactly
    /// +/- FLT_MAX (not infinity, and not a hair below it, so every finite float
    /// is inside an unbounded range); an INT field's unbounded side is INT_MAX.
    /// A plain range check then needs no special case and a setter that refuses
    /// non-finite values needs none either.
    constexpr double FIELD_UNBOUNDED = static_cast<double>(std::numeric_limits<float>::max());

    /// One leaf of Config.
    ///
    /// Ranges, all per component for a VEC type and 0 / 1 for a BOOL (an ENUM is
    /// 0 .. enumCount - 1 and its min / max / softMin / softMax repeat that).
    /// They are doubles so that an INT and the uint32 id hold their bounds
    /// exactly:
    ///
    ///   min, max         - the VALID domain: what the library accepts and
    ///                      draws. The rule applied to every row: finite is always
    ///                      required; a bound is tighter than unbounded only where
    ///                      the library clamps the value away (a value past it
    ///                      draws the same as the bound), floors it, or breaks
    ///                      the output (the negatives of intensity, bloomStrength
    ///                      and spread). A value that WRAPS (a perimeter position,
    ///                      an angle) is accepted whole. A bound that depends on
    ///                      the scene (cornerRadius <= min(w, h) / 2) is not
    ///                      stated: the table has no scene. Where a floor sits
    ///                      above the field's own default (glowSideSoftness: 1 px
    ///                      against 0) the default wins - the default is always
    ///                      inside [min, max].
    ///   softMin, softMax - the USEFUL span: the "Range" column of
    ///                      docs/guides/config-reference.md where it gives one,
    ///                      else the demo's slider span for a field that has no
    ///                      ceiling. A UI sizes its control by it; it is never
    ///                      enforced. min <= softMin <= softMax <= max.
    ///
    /// There is NO default column. The default of a field is what @c locate reads
    /// from a default-constructed Config (or, for an element of a collection, a
    /// default-constructed element), so a default cannot drift from the struct.
    ///
    /// @c type is derived from the member's declared C++ type by the row macro,
    /// never written by hand, and the three locators are generated from the same
    /// row, so they cannot disagree with each other or with the type.
    typedef struct FieldDescriptor
    {
        FieldId id;
        /// Dotted path, [] where a collection is entered, naming the C++ members:
        /// "neon.rects[].arcs[].colorStops[].color".
        const char *path;
        FieldType type;
        FieldCollection collection;
        FieldOwner owner;
        double min;
        double max;
        double softMin;
        double softMax;
        /// Number of values of an ENUM field; 0 for every other type. Written by
        /// hand in the table and pinned there by a static_assert per enum type.
        int enumCount;
        /// For an ENUM: @c enumCount display-ready names in value order
        /// ("Clockwise", "Keep inside"), static storage, none null or empty;
        /// nullptr for every other type. The text of a combo box and of
        /// el_field_enum_name; the tests pin its length to @c enumCount.
        const char *const *enumNames;
        /// Which widget fits where type and range pick the wrong one.
        FieldHint hint;
        /// One sentence, ASCII, never empty: what the field does and its unit,
        /// from config.h's doc comment. A UI shows it as the field's tooltip.
        const char *help;
        /// Pointer to the leaf inside @p config, typed per @c type (an ENUM is a
        /// pointer to the enum class value), or nullptr when an index the field
        /// uses is negative or past its vector. Never undefined behaviour.
        void *(*locate)(Config &config, const FieldIndex &index);
        /// The same, for a const Config.
        const void *(*locateConst)(const Config &config, const FieldIndex &index);
        /// The leaf inside its direct @c owner object: @p owner is a pointer to
        /// the struct @c owner names (a Cutoff, a ColorStop, a NeonRectConfig, ...)
        /// and must not be null. What B2's per-struct operator== is written over.
        const void *(*locateIn)(const void *owner);
        /// True for a leaf that is IDENTITY, not configuration: the host never
        /// sets it, it can only read it: Arc::id and SegmentBoost::id (handed out
        /// by a resize and by util/light-ids.h).
        /// The C++ table still locates it like any other leaf (equality needs it);
        /// the C ABI's generic setters refuse it. Its range is the ids the pool can
        /// hand out (1 .. INT32_MAX), which a default element's 0 does not meet:
        /// a default element has no identity yet.
        bool readOnly = false;
    } FieldDescriptor;

    /// One member of a Config struct that is NOT a leaf: a struct member
    /// (geometry, a Cutoff, SpotlightConfig::clipArea,
    /// Config's five layers) or a vector (rects, colorStops, arcs, ...). Together
    /// with the leaf descriptors, one row per such member makes the table cover
    /// EVERY direct member of every struct in config.h, which is what B2's
    /// derived operator== folds over and what the completeness ctest checks.
    typedef struct FieldChild
    {
        FieldOwner parent; ///< The struct that directly holds the member
        const char *name;  ///< The member's C++ name inside @c parent
        /// Compares the member of two @c parent objects with the member type's
        /// own operator== (a vector: size, order and each element). Both
        /// arguments point at @c parent objects, never at the member.
        bool (*equal)(const void *a, const void *b);
    } FieldChild;

    /// Every non-leaf member, grouped by parent in no particular order.
    const FieldChild *GetFieldChildren(size_t &count);

    /// The C++ struct a FieldOwner names ("NeonRectConfig", "Cutoff", ...).
    const char *GetFieldOwnerName(FieldOwner owner);

    /// operator== of the struct @p owner names, derived from the table: every
    /// leaf descriptor owned by @p owner, compared by its typed value
    /// (float ==, so NaN != NaN and -0 == +0), then every FieldChild of it. @p a and @p b
    /// point at objects of that struct. The per-struct operator== in config.h
    /// are one call to this.
    bool FieldsEqual(FieldOwner owner, const void *a, const void *b);

    /// Bytes a leaf of @p type occupies (an ENUM is an int). What the equality
    /// fold compares per leaf; never 0 for a FieldType.
    size_t GetFieldTypeSize(FieldType type);

    /// Upper bound the C ABI puts on a colour-stop vector. NOTHING in the library
    /// bounds a stop list (the gradient LUT bakes any count), so this is chosen,
    /// not derived: generous for any hand-built gradient, small enough that a
    /// host's resize cannot allocate without limit. It is applied by
    /// @ref CollectionInfo::resize, never by C++ writers (animations, presets).
    constexpr int MAX_COLOR_STOPS = 128;

    /// One collection (one vector of Config) as the generic surface sees it: the
    /// parent indices that address it, its size and a resize, both in terms of a
    /// FieldIndex so a caller needs no knowledge of the nesting. The row for
    /// NONE does not exist (it is no vector).
    typedef struct CollectionInfo
    {
        FieldCollection collection;
        const char *name; ///< "neon.rects", "neon.rects[].arcs", ...
        /// Which indices of the PARENT address this vector: a rect for everything
        /// below NEON_RECTS, an item for the arc / segment stops.
        /// NEON_RECTS, LAMPS and SHAPES need neither.
        bool usesRect;
        bool usesItem;
        /// Largest size @c resize accepts: MAX_NEON_RECTS, MAX_ARCS,
        /// MAX_SEGMENT_BOOSTS, SPOT_MAX_LAMPS, MAX_SHAPES and MAX_COLOR_STOPS for the three
        /// stop vectors.
        int cap;
        /// Elements of the vector @p parent addresses, or -1 when a parent index
        /// is negative or past its vector. Only the indices usesRect / usesItem
        /// name are read.
        int (*count)(const Config &config, const FieldIndex &parent);
        /// Resizes that vector to @p n and returns true; false, changing
        /// nothing, when a parent index is out of range, @p n < 0 or @p n > cap.
        /// Elements added are the collection's DEFAULT ELEMENT: value-initialised
        /// (the C++ default) for every collection but the three colour-stop ones,
        /// whose new stop is position 0, colour (1, 1, 1, 1) - the seed the old
        /// per-field C ABI's count setters used, since a zero stop renders as
        /// "dark here" (the alpha is an emission scale). One rule for all three
        /// stop collections. Elements kept are untouched, a shrink drops the tail.
        /// For ARCS, SEGMENTS and SHAPES each element added also gets a fresh id (one past
        /// the highest live id, util/light-ids.h), one at a time, so growing an
        /// empty list gives 1, 2, 3.. and a grow after an erase continues from the
        /// highest.
        bool (*resize)(Config &config, const FieldIndex &parent, int n);
        /// Erases element @p index of the vector @p parent addresses, the later
        /// elements shifting down, and returns true; false, changing nothing, when
        /// a parent index or @p index is out of range. nullptr for NEON_RECTS (the
        /// rect group is not editable through the generic surface). Needed beside
        /// resize because an element's id is read-only: a host (or a panel) that
        /// removed element k by copying later elements down and shrinking would
        /// have to write ids, which it cannot - and an id must follow its light.
        bool (*erase)(Config &config, const FieldIndex &parent, int index);
        /// Index of the element carrying @p id in the vector @p parent addresses, or
        /// -1 when absent, @p id is 0 or a parent index is out of range. nullptr for
        /// a collection whose elements have no id (everything but ARCS, SHAPES and
        /// SEGMENTS).
        int (*findById)(const Config &config, const FieldIndex &parent, uint32_t id);
    } CollectionInfo;

    /// The row of @p collection, or nullptr for NONE or a value that names none.
    const CollectionInfo *GetCollectionInfo(FieldCollection collection);

    /// Number of FieldCollection values (SHAPES is the last).
    constexpr int FIELD_COLLECTION_COUNT = static_cast<int>(FieldCollection::SHAPES) + 1;

    /// The whole table, in FieldId order. @p count receives its length.
    const FieldDescriptor *GetFieldDescriptors(size_t &count);

    /// What @ref SanitizeConfig changes.
    typedef enum class SanitizeMode
    {
        CLAMP_TO_RANGE, ///< NaN, infinity and every value outside [min, max]
        NON_FINITE_ONLY ///< NaN and infinity only
    } SanitizeMode;

    /// Makes every numeric, writable leaf of @p config valid, collections included:
    /// a float NaN becomes the leaf's default (the default Config's value, or the
    /// default element a resize seeds for a leaf in a collection), an infinity
    /// becomes the row's max or min, and any other value outside [min, max] is
    /// clamped to it. Bools, enums and read-only identity leaves are untouched.
    /// Returns whether anything changed. Logs at WARN once per field per process;
    /// allocates nothing after its first call. The effect applies it to every
    /// config it is given (SetConfig) and to the animated config each frame.
    ///
    /// @p mode CLAMP_TO_RANGE (the default) does all of the above. NON_FINITE_ONLY
    /// replaces only NaN and infinity and leaves every finite value alone: what the
    /// effect applies to the ANIMATED config each frame, since a recipe may overshoot
    /// a row by float rounding (an arc length of 1.0033) and the renderers handle
    /// finite values.
    bool SanitizeConfig(Config &config, SanitizeMode mode = SanitizeMode::CLAMP_TO_RANGE);

    /// True when @ref SanitizeConfig would change @p config. Reads only.
    bool NeedsSanitizing(const Config &config, SanitizeMode mode = SanitizeMode::CLAMP_TO_RANGE);

    /// Points every shape reference whose non-zero id no entry of
    /// @c config.shapes has (a rect's @c shapeId, @c droplets.followShape,
    /// @c lensFlare.followShape, @c debug.shape, @c spotlight.clipShape) back
    /// to 0, "the first shape" - which is what such a reference already drew on.
    /// Without it a later grow that hands out the named id would silently move
    /// the layer onto the new shape (I123). 0 and valid ids are untouched.
    /// @return how many references were repointed.
    size_t RepointDanglingShapeReferences(Config &config);

    /// True when @ref RepointDanglingShapeReferences would change @p config.
    bool HasDanglingShapeReferences(const Config &config);

    /// Gives every shape whose non-zero id an EARLIER shape already carries (a
    /// copied shape) a fresh id, by the rule a grow uses. Nothing is repointed:
    /// every reference to the shared id stays with the first shape, so a copy
    /// never steals the layers that followed the original. @return how many
    /// shapes got a new id.
    size_t ResolveDuplicateShapeIds(Config &config);

    /// True when @ref ResolveDuplicateShapeIds would change @p config.
    bool HasDuplicateShapeIds(const Config &config);

    /// The descriptor of @p id, or nullptr for a value that names no field.
    const FieldDescriptor *FindField(FieldId id);

    /// The descriptor whose path is exactly @p path, or nullptr.
    const FieldDescriptor *FindField(const char *path);

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_CONFIG_FIELDS_H_
