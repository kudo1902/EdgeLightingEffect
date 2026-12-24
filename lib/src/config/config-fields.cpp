#include "config/config-fields.h"

#include "config/capacities.h" // MAX_ARCS, MAX_SEGMENT_BOOSTS, SPOT_MAX_LAMPS

#include "util/color-utils.h"
#include "util/light-ids.h"

#include <climits>
#include <cstring>
#include <type_traits>

namespace EdgeLighting
{
    namespace
    {
        // --- Enum value counts, pinned ----------------------------------------
        // enumCount is written by hand (the table is the one place that says how
        // many values a field takes). Each count sits next to a static_assert on
        // the type's LAST enumerator, so renaming or removing it stops the build
        // here. An enumerator appended after the last one is not seen by the
        // compiler: add it to the assert and the count together. The tests read
        // an enum leaf as an int, hence the size and underlying-type pins.
        constexpr int WINDING_COUNT = 2;
        static_assert(static_cast<int>(Winding::COUNTER_CLOCKWISE) + 1 == WINDING_COUNT,
                      "Winding changed: update WINDING_COUNT");
        constexpr int GLOW_SIDE_COUNT = 3;
        static_assert(static_cast<int>(GlowSide::OUTSIDE) + 1 == GLOW_SIDE_COUNT,
                      "GlowSide changed: update GLOW_SIDE_COUNT");
        constexpr int OPAQUE_MODE_COUNT = 5;
        static_assert(static_cast<int>(OpaqueMode::ALL) + 1 == OPAQUE_MODE_COUNT,
                      "OpaqueMode changed: update OPAQUE_MODE_COUNT");
        constexpr int BLEND_SPACE_COUNT = 3;
        static_assert(static_cast<int>(BlendSpace::HSL) + 1 == BLEND_SPACE_COUNT,
                      "BlendSpace changed: update BLEND_SPACE_COUNT");
        constexpr int CLIP_MODE_COUNT = 2;
        static_assert(static_cast<int>(ClipMode::KEEP_OUTSIDE) + 1 == CLIP_MODE_COUNT,
                      "ClipMode changed: update CLIP_MODE_COUNT");
        static_assert(std::is_same<std::underlying_type<Winding>::type, int>::value &&
                          std::is_same<std::underlying_type<GlowSide>::type, int>::value &&
                          std::is_same<std::underlying_type<OpaqueMode>::type, int>::value &&
                          std::is_same<std::underlying_type<BlendSpace>::type, int>::value &&
                          std::is_same<std::underlying_type<ClipMode>::type, int>::value,
                      "an enum no longer stores an int: the field table's readers assume it does");

        // --- Enum value names, pinned ------------------------------------------
        // Display-ready, in value order: what a generic UI puts in a combo and
        // what a field's enumNames hand a host. The size assert beside each
        // list holds its length to the count above (a list SHORTER than the count
        // is otherwise padded with nullptr, which the tests would also catch).
        const char *const WINDING_NAMES[] = {"Clockwise", "Counter-clockwise"};
        static_assert(sizeof(WINDING_NAMES) / sizeof(WINDING_NAMES[0]) == WINDING_COUNT, "WINDING_NAMES length");
        const char *const GLOW_SIDE_NAMES[] = {"Both", "Inside", "Outside"};
        static_assert(sizeof(GLOW_SIDE_NAMES) / sizeof(GLOW_SIDE_NAMES[0]) == GLOW_SIDE_COUNT, "GLOW_SIDE_NAMES length");
        const char *const OPAQUE_MODE_NAMES[] = {"None", "Outside", "Inside", "Both", "All"};
        static_assert(sizeof(OPAQUE_MODE_NAMES) / sizeof(OPAQUE_MODE_NAMES[0]) == OPAQUE_MODE_COUNT, "OPAQUE_MODE_NAMES length");
        const char *const BLEND_SPACE_NAMES[] = {"RGB", "HSV", "HSL"};
        static_assert(sizeof(BLEND_SPACE_NAMES) / sizeof(BLEND_SPACE_NAMES[0]) == BLEND_SPACE_COUNT, "BLEND_SPACE_NAMES length");
        const char *const CLIP_MODE_NAMES[] = {"Keep inside", "Keep outside"};
        static_assert(sizeof(CLIP_MODE_NAMES) / sizeof(CLIP_MODE_NAMES[0]) == CLIP_MODE_COUNT, "CLIP_MODE_NAMES length");

        // --- Bounds ------------------------------------------------------------
        constexpr double UNBOUNDED = FIELD_UNBOUNDED;                      // float: +/- FLT_MAX
        constexpr double INT_UNBOUNDED = static_cast<double>(INT_MAX);     // int: up to INT_MAX
        /// The slider span of a shape reference (an id): ids are one past the highest live one, so a
        /// handful of shapes keeps them small; a typed value may go as far as the hard range.
        constexpr double SHAPE_REF_SOFT_MAX = 64.0;

        // Finite maxima (I112, I119). A float that is merely finite can still reach
        // an int cast, an allocation or a pow with a value no frame needs, so every
        // row whose size, strength or count a renderer multiplies carries a hard max.
        // Positions, offsets, angles, perimeter positions, stop positions, rates and
        // durations stay unbounded on purpose: a host may accumulate them (a position
        // that wraps, an angle that keeps turning) and clamping one would change what
        // it draws. They only have to be finite, which SanitizeConfig already enforces.

        /// Width of the baked colour ring in texels. GLES 3.0 guarantees only
        /// GL_MAX_TEXTURE_SIZE >= 2048, so a wider ring may not upload on a conforming
        /// device; 256 already resolves any gradient. Equals ColorUtils::MAX_RING_SIZE.
        constexpr double RING_SIZE_LIMIT = static_cast<double>(ColorUtils::MAX_RING_SIZE);
        /// Droplet lanes across the band. The shader only divides the band by it, but
        /// a lane narrower than a pixel draws nothing, and 64 lanes of a 65536 px band
        /// is still 1024 px each.
        constexpr double LANES_LIMIT = static_cast<double>(Limits::DROPLET_LANES);
        /// Every non-negative length in pixels: larger than any display and than every
        /// soft max, small enough that sums and products of a few stay far inside int.
        constexpr double PIXEL_LIMIT = 65536.0;
        /// Every brightness / size multiplier: three orders above the largest soft max
        /// (10), so sums and products of a few stay finite in half float's float math.
        constexpr double GAIN_LIMIT = 1000.0;
        /// filamentFalloff: the shape exponent is 2 * falloff, 64 here. Past it the
        /// reach clamps to its 2 sigma floor and pow(reachSigmas, N) = 2 ^ 64 is the
        /// largest value neon-shade.glsl's pedestal forms; see FILAMENT_EXP_MAX in
        /// neon-tuning.h. 32 is far above the soft max (5).
        constexpr double FILAMENT_FALLOFF_LIMIT = 32.0;

        // --- Type by construction ---------------------------------------------
        // The row macro reads the member's declared type, so a row cannot name a
        // type its member does not have.
        template <typename T, typename = void>
        struct TypeOf
        {
            static_assert(std::is_enum<T>::value, "a Config leaf of a type the field table does not know");
            static constexpr FieldType value = FieldType::ENUM;
        };
        template <> struct TypeOf<bool> { static constexpr FieldType value = FieldType::BOOL; };
        template <> struct TypeOf<int> { static constexpr FieldType value = FieldType::INT; };
        template <> struct TypeOf<uint32_t> { static constexpr FieldType value = FieldType::UINT; };
        template <> struct TypeOf<float> { static constexpr FieldType value = FieldType::FLOAT; };
        template <> struct TypeOf<glm::vec2> { static constexpr FieldType value = FieldType::VEC2; };
        template <> struct TypeOf<glm::vec3> { static constexpr FieldType value = FieldType::VEC3; };
        template <> struct TypeOf<glm::vec4> { static constexpr FieldType value = FieldType::VEC4; };

        /// enumCount of a non-enum row: 0, and a build error on an enum member.
        template <typename T>
        constexpr int NonEnumCount()
        {
            static_assert(!std::is_enum<T>::value, "an enum member needs FIELD_ENUM");
            return 0;
        }
        /// enumCount of an enum row, and a build error on a member that is not one.
        template <typename T>
        constexpr int EnumCount(int count)
        {
            static_assert(std::is_enum<T>::value, "FIELD_ENUM on a member that is not an enum");
            return count;
        }
        template <typename T>
        constexpr double BoolRange(double value)
        {
            static_assert(std::is_same<T, bool>::value, "FIELD_BOOL on a member that is not a bool");
            return value;
        }

        // --- Owners ------------------------------------------------------------
        // One function per (parent, owner struct): the owner object of a leaf
        // inside a Config (const or not), or nullptr when an index is negative
        // or past its vector.

        template <typename V>
        auto ElementAt(V &items, int index) -> decltype(&items[0])
        {
            if (index < 0 || static_cast<size_t>(index) >= items.size())
            {
                return nullptr;
            }
            return &items[static_cast<size_t>(index)];
        }

        template <typename C> auto NeonOf(C &c, const FieldIndex &) { return &c.neon; }
        template <typename C> auto DebugOf(C &c, const FieldIndex &) { return &c.debug; }
        template <typename C> auto DropletsOf(C &c, const FieldIndex &) { return &c.droplets; }
        template <typename C> auto LensFlareOf(C &c, const FieldIndex &) { return &c.lensFlare; }
        template <typename C> auto SpotlightOf(C &c, const FieldIndex &) { return &c.spotlight; }
        template <typename C> auto ClipAreaOf(C &c, const FieldIndex &) { return &c.spotlight.clipArea; }
        template <typename C> auto LampOf(C &c, const FieldIndex &i) { return ElementAt(c.spotlight.lamps, i.item); }
        template <typename C> auto ShapeOf(C &c, const FieldIndex &i) { return ElementAt(c.shapes, i.item); }
        template <typename C> auto GeometryOf(C &c, const FieldIndex &i) { auto *shape = ShapeOf(c, i); return shape ? &shape->geometry : nullptr; }

        template <typename C> auto RectOf(C &c, const FieldIndex &i) { return c.GetNeonRect(i.rect); }

        // The members of one rect that are structs of their own.
#define OWNER_IN_RECT(name, member)                                          \
    template <typename C>                                                    \
    auto name(C &c, const FieldIndex &i)                                     \
    {                                                                        \
        auto *r = RectOf(c, i);                                              \
        return r ? &r->member : nullptr;                                     \
    }
        OWNER_IN_RECT(OpaqueInsideOf, opaqueInsideCutoff)
        OWNER_IN_RECT(OpaqueOutsideOf, opaqueOutsideCutoff)
        OWNER_IN_RECT(InsideOf, insideCutoff)
        OWNER_IN_RECT(OutsideOf, outsideCutoff)
#undef OWNER_IN_RECT

        // An element of one of the rect's vectors.
#define OWNER_ELEMENT(name, vector)                                          \
    template <typename C>                                                    \
    auto name(C &c, const FieldIndex &i)                                     \
    {                                                                        \
        auto *r = RectOf(c, i);                                              \
        return r ? ElementAt(r->vector, i.item) : nullptr;                   \
    }
        OWNER_ELEMENT(ArcOf, arcs)
        OWNER_ELEMENT(SegOf, segmentBoosts)
#undef OWNER_ELEMENT

        template <typename C>
        auto RectStopOf(C &c, const FieldIndex &i)
        {
            auto *r = RectOf(c, i);
            return r ? ElementAt(r->colorStops, i.stop) : nullptr;
        }

        // A colour stop of an owner's colorStops: the owner is found by the
        // function `owner`, the stop by i.stop.
#define OWNER_STOP(name, owner)                                              \
    template <typename C>                                                    \
    auto name(C &c, const FieldIndex &i)                                     \
    {                                                                        \
        auto *o = owner(c, i);                                               \
        return o ? ElementAt(o->colorStops, i.stop) : nullptr;               \
    }
        OWNER_STOP(ArcStopOf, ArcOf)
        OWNER_STOP(SegStopOf, SegOf)
#undef OWNER_STOP

        // --- The rows ------------------------------------------------------------
        // One macro per row generates the type, the enum count and all three
        // locators, so a row cannot disagree with itself:
        //   id, path     - the FieldId and the dotted path
        //   own          - the FieldOwner enumerator; OwnerT its C++ type
        //   ownerFn      - finds the owner object inside a Config
        //   member       - the leaf, a member of OwnerT
        //   coll         - the FieldCollection enumerator
#define FIELD_LOCATORS(OwnerT, ownerFn, member)                                                      \
    [](Config &c, const FieldIndex &i) -> void *                                                     \
    {                                                                                                \
        auto *o = ownerFn(c, i);                                                                     \
        static_assert(std::is_same<std::remove_pointer_t<decltype(o)>, OwnerT>::value,               \
                      "the owner function does not find an " #OwnerT);                               \
        return o ? static_cast<void *>(&o->member) : nullptr;                                        \
    },                                                                                               \
        [](const Config &c, const FieldIndex &i) -> const void *                                     \
    {                                                                                                \
        auto *o = ownerFn(c, i);                                                                     \
        return o ? static_cast<const void *>(&o->member) : nullptr;                                  \
    },                                                                                               \
        [](const void *owner) -> const void *                                                        \
    {                                                                                                \
        return &static_cast<const OwnerT *>(owner)->member;                                          \
    }

#define FIELD(id, path, own, OwnerT, ownerFn, member, coll, mn, mx, smn, smx, hint, help)           \
    {                                                                                                \
        FieldId::id, path, TypeOf<decltype(OwnerT::member)>::value, FieldCollection::coll,           \
            FieldOwner::own, mn, mx, smn, smx, NonEnumCount<decltype(OwnerT::member)>(), nullptr,    \
            FieldHint::hint, help, FIELD_LOCATORS(OwnerT, ownerFn, member)                           \
    }
// An identity leaf (FieldDescriptor::readOnly): the host reads it, never sets it.
#define FIELD_IDENTITY(id, path, own, OwnerT, ownerFn, member, coll, mn, mx, smn, smx, help)         \
    {                                                                                                \
        FieldId::id, path, TypeOf<decltype(OwnerT::member)>::value, FieldCollection::coll,           \
            FieldOwner::own, mn, mx, smn, smx, NonEnumCount<decltype(OwnerT::member)>(), nullptr,    \
            FieldHint::NONE, help, FIELD_LOCATORS(OwnerT, ownerFn, member), true                     \
    }
#define FIELD_BOOL(id, path, own, OwnerT, ownerFn, member, coll, help)                               \
    {                                                                                                \
        FieldId::id, path, TypeOf<decltype(OwnerT::member)>::value, FieldCollection::coll,           \
            FieldOwner::own, BoolRange<decltype(OwnerT::member)>(0.0), 1.0, 0.0, 1.0, 0, nullptr,    \
            FieldHint::NONE, help, FIELD_LOCATORS(OwnerT, ownerFn, member)                           \
    }
#define FIELD_ENUM(id, path, own, OwnerT, ownerFn, member, coll, count, names, help)                 \
    {                                                                                                \
        FieldId::id, path, TypeOf<decltype(OwnerT::member)>::value, FieldCollection::coll,           \
            FieldOwner::own, 0.0, (count)-1, 0.0, (count)-1,                                         \
            EnumCount<decltype(OwnerT::member)>(count), names, FieldHint::NONE, help,                \
            FIELD_LOCATORS(OwnerT, ownerFn, member)                                                  \
    }

        // In FieldId order. A few ranges worth a word:
        //  - geometry.width / height: min 1, not 0. A 0 x 0 rect has a zero
        //    perimeter: the CPU floors it (neon-instance.cpp, GetPerimeter's
        //    max with 1e-3) but neon-shade.glsl divides the arc feathers by
        //    rectPerimeter() (lines ~918-919) with no floor, so it breaks there.
        //    A negative size is meaningless.
        //  - ColorStop.color is [0, 1] on every component: every colour stop is
        //    baked into an RGBA8 LUT, which cannot hold more, so a value past
        //    it draws the same as the bound.
        //  - lensFlare.ghostSize is unbounded below on purpose: the renderer
        //    handles a non-positive value deliberately (GetGhostBloomRadius in
        //    lens-flare-renderer.cpp keeps its gate open for it).
        //  - droplets.speed is a signed rate, unbounded both ways like
        //    hueRotationRate.
        const FieldDescriptor FIELD_TABLE[] = {
            FIELD_BOOL(NEON_ENABLE, "neon.enable", NEON, NeonConfig, NeonOf, enable, NONE, "Switch for the whole neon layer; the glow draws while this and at least one rect are on."),
            FIELD(NEON_RESOLUTION_SCALE, "neon.resolutionScale", NEON, NeonConfig, NeonOf, resolutionScale, NONE, 0.001, 1.0, 0.125, 1.0, NONE, "Fraction of the viewport the glow is shaded at before it is blitted back, shared by every rect (1 = full size, 0.5 = default). The line stays sharp, a thin ring at the edge is re-shaded at full size; it pays mostly on frames whose config animates."),
            FIELD_IDENTITY(SHAPE_ID, "shapes[].id", SHAPE, Shape, ShapeOf, id, SHAPES, 1.0, INT_UNBOUNDED, 1.0, INT_UNBOUNDED, "Stable identity of this shape, handed out by a resize; rects and layers name the shape they follow by it; read-only."),
            FIELD_BOOL(SHAPE_ENABLE, "shapes[].enable", SHAPE, Shape, ShapeOf, enable, SHAPES, "Switch for this shape; while off, every neon rect, the droplets, the flare and the debug box that follow it are hidden (a spotlight clip following it stays)."),
            FIELD(SHAPE_GEOMETRY_WIDTH, "shapes[].geometry.width", RECT_GEOMETRY, RectGeometry, GeometryOf, width, SHAPES, 1.0, PIXEL_LIMIT, 100.0, 3840.0, NONE, "Rectangle width in pixels."),
            FIELD(SHAPE_GEOMETRY_HEIGHT, "shapes[].geometry.height", RECT_GEOMETRY, RectGeometry, GeometryOf, height, SHAPES, 1.0, PIXEL_LIMIT, 100.0, 2160.0, NONE, "Rectangle height in pixels."),
            FIELD(SHAPE_GEOMETRY_POSITION, "shapes[].geometry.position", RECT_GEOMETRY, RectGeometry, GeometryOf, position, SHAPES, -UNBOUNDED, UNBOUNDED, -200.0, 2400.0, APP_POSITION, "Top-left corner of the rectangle in app pixels (origin top-left, +y down)."),
            FIELD(SHAPE_GEOMETRY_CORNER_RADIUS, "shapes[].geometry.cornerRadius", RECT_GEOMETRY, RectGeometry, GeometryOf, cornerRadius, SHAPES, 0.0, PIXEL_LIMIT, 0.0, 1080.0, NONE, "Corner radius in pixels; 0 gives sharp corners."),
            FIELD_ENUM(SHAPE_GEOMETRY_WINDING, "shapes[].geometry.winding", RECT_GEOMETRY, RectGeometry, GeometryOf, winding, SHAPES, WINDING_COUNT, WINDING_NAMES, "Direction the perimeter position runs around the rectangle, starting at the top-left corner."),
            FIELD_ENUM(SHAPE_GLOW_SIDE, "shapes[].glowSide", SHAPE, Shape, ShapeOf, glowSide, SHAPES, GLOW_SIDE_COUNT, GLOW_SIDE_NAMES, "Which side of the line the glow and the droplets live on: both, only inside the rect or only outside it."),
            FIELD(SHAPE_GLOW_SIDE_SOFTNESS, "shapes[].glowSideSoftness", SHAPE, Shape, ShapeOf, glowSideSoftness, SHAPES, 0.0, PIXEL_LIMIT, 0.0, 20.0, NONE, "Feather width in pixels of the one-sided cut, measured from the edge into the lit side; ignored when the glow is on both sides."),
            FIELD_BOOL(NEON_RECT_ENABLE, "neon.rects[].enable", NEON_RECT, NeonRectConfig, RectOf, enable, NEON_RECTS, "Switch for this rect; a disabled rect is not drawn and holds no buffers."),
            FIELD(NEON_RECT_NUM_SAMPLES, "neon.rects[].numSamples", NEON_RECT, NeonRectConfig, RectOf, numSamples, NEON_RECTS, 1.0, NEON_MAX_LOOP_SAMPLES, 8.0, NEON_MAX_LOOP_SAMPLES, NONE, "Perimeter samples gathered per fragment; fewer is faster but makes the halo grainier."),
            FIELD(NEON_RECT_GRADIENT_LUT_SIZE, "neon.rects[].gradientLutSize", NEON_RECT, NeonRectConfig, RectOf, gradientLutSize, NEON_RECTS, 4.0, RING_SIZE_LIMIT, 32.0, 256.0, NONE, "Width in texels of the baked colour ring: floored at 4 and capped at 2048 (the texture size GLES 3.0 guarantees), 256 resolves any gradient and a smaller ring bakes faster; a change snaps instead of cross-fading."),
            FIELD_ENUM(NEON_RECT_OPAQUE_MODE, "neon.rects[].opaqueMode", NEON_RECT, NeonRectConfig, RectOf, opaqueMode, NEON_RECTS, OPAQUE_MODE_COUNT, OPAQUE_MODE_NAMES, "Where an opaque background fill is drawn behind the glow; None leaves the effect purely additive."),
            FIELD(NEON_RECT_OPAQUE_COLOR, "neon.rects[].opaqueColor", NEON_RECT, NeonRectConfig, RectOf, opaqueColor, NEON_RECTS, 0.0, 1.0, 0.0, 1.0, COLOR, "Colour of the opaque fill (linear RGB; alpha is reserved and unused)."),
            FIELD_BOOL(NEON_RECT_OPAQUE_INSIDE_CUTOFF_ENABLE, "neon.rects[].opaqueInsideCutoff.enable", CUTOFF, Cutoff, OpaqueInsideOf, enable, NEON_RECTS, "Cap the opaque fill on the interior side; off lets an inside fill cover the whole rect."),
            FIELD(NEON_RECT_OPAQUE_INSIDE_CUTOFF_SIZE, "neon.rects[].opaqueInsideCutoff.size", CUTOFF, Cutoff, OpaqueInsideOf, size, NEON_RECTS, 0.0, PIXEL_LIMIT, 0.0, 200.0, NONE, "Pixels from the rect edge inward where the opaque fill starts to fade."),
            FIELD(NEON_RECT_OPAQUE_INSIDE_CUTOFF_SOFTNESS, "neon.rects[].opaqueInsideCutoff.softness", CUTOFF, Cutoff, OpaqueInsideOf, softness, NEON_RECTS, 0.0, PIXEL_LIMIT, 0.0, 20.0, NONE, "Width in pixels of the fade running inward from the opaque fill's inside cutoff size, floored to 1 px (0 is a one-pixel edge)."),
            FIELD_BOOL(NEON_RECT_OPAQUE_OUTSIDE_CUTOFF_ENABLE, "neon.rects[].opaqueOutsideCutoff.enable", CUTOFF, Cutoff, OpaqueOutsideOf, enable, NEON_RECTS, "Cap the opaque fill on the exterior side; off lets an outside fill run to the viewport edge."),
            FIELD(NEON_RECT_OPAQUE_OUTSIDE_CUTOFF_SIZE, "neon.rects[].opaqueOutsideCutoff.size", CUTOFF, Cutoff, OpaqueOutsideOf, size, NEON_RECTS, 0.0, PIXEL_LIMIT, 0.0, 200.0, NONE, "Pixels from the rect edge outward where the opaque fill starts to fade."),
            FIELD(NEON_RECT_OPAQUE_OUTSIDE_CUTOFF_SOFTNESS, "neon.rects[].opaqueOutsideCutoff.softness", CUTOFF, Cutoff, OpaqueOutsideOf, softness, NEON_RECTS, 0.0, PIXEL_LIMIT, 0.0, 20.0, NONE, "Width in pixels of the fade running outward from the opaque fill's outside cutoff size, floored to 1 px (0 is a one-pixel edge)."),
            FIELD(NEON_RECT_LINE_WIDTH, "neon.rects[].lineWidth", NEON_RECT, NeonRectConfig, RectOf, lineWidth, NEON_RECTS, 0.0, PIXEL_LIMIT, 0.0, 20.0, NONE, "Width of the bright filament line in pixels; peak brightness stays constant."),
            FIELD(NEON_RECT_FILAMENT_FALLOFF, "neon.rects[].filamentFalloff", NEON_RECT, NeonRectConfig, RectOf, filamentFalloff, NEON_RECTS, 0.001, FILAMENT_FALLOFF_LIMIT, 0.001, 5.0, NONE, "Shape of the filament's roll-off from its axis: 0.5 is Laplace-like, 1 is Gaussian, 2 and above is a flatter top with crisp edges."),
            FIELD(NEON_RECT_INTENSITY, "neon.rects[].intensity", NEON_RECT, NeonRectConfig, RectOf, intensity, NEON_RECTS, 0.0, GAIN_LIMIT, 0.0, 3.0, NONE, "Master brightness multiplier of the arc emission (filament, halo and bloom); segments bypass it."),
            FIELD(NEON_RECT_GLOW_RADIUS, "neon.rects[].glowRadius", NEON_RECT, NeonRectConfig, RectOf, glowRadius, NEON_RECTS, 0.0, PIXEL_LIMIT, 0.0, 80.0, NONE, "Halo reach in pixels; the wide bloom reaches 6 times as far and the whole glow's extent follows."),
            FIELD(NEON_RECT_BLOOM_STRENGTH, "neon.rects[].bloomStrength", NEON_RECT, NeonRectConfig, RectOf, bloomStrength, NEON_RECTS, 0.0, GAIN_LIMIT, 0.0, 2.0, NONE, "Strength of the wide soft bloom over the halo: 0 is halo only, about 0.3 a subtle bleed, 1 and above a strong wash."),
            FIELD_BOOL(NEON_RECT_INSIDE_CUTOFF_ENABLE, "neon.rects[].insideCutoff.enable", CUTOFF, Cutoff, InsideOf, enable, NEON_RECTS, "Cap the glow on the interior side; off lets the natural halo decay bound it."),
            FIELD(NEON_RECT_INSIDE_CUTOFF_SIZE, "neon.rects[].insideCutoff.size", CUTOFF, Cutoff, InsideOf, size, NEON_RECTS, 0.0, PIXEL_LIMIT, 0.0, 200.0, NONE, "Pixels from the rect edge inward where the glow starts to fade out."),
            FIELD(NEON_RECT_INSIDE_CUTOFF_SOFTNESS, "neon.rects[].insideCutoff.softness", CUTOFF, Cutoff, InsideOf, softness, NEON_RECTS, 0.0, PIXEL_LIMIT, 0.0, 20.0, NONE, "Width in pixels of the fade running inward from the glow's inside cutoff size, floored to 1 px (0 is a one-pixel edge)."),
            FIELD_BOOL(NEON_RECT_OUTSIDE_CUTOFF_ENABLE, "neon.rects[].outsideCutoff.enable", CUTOFF, Cutoff, OutsideOf, enable, NEON_RECTS, "Cap the glow on the exterior side; off lets the natural halo decay bound it."),
            FIELD(NEON_RECT_OUTSIDE_CUTOFF_SIZE, "neon.rects[].outsideCutoff.size", CUTOFF, Cutoff, OutsideOf, size, NEON_RECTS, 0.0, PIXEL_LIMIT, 0.0, 200.0, NONE, "Pixels from the rect edge outward where the glow starts to fade out."),
            FIELD(NEON_RECT_OUTSIDE_CUTOFF_SOFTNESS, "neon.rects[].outsideCutoff.softness", CUTOFF, Cutoff, OutsideOf, softness, NEON_RECTS, 0.0, PIXEL_LIMIT, 0.0, 20.0, NONE, "Width in pixels of the fade running outward from the glow's outside cutoff size, floored to 1 px (0 is a one-pixel edge)."),
            FIELD_ENUM(NEON_RECT_BLEND_SPACE, "neon.rects[].blendSpace", NEON_RECT, NeonRectConfig, RectOf, blendSpace, NEON_RECTS, BLEND_SPACE_COUNT, BLEND_SPACE_NAMES, "Colour space the base gradient's stops are interpolated in."),
            FIELD(NEON_RECT_HUE_ROTATION_RATE, "neon.rects[].hueRotationRate", NEON_RECT, NeonRectConfig, RectOf, hueRotationRate, NEON_RECTS, -UNBOUNDED, UNBOUNDED, -2.0, 2.0, NONE, "Rotation of the colour ring around the perimeter in turns per second; 0 is static and a negative value reverses it."),
            FIELD(NEON_RECT_COLOR_TRANSITION_DURATION, "neon.rects[].colorTransitionDuration", NEON_RECT, NeonRectConfig, RectOf, colorTransitionDuration, NEON_RECTS, 0.0, UNBOUNDED, 0.0, 10.0, NONE, "Seconds of clock time to cross-fade the gradient when the stops or blend space change (pauses with the clock; an edit while paused snaps); 0 snaps."),
            FIELD(NEON_RECT_SHAPE_ID, "neon.rects[].shapeId", NEON_RECT, NeonRectConfig, RectOf, shapeId, NEON_RECTS, 0.0, INT_UNBOUNDED, 0.0, SHAPE_REF_SOFT_MAX, NONE, "Id of the shape this rect is drawn on; 0 means the first shape, and an id no shape carries falls back to it."),
            FIELD(NEON_RECT_STOP_POSITION, "neon.rects[].colorStops[].position", COLOR_STOP, ColorStop, RectStopOf, position, RECT_STOPS, -UNBOUNDED, UNBOUNDED, 0.0, 1.0, NONE, "Position of this colour stop of the base gradient (0 to 1) along the perimeter."),
            FIELD(NEON_RECT_STOP_COLOR, "neon.rects[].colorStops[].color", COLOR_STOP, ColorStop, RectStopOf, color, RECT_STOPS, 0.0, 1.0, 0.0, 1.0, COLOR, "Colour stop of the base gradient: RGB colour plus an alpha emission scale (1 is full, 0 no line) that affects the filament only, not the halo or bloom; each component 0 to 1."),
            FIELD(NEON_RECT_ARC_START, "neon.rects[].arcs[].start", ARC, Arc, ArcOf, start, ARCS, -UNBOUNDED, UNBOUNDED, 0.0, 1.0, NONE, "Where the lit arc starts on the perimeter (0 to 1, wraps past 1)."),
            FIELD(NEON_RECT_ARC_LENGTH, "neon.rects[].arcs[].length", ARC, Arc, ArcOf, length, ARCS, 0.0, 1.0, 0.0, 1.0, NONE, "Fraction of the perimeter the arc lights: 0 is off, 1 the whole ring."),
            FIELD(NEON_RECT_ARC_INTENSITY, "neon.rects[].arcs[].intensity", ARC, Arc, ArcOf, intensity, ARCS, 0.0, GAIN_LIMIT, 0.0, 4.0, NONE, "This arc's brightness multiplier, independent of the rect's intensity."),
            FIELD_ENUM(NEON_RECT_ARC_BLEND_SPACE, "neon.rects[].arcs[].blendSpace", ARC, Arc, ArcOf, blendSpace, ARCS, BLEND_SPACE_COUNT, BLEND_SPACE_NAMES, "Colour space the arc's own stops are interpolated in; ignored when it has none."),
            FIELD(NEON_RECT_ARC_STOP_POSITION, "neon.rects[].arcs[].colorStops[].position", COLOR_STOP, ColorStop, ArcStopOf, position, ARC_STOPS, -UNBOUNDED, UNBOUNDED, 0.0, 1.0, NONE, "Position of this colour stop of an arc (0 to 1), laid head to tail across its span."),
            FIELD(NEON_RECT_ARC_STOP_COLOR, "neon.rects[].arcs[].colorStops[].color", COLOR_STOP, ColorStop, ArcStopOf, color, ARC_STOPS, 0.0, 1.0, 0.0, 1.0, COLOR, "Colour stop of an arc: RGB colour plus an alpha emission scale (1 is full, 0 no line) that affects the filament only, not the halo or bloom; each component 0 to 1."),
            FIELD_IDENTITY(NEON_RECT_ARC_ID, "neon.rects[].arcs[].id", ARC, Arc, ArcOf, id, ARCS, 1.0, INT_UNBOUNDED, 1.0, INT_UNBOUNDED, "Stable identity of this arc among its rect's arcs, handed out by a resize; read-only."),
            FIELD(NEON_RECT_SEGMENT_POSITION, "neon.rects[].segmentBoosts[].position", SEGMENT_BOOST, SegmentBoost, SegOf, position, SEGMENTS, -UNBOUNDED, UNBOUNDED, 0.0, 1.0, NONE, "Centre of the travelling brightness bump on the perimeter (0 to 1, wraps)."),
            FIELD(NEON_RECT_SEGMENT_LENGTH, "neon.rects[].segmentBoosts[].length", SEGMENT_BOOST, SegmentBoost, SegOf, length, SEGMENTS, 0.0, UNBOUNDED, 0.02, 0.5, NONE, "Width of the bump as a fraction of the perimeter (about two standard deviations)."),
            FIELD(NEON_RECT_SEGMENT_BOOST, "neon.rects[].segmentBoosts[].boost", SEGMENT_BOOST, SegmentBoost, SegOf, boost, SEGMENTS, 0.0, GAIN_LIMIT, 0.0, 10.0, NONE, "Peak brightness the segment adds on top of the base arc; it ignores the rect's intensity."),
            FIELD_ENUM(NEON_RECT_SEGMENT_BLEND_SPACE, "neon.rects[].segmentBoosts[].blendSpace", SEGMENT_BOOST, SegmentBoost, SegOf, blendSpace, SEGMENTS, BLEND_SPACE_COUNT, BLEND_SPACE_NAMES, "Colour space the segment's own stops are interpolated in; ignored when it has none."),
            FIELD(NEON_RECT_SEGMENT_STOP_POSITION, "neon.rects[].segmentBoosts[].colorStops[].position", COLOR_STOP, ColorStop, SegStopOf, position, SEGMENT_STOPS, -UNBOUNDED, UNBOUNDED, 0.0, 1.0, NONE, "Position of this colour stop of a segment (0 to 1), laid head to tail across its span."),
            FIELD(NEON_RECT_SEGMENT_STOP_COLOR, "neon.rects[].segmentBoosts[].colorStops[].color", COLOR_STOP, ColorStop, SegStopOf, color, SEGMENT_STOPS, 0.0, 1.0, 0.0, 1.0, COLOR, "Colour stop of a segment: RGB colour plus an alpha emission scale (1 is full, 0 no line) that affects the filament only, not the halo or bloom; each component 0 to 1."),
            FIELD_IDENTITY(NEON_RECT_SEGMENT_ID, "neon.rects[].segmentBoosts[].id", SEGMENT_BOOST, SegmentBoost, SegOf, id, SEGMENTS, 1.0, INT_UNBOUNDED, 1.0, INT_UNBOUNDED, "Stable identity of this segment among its rect's segments, handed out by a resize; read-only."),
            FIELD_BOOL(DEBUG_ENABLE, "debug.enable", DEBUG_CONFIG, DebugConfig, DebugOf, enable, NONE, "Master switch for the overlay layer; nothing is drawn unless one of the overlay toggles is on."),
            FIELD_BOOL(DEBUG_SHOW_GRADIENT_LUT, "debug.showGradientLUT", DEBUG_CONFIG, DebugConfig, DebugOf, showGradientLUT, NONE, "Draw the baked colour ring as a strip across the rect, so what the shader samples can be checked by eye."),
            FIELD_BOOL(DEBUG_SHOW_COLOR_STOPS, "debug.showColorStops", DEBUG_CONFIG, DebugConfig, DebugOf, showColorStops, NONE, "Draw a disc in each stop's colour at its perimeter position."),
            FIELD_BOOL(DEBUG_SHOW_WIREFRAME, "debug.showWireframe", DEBUG_CONFIG, DebugConfig, DebugOf, showWireframe, NONE, "Draw a 1 px bounding box at the configured extent, sharp even when the corner radius is set, over the glow."),
            FIELD(DEBUG_WIREFRAME_COLOR, "debug.wireframeColor", DEBUG_CONFIG, DebugConfig, DebugOf, wireframeColor, NONE, 0.0, 1.0, 0.0, 1.0, COLOR, "Colour of the bounding box."),
            FIELD_BOOL(DEBUG_SHOW_SHARED_BUFFER, "debug.showSharedBuffer", DEBUG_CONFIG, DebugConfig, DebugOf, showSharedBuffer, NONE, "Draw the neon's shared buffer as an inset in the bottom-left corner, one block per texel: the glow at the resolution scale, with no fill, cut or cutoffs."),
            FIELD(DEBUG_SHARED_BUFFER_INSET_SIZE, "debug.sharedBufferInsetSize", DEBUG_CONFIG, DebugConfig, DebugOf, sharedBufferInsetSize, NONE, 0.1, 1.0, 0.1, 1.0, NONE, "Width of the shared-buffer inset as a share of the viewport width (0.1 to 1), shrunk to fit if its height would not."),
            FIELD_BOOL(DEBUG_OPAQUE_ONLY, "debug.opaqueOnly", DEBUG_CONFIG, DebugConfig, DebugOf, opaqueOnly, NONE, "Draw only the opaque fill, with no filament, halo or bloom, to compare its silhouette against how far the light reaches; needs an opaque mode other than None."),
            FIELD(DEBUG_SHAPE, "debug.shape", DEBUG_CONFIG, DebugConfig, DebugOf, shape, NONE, 0.0, INT_UNBOUNDED, 0.0, SHAPE_REF_SOFT_MAX, NONE, "Id of the shape the bounding box is drawn around; 0 means the first shape."),
            FIELD(DEBUG_RECT, "debug.rect", DEBUG_CONFIG, DebugConfig, DebugOf, rect, NONE, 0.0, MAX_NEON_RECTS - 1, 0.0, MAX_NEON_RECTS - 1, NONE, "Index of the neon rect the colour strip, stop dots and hue annotate."),
            FIELD_BOOL(DROPLETS_ENABLE, "droplets.enable", DROPLETS, DropletsConfig, DropletsOf, enable, NONE, "Turns on rain-on-glass droplets in a band hugging the rect's perimeter."),
            FIELD(DROPLETS_AMOUNT, "droplets.amount", DROPLETS, DropletsConfig, DropletsOf, amount, NONE, 0.0, 1.0, 0.0, 1.0, NONE, "Rain amount (0 to 1): low leaves only condensation, high adds two trickling layers with trails."),
            FIELD(DROPLETS_SPEED, "droplets.speed", DROPLETS, DropletsConfig, DropletsOf, speed, NONE, -UNBOUNDED, UNBOUNDED, -4.0, 4.0, NONE, "Trickle speed multiplier: 1 is the reference pace, 0 freezes the rain and a negative value runs it backwards."),
            FIELD(DROPLETS_LANES, "droplets.lanes", DROPLETS, DropletsConfig, DropletsOf, lanes, NONE, 1.0, LANES_LIMIT, 1.0, 6.0, NONE, "Drops side by side across the band (at least 1); each lane is bandWidth / lanes pixels wide."),
            FIELD(DROPLETS_BAND_WIDTH, "droplets.bandWidth", DROPLETS, DropletsConfig, DropletsOf, bandWidth, NONE, 1.0, PIXEL_LIMIT, 4.0, 200.0, NONE, "Thickness of the droplet band in pixels; droplet size scales with it."),
            FIELD(DROPLETS_BAND_OFFSET, "droplets.bandOffset", DROPLETS, DropletsConfig, DropletsOf, bandOffset, NONE, -UNBOUNDED, UNBOUNDED, -50.0, 50.0, NONE, "Gap in pixels between the rect edge and the band's inner boundary; 0 is flush against the edge."),
            FIELD(DROPLETS_TINT, "droplets.tint", DROPLETS, DropletsConfig, DropletsOf, tint, NONE, 0.0, GAIN_LIMIT, 0.0, 1.0, COLOR, "Tint of the drop bodies (RGB) and overall drop visibility (alpha: 1 is full, 0 hides the layer); white is untinted, and the rim and highlights stay white."),
            FIELD(DROPLETS_FOLLOW_SHAPE, "droplets.followShape", DROPLETS, DropletsConfig, DropletsOf, followShape, NONE, 0.0, INT_UNBOUNDED, 0.0, SHAPE_REF_SOFT_MAX, NONE, "Id of the shape the droplet band follows (place, size, corner radius and side); 0 means the first shape."),
            FIELD_BOOL(LENS_FLARE_ENABLE, "lensFlare.enable", LENS_FLARE, LensFlareConfig, LensFlareOf, enable, NONE, "Turns on the lens flare: a sun riding the rect's perimeter, with rays and chromatic ghosts."),
            FIELD(LENS_FLARE_PERIMETER_POSITION, "lensFlare.perimeterPosition", LENS_FLARE, LensFlareConfig, LensFlareOf, perimeterPosition, NONE, -UNBOUNDED, UNBOUNDED, 0.0, 1.0, NONE, "Where the sun sits on the rect's perimeter (0 to 1, wraps; 0 is the top-left corner)."),
            FIELD(LENS_FLARE_PERIMETER_OFFSET, "lensFlare.perimeterOffset", LENS_FLARE, LensFlareConfig, LensFlareOf, perimeterOffset, NONE, -UNBOUNDED, UNBOUNDED, -500.0, 500.0, NONE, "Signed distance in pixels from the rect edge; positive pushes the sun outward, negative pulls it inward."),
            FIELD(LENS_FLARE_SIZE, "lensFlare.size", LENS_FLARE, LensFlareConfig, LensFlareOf, size, NONE, 0.0, GAIN_LIMIT, 0.1, 5.0, NONE, "Scale of the sun's core and glow: 1 is the reference look. The rays' reach and the ghosts do not scale with it; brightness is the separate intensity field."),
            FIELD(LENS_FLARE_COLOR, "lensFlare.color", LENS_FLARE, LensFlareConfig, LensFlareOf, color, NONE, 0.0, GAIN_LIMIT, 0.0, 1.0, COLOR_HDR, "Warm tint of the sun core and rays (linear RGB, values above 1 allowed); the ghosts stay procedural."),
            FIELD(LENS_FLARE_INTENSITY, "lensFlare.intensity", LENS_FLARE, LensFlareConfig, LensFlareOf, intensity, NONE, 0.0, GAIN_LIMIT, 0.0, 4.0, NONE, "Multiplies the whole flare's brightness (sun, rays and ghosts); 0 is dark."),
            FIELD(LENS_FLARE_SPREAD, "lensFlare.spread", LENS_FLARE, LensFlareConfig, LensFlareOf, spread, NONE, 0.0, GAIN_LIMIT, 0.0, 3.0, NONE, "Ghost and hex-aperture strength: 0 suppresses the ghosts, 1 is the reference."),
            FIELD(LENS_FLARE_GHOST_SPACING, "lensFlare.ghostSpacing", LENS_FLARE, LensFlareConfig, LensFlareOf, ghostSpacing, NONE, 0.0, GAIN_LIMIT, 0.1, 4.0, NONE, "Stretches the ghost placement along the sun-to-centre axis; raise it to push crowded ghosts apart."),
            FIELD(LENS_FLARE_GHOST_SIZE, "lensFlare.ghostSize", LENS_FLARE, LensFlareConfig, LensFlareOf, ghostSize, NONE, -UNBOUNDED, UNBOUNDED, 1.0, 5.0, NONE, "Size and falloff exponent shared by every ghost; larger gives bigger softer ghosts."),
            FIELD(LENS_FLARE_GHOST_OFFSET, "lensFlare.ghostOffset", LENS_FLARE, LensFlareConfig, LensFlareOf, ghostOffset, NONE, -UNBOUNDED, UNBOUNDED, -4.0, 3.0, NONE, "Signed shift of the ghosts along the sun-to-centre axis: 0 is the reference, negative pulls them toward the sun and border."),
            FIELD(LENS_FLARE_GHOST_COLOR, "lensFlare.ghostColor", LENS_FLARE, LensFlareConfig, LensFlareOf, ghostColor, NONE, 0.0, GAIN_LIMIT, 0.0, 1.0, COLOR_HDR, "Colour the ghosts lean toward as the ghost tint rises (linear RGB; values above 1 brighten them)."),
            FIELD(LENS_FLARE_GHOST_TINT, "lensFlare.ghostTint", LENS_FLARE, LensFlareConfig, LensFlareOf, ghostTint, NONE, 0.0, 1.0, 0.0, 1.0, NONE, "Blend from the procedural per-ghost rainbow (0) to the single ghost colour (1); brightness is unchanged."),
            FIELD(LENS_FLARE_FLARE_CENTER, "lensFlare.flareCenter", LENS_FLARE, LensFlareConfig, LensFlareOf, flareCenter, NONE, -UNBOUNDED, UNBOUNDED, 0.0, 1.0, NONE, "Convergence point of the ghosts in normalised screen coordinates (0 to 1, origin top-left); (0.5, 0.5) is the screen centre."),
            FIELD(LENS_FLARE_RAY_DENSITY, "lensFlare.rayDensity", LENS_FLARE, LensFlareConfig, LensFlareOf, rayDensity, NONE, 0.0, 1.0, 0.0, 1.0, NONE, "Angular density of the rays (0 to 1): 0 is one broad ray, 1 the densest sunburst."),
            FIELD(LENS_FLARE_ROTATION_RATE, "lensFlare.rotationRate", LENS_FLARE, LensFlareConfig, LensFlareOf, rotationRate, NONE, -UNBOUNDED, UNBOUNDED, -2.0, 2.0, NONE, "Sun and ray rotation in turns per second; 0 is static, positive turns counter-clockwise."),
            FIELD(LENS_FLARE_RESOLUTION_SCALE, "lensFlare.resolutionScale", LENS_FLARE, LensFlareConfig, LensFlareOf, resolutionScale, NONE, 0.001, 1.0, 0.125, 1.0, NONE, "Fraction of the viewport the flare is rendered at before it is blitted back; 1 draws straight onto the target and below it costs about the scale squared in fragments."),
            FIELD(LENS_FLARE_FOLLOW_SHAPE, "lensFlare.followShape", LENS_FLARE, LensFlareConfig, LensFlareOf, followShape, NONE, 0.0, INT_UNBOUNDED, 0.0, SHAPE_REF_SOFT_MAX, NONE, "Id of the shape the sun rides; 0 means the first shape."),
            FIELD_BOOL(SPOTLIGHT_ENABLE, "spotlight.enable", SPOTLIGHT, SpotlightConfig, SpotlightOf, enable, NONE, "Turns on the spotlight layer: freely placed cones of light screened over what is behind; the lamps are listed separately."),
            FIELD(SPOTLIGHT_RESOLUTION_SCALE, "spotlight.resolutionScale", SPOTLIGHT, SpotlightConfig, SpotlightOf, resolutionScale, NONE, 0.125, 1.0, 0.125, 1.0, NONE, "Fraction of the viewport the lamps are rendered at before a blit; it only pays for a large rig, and a lamp using the clip area pins it to 1."),
            FIELD_BOOL(SPOTLIGHT_CLIP_FOLLOWS_SHAPE, "spotlight.clipFollowsShape", SPOTLIGHT, SpotlightConfig, SpotlightOf, clipFollowsShape, NONE, "Take the clip area's position, size and corner radius from the shape clipShape names; its edge softness and mode stay its own."),
            FIELD(SPOTLIGHT_CLIP_SHAPE, "spotlight.clipShape", SPOTLIGHT, SpotlightConfig, SpotlightOf, clipShape, NONE, 0.0, INT_UNBOUNDED, 0.0, SHAPE_REF_SOFT_MAX, NONE, "Id of the shape the clip area follows while clipFollowsShape is on; 0 means the first shape."),
            FIELD(SPOTLIGHT_CLIP_AREA_POSITION, "spotlight.clipArea.position", CLIP_AREA, ClipArea, ClipAreaOf, position, NONE, -UNBOUNDED, UNBOUNDED, -200.0, 2400.0, APP_POSITION, "Top-left corner of the clip area in app pixels (origin top-left, +y down)."),
            FIELD(SPOTLIGHT_CLIP_AREA_WIDTH, "spotlight.clipArea.width", CLIP_AREA, ClipArea, ClipAreaOf, width, NONE, 0.0, PIXEL_LIMIT, 0.0, 2400.0, NONE, "Clip area width in pixels; 0 is meaningful: a zero-size keep-inside area keeps nothing."),
            FIELD(SPOTLIGHT_CLIP_AREA_HEIGHT, "spotlight.clipArea.height", CLIP_AREA, ClipArea, ClipAreaOf, height, NONE, 0.0, PIXEL_LIMIT, 0.0, 1600.0, NONE, "Clip area height in pixels; see the width."),
            FIELD(SPOTLIGHT_CLIP_AREA_CORNER_RADIUS, "spotlight.clipArea.cornerRadius", CLIP_AREA, ClipArea, ClipAreaOf, cornerRadius, NONE, 0.0, PIXEL_LIMIT, 0.0, 400.0, NONE, "Corner rounding of the clip area in pixels, clamped to half the shorter side."),
            FIELD(SPOTLIGHT_CLIP_AREA_EDGE_SOFTNESS, "spotlight.clipArea.edgeSoftness", CLIP_AREA, ClipArea, ClipAreaOf, edgeSoftness, NONE, 0.0, PIXEL_LIMIT, 0.0, 40.0, NONE, "Width in pixels of the fade across the cut; 0 is a hard, aliased edge."),
            FIELD_ENUM(SPOTLIGHT_CLIP_AREA_MODE, "spotlight.clipArea.mode", CLIP_AREA, ClipArea, ClipAreaOf, mode, NONE, CLIP_MODE_COUNT, CLIP_MODE_NAMES, "Which side of the clip area survives: inside it or outside it."),
            FIELD(SPOTLIGHT_LAMP_POSITION, "spotlight.lamps[].position", SPOT_LIGHT, SpotLight, LampOf, position, LAMPS, -UNBOUNDED, UNBOUNDED, -200.0, 2400.0, APP_POSITION, "Lamp position in app pixels (origin top-left, +y down); it does not follow the rect."),
            FIELD(SPOTLIGHT_LAMP_ANGLE, "spotlight.lamps[].angle", SPOT_LIGHT, SpotLight, LampOf, angle, LAMPS, -UNBOUNDED, UNBOUNDED, -180.0, 360.0, NONE, "Direction the beam points in degrees: 0 is right, increasing clockwise on screen (90 is down)."),
            FIELD(SPOTLIGHT_LAMP_BEAM_ANGLE, "spotlight.lamps[].beamAngle", SPOT_LIGHT, SpotLight, LampOf, beamAngle, LAMPS, 0.0, 170.0, 3.0, 120.0, NONE, "Full field angle of the cone in degrees; the width of a gaussian, not a hard edge."),
            FIELD(SPOTLIGHT_LAMP_THROW_LENGTH, "spotlight.lamps[].throwLength", SPOT_LIGHT, SpotLight, LampOf, throwLength, LAMPS, 1.0, PIXEL_LIMIT, 20.0, 3000.0, NONE, "Distance in pixels along the axis where the beam falls to 1/e of its peak; not where it ends."),
            FIELD(SPOTLIGHT_LAMP_SPREAD_FALLOFF, "spotlight.lamps[].spreadFalloff", SPOT_LIGHT, SpotLight, LampOf, spreadFalloff, LAMPS, 0.0, 2.0, 0.0, 2.0, NONE, "Exponent on the beam's spread loss (0 to 2): 1 is physical, 0 none, above 1 a tighter pool; lowering it grows the drawn strip, so it costs fill."),
            FIELD(SPOTLIGHT_LAMP_APERTURE_WIDTH, "spotlight.lamps[].apertureWidth", SPOT_LIGHT, SpotLight, LampOf, apertureWidth, LAMPS, 1.0, PIXEL_LIMIT, 2.0, 120.0, NONE, "Half-width of the beam at the lamp in pixels; also sets how tight the bright core is."),
            FIELD(SPOTLIGHT_LAMP_SOFTNESS, "spotlight.lamps[].softness", SPOT_LIGHT, SpotLight, LampOf, softness, LAMPS, 0.0, 1.0, 0.0, 1.0, NONE, "Beam cross-section softness (0 to 1): 0 is the tightest gaussian, 1 the broadest."),
            FIELD(SPOTLIGHT_LAMP_INTENSITY, "spotlight.lamps[].intensity", SPOT_LIGHT, SpotLight, LampOf, intensity, LAMPS, 0.0, GAIN_LIMIT, 0.0, 8.0, NONE, "Master brightness of this lamp, a multiplier on all its light; 0 turns the lamp dark."),
            FIELD(SPOTLIGHT_LAMP_BLOOM, "spotlight.lamps[].bloom", SPOT_LIGHT, SpotLight, LampOf, bloom, LAMPS, 0.0, GAIN_LIMIT, 0.0, 3.0, NONE, "Strength of the aperture glow at the lamp; 0 removes the term and its cost."),
            FIELD(SPOTLIGHT_LAMP_BLOOM_RADIUS, "spotlight.lamps[].bloomRadius", SPOT_LIGHT, SpotLight, LampOf, bloomRadius, LAMPS, 1.0, PIXEL_LIMIT, 4.0, 160.0, NONE, "Size of the aperture glow in pixels."),
            FIELD(SPOTLIGHT_LAMP_COLOR_TEMP, "spotlight.lamps[].colorTemp", SPOT_LIGHT, SpotLight, LampOf, colorTemp, LAMPS, 1800.0, 8000.0, 1800.0, 8000.0, NONE, "Colour temperature in Kelvin (1800 to 8000): about 2700 to 3200 is tungsten, 5600 daylight, above 6500 blue."),
            FIELD(SPOTLIGHT_LAMP_TINT, "spotlight.lamps[].tint", SPOT_LIGHT, SpotLight, LampOf, tint, LAMPS, 0.0, GAIN_LIMIT, 0.0, 1.0, COLOR_HDR, "Linear RGB multiplied onto the colour temperature's colour, for a gelled lamp; values above 1 are legal and grow the lit region."),
            FIELD_BOOL(SPOTLIGHT_LAMP_ENABLE, "spotlight.lamps[].enable", SPOT_LIGHT, SpotLight, LampOf, enable, LAMPS, "false skips the lamp without removing it, so indices and bound animations stay stable."),
            FIELD_BOOL(SPOTLIGHT_LAMP_CLIPPED, "spotlight.lamps[].clipped", SPOT_LIGHT, SpotLight, LampOf, clipped, LAMPS, "Whether the clip area cuts this lamp off; it is the only gate, so set the area's size first or the lamp goes dark.")
        };

#undef FIELD_ENUM
#undef FIELD_IDENTITY
#undef FIELD_BOOL
#undef FIELD
#undef FIELD_LOCATORS

        constexpr size_t FIELD_TABLE_SIZE = sizeof(FIELD_TABLE) / sizeof(FIELD_TABLE[0]);
    } // namespace

    namespace
    {
#define CHILD(parent, ParentT, member)                                                               \
    {                                                                                                \
        FieldOwner::parent, #member,                                                                 \
            [](const void *a, const void *b) -> bool                                                 \
        {                                                                                            \
            return static_cast<const ParentT *>(a)->member == static_cast<const ParentT *>(b)->member; \
        }                                                                                            \
    }
        // One row per member of a Config struct that is not a leaf (a struct or
        // a vector). The completeness ctest fails on a member that is neither a
        // leaf descriptor nor a row here.
        const FieldChild CHILD_TABLE[] = {
            CHILD(CONFIG, Config, shapes),
            CHILD(CONFIG, Config, neon),
            CHILD(CONFIG, Config, debug),
            CHILD(CONFIG, Config, droplets),
            CHILD(CONFIG, Config, lensFlare),
            CHILD(CONFIG, Config, spotlight),
            CHILD(SHAPE, Shape, geometry),
            CHILD(NEON, NeonConfig, rects),
            CHILD(NEON_RECT, NeonRectConfig, opaqueInsideCutoff),
            CHILD(NEON_RECT, NeonRectConfig, opaqueOutsideCutoff),
            CHILD(NEON_RECT, NeonRectConfig, insideCutoff),
            CHILD(NEON_RECT, NeonRectConfig, outsideCutoff),
            CHILD(NEON_RECT, NeonRectConfig, colorStops),
            CHILD(NEON_RECT, NeonRectConfig, segmentBoosts),
            CHILD(NEON_RECT, NeonRectConfig, arcs),
            CHILD(ARC, Arc, colorStops),
            CHILD(SEGMENT_BOOST, SegmentBoost, colorStops),
            CHILD(SPOTLIGHT, SpotlightConfig, lamps),
            CHILD(SPOTLIGHT, SpotlightConfig, clipArea)
        };
#undef CHILD

        constexpr size_t CHILD_TABLE_SIZE = sizeof(CHILD_TABLE) / sizeof(CHILD_TABLE[0]);

        const char *const OWNER_NAMES[FIELD_OWNER_COUNT] = {
            "NeonConfig", "NeonRectConfig", "RectGeometry", "Cutoff", "ColorStop", "Arc",
            "SegmentBoost", "DebugConfig", "DropletsConfig",
            "LensFlareConfig", "SpotlightConfig", "ClipArea", "SpotLight", "Shape", "Config"};
        static_assert(static_cast<int>(FieldOwner::CONFIG) == 14, "FieldOwner changed: update OWNER_NAMES");
    } // namespace

    const FieldChild *GetFieldChildren(size_t &count)
    {
        count = CHILD_TABLE_SIZE;
        return CHILD_TABLE;
    }

    const char *GetFieldOwnerName(FieldOwner owner)
    {
        const int index = static_cast<int>(owner);
        return (index >= 0 && index < FIELD_OWNER_COUNT) ? OWNER_NAMES[index] : nullptr;
    }

    namespace
    {
        // --- Collections ---------------------------------------------------
        // One accessor per vector: the vector the parent indices address, or
        // nullptr when one is out of range.
        template <typename C>
        auto RectsOf(C &c, const FieldIndex &) { return &c.neon.rects; }
        template <typename C>
        auto LampsOf(C &c, const FieldIndex &) { return &c.spotlight.lamps; }
        template <typename C>
        auto ShapesOf(C &c, const FieldIndex &) { return &c.shapes; }
        template <typename C>
        auto RectArcsOf(C &c, const FieldIndex &i) { auto *r = RectOf(c, i); return r ? &r->arcs : nullptr; }
        template <typename C>
        auto RectSegmentsOf(C &c, const FieldIndex &i) { auto *r = RectOf(c, i); return r ? &r->segmentBoosts : nullptr; }
        template <typename C>
        auto RectStopsOf(C &c, const FieldIndex &i) { auto *r = RectOf(c, i); return r ? &r->colorStops : nullptr; }
        template <typename C>
        auto ArcStopsOf(C &c, const FieldIndex &i) { auto *a = ArcOf(c, i); return a ? &a->colorStops : nullptr; }
        template <typename C>
        auto SegmentStopsOf(C &c, const FieldIndex &i) { auto *s = SegOf(c, i); return s ? &s->colorStops : nullptr; }

        template <typename V>
        using ElementOf = std::remove_cv_t<std::remove_reference_t<decltype(std::declval<V>()[0])>>;

        // The element a grow appends: the C++ default, except a colour stop (one
        // rule for the rect's, an arc's, and a segment's).
        template <typename T>
        T DefaultElement() { return T(); }
        template <>
        ColorStop DefaultElement<ColorStop>() { return ColorStop{0.0f, glm::vec4(1.0f)}; }

        // What a grow does beyond default-constructing: the lights get fresh ids,
        // one at a time (so a grow after an erase continues from the highest).
        // Every other collection has nothing to add.
        template <typename V>
        void AfterGrow(V &, size_t)
        {
        }
        template <typename Light>
        void AssignNewIds(std::vector<Light> &v, size_t oldSize, int cap)
        {
            for (size_t i = oldSize; i < v.size(); ++i)
            {
                v[i].id = 0;
                v[i].id = LightIds::NextFreeId(v, cap + 1);
            }
        }
        void AfterGrow(std::vector<Arc> &v, size_t oldSize) { AssignNewIds(v, oldSize, MAX_ARCS); }
        void AfterGrow(std::vector<SegmentBoost> &v, size_t oldSize) { AssignNewIds(v, oldSize, MAX_SEGMENT_BOOSTS); }
        void AfterGrow(std::vector<Shape> &v, size_t oldSize) { AssignNewIds(v, oldSize, MAX_SHAPES); }

        /// Points every reference to shape @p id back to 0 (the first shape): a
        /// rect's shapeId, both followShape fields, debug.shape and clipShape.
        /// Run whenever a shape leaves the list, or a later grow would hand its
        /// id to a NEW shape and silently retarget whatever still named it.
        void RepointShapeReferences(Config &c, uint32_t id)
        {
            if (id == 0)
            {
                return;
            }
            const auto repoint = [id](uint32_t &ref)
            {
                if (ref == id)
                {
                    ref = 0;
                }
            };
            for (NeonRectConfig &rect : c.neon.rects)
            {
                repoint(rect.shapeId);
            }
            repoint(c.droplets.followShape);
            repoint(c.lensFlare.followShape);
            repoint(c.debug.shape);
            repoint(c.spotlight.clipShape);
        }

        /// Erases shape @p index and repoints every reference to its id to 0. The
        /// ids of the later shapes are untouched. Erasing the FIRST shape moves
        /// every 0-reference to the new first shape.
        bool EraseShape(Config &c, const FieldIndex &, int index)
        {
            if (index < 0 || static_cast<size_t>(index) >= c.shapes.size())
            {
                return false;
            }
            const uint32_t id = c.shapes[static_cast<size_t>(index)].id;
            c.shapes.erase(c.shapes.begin() + index);
            RepointShapeReferences(c, id);
            return true;
        }

        /// Called before a resize to @p n: a no-op for every list but the shapes,
        /// where the dropped tail's ids are repointed like an erase does.
        template <typename V>
        void BeforeResize(Config &, V &, size_t)
        {
        }
        void BeforeResize(Config &c, std::vector<Shape> &v, size_t n)
        {
            for (size_t i = n; i < v.size(); ++i)
            {
                RepointShapeReferences(c, v[i].id);
            }
        }

#define ERASE_ROW(accessor)                                                              \
    [](Config &c, const FieldIndex &i, int index) -> bool                                \
    {                                                                                    \
        auto *v = accessor(c, i);                                                        \
        if (!v || index < 0 || static_cast<size_t>(index) >= v->size())                  \
        {                                                                                \
            return false;                                                                \
        }                                                                                \
        v->erase(v->begin() + index);                                                    \
        return true;                                                                     \
    }
#define FIND_ROW(accessor)                                                               \
    [](const Config &c, const FieldIndex &i, uint32_t id) -> int                         \
    {                                                                                    \
        const auto *v = accessor(c, i);                                                  \
        return v ? LightIds::FindIndex(*v, id) : -1;                                     \
    }

#define COLLECTION_ROW(id, text, usesRect, usesItem, cap, accessor, eraseFn, findFn)     \
    {                                                                                    \
        FieldCollection::id, text, usesRect, usesItem, cap,                              \
            [](const Config &c, const FieldIndex &i) -> int                              \
        {                                                                                \
            const auto *v = accessor(c, i);                                              \
            return v ? static_cast<int>(v->size()) : -1;                                 \
        },                                                                               \
            [](Config &c, const FieldIndex &i, int n) -> bool                            \
        {                                                                                \
            auto *v = accessor(c, i);                                                    \
            if (!v || n < 0 || n > (cap))                                                \
            {                                                                            \
                return false;                                                            \
            }                                                                            \
            BeforeResize(c, *v, static_cast<size_t>(n));                                 \
            const size_t oldSize = v->size();                                            \
            v->resize(static_cast<size_t>(n), DefaultElement<ElementOf<decltype(*v)>>()); \
            AfterGrow(*v, oldSize);                                                      \
            return true;                                                                 \
        },                                                                               \
            eraseFn, findFn                                                              \
    }
        // In FieldCollection order, NONE excluded.
        const CollectionInfo COLLECTION_TABLE[] = {
            COLLECTION_ROW(NEON_RECTS, "neon.rects", false, false, MAX_NEON_RECTS, RectsOf, nullptr, nullptr),
            COLLECTION_ROW(ARCS, "neon.rects[].arcs", true, false, MAX_ARCS, RectArcsOf, ERASE_ROW(RectArcsOf), FIND_ROW(RectArcsOf)),
            COLLECTION_ROW(SEGMENTS, "neon.rects[].segmentBoosts", true, false, MAX_SEGMENT_BOOSTS, RectSegmentsOf, ERASE_ROW(RectSegmentsOf), FIND_ROW(RectSegmentsOf)),
            COLLECTION_ROW(RECT_STOPS, "neon.rects[].colorStops", true, false, MAX_COLOR_STOPS, RectStopsOf, ERASE_ROW(RectStopsOf), nullptr),
            COLLECTION_ROW(ARC_STOPS, "neon.rects[].arcs[].colorStops", true, true, MAX_COLOR_STOPS, ArcStopsOf, ERASE_ROW(ArcStopsOf), nullptr),
            COLLECTION_ROW(SEGMENT_STOPS, "neon.rects[].segmentBoosts[].colorStops", true, true, MAX_COLOR_STOPS, SegmentStopsOf, ERASE_ROW(SegmentStopsOf), nullptr),
            COLLECTION_ROW(LAMPS, "spotlight.lamps", false, false, SPOT_MAX_LAMPS, LampsOf, ERASE_ROW(LampsOf), nullptr),
            COLLECTION_ROW(SHAPES, "shapes", false, false, MAX_SHAPES, ShapesOf, EraseShape, FIND_ROW(ShapesOf))};
#undef COLLECTION_ROW
#undef FIND_ROW
#undef ERASE_ROW
        static_assert(sizeof(COLLECTION_TABLE) / sizeof(COLLECTION_TABLE[0]) == FIELD_COLLECTION_COUNT - 1,
                      "FieldCollection changed: update COLLECTION_TABLE");
    } // namespace

    const CollectionInfo *GetCollectionInfo(FieldCollection collection)
    {
        const int index = static_cast<int>(collection) - 1;
        return (index >= 0 && index < FIELD_COLLECTION_COUNT - 1) ? &COLLECTION_TABLE[index] : nullptr;
    }

    const FieldDescriptor *GetFieldDescriptors(size_t &count)
    {
        count = FIELD_TABLE_SIZE;
        return FIELD_TABLE;
    }

    const FieldDescriptor *FindField(FieldId id)
    {
        for (const FieldDescriptor &field : FIELD_TABLE)
        {
            if (field.id == id)
            {
                return &field;
            }
        }
        return nullptr;
    }

    const FieldDescriptor *FindField(const char *path)
    {
        if (!path)
        {
            return nullptr;
        }
        for (const FieldDescriptor &field : FIELD_TABLE)
        {
            if (std::strcmp(field.path, path) == 0)
            {
                return &field;
            }
        }
        return nullptr;
    }

    namespace
    {
        /// Calls @p visit with every shape reference of @p c, by reference.
        template <typename ConfigT, typename Visit>
        void ForEachShapeReference(ConfigT &c, Visit visit)
        {
            for (auto &rect : c.neon.rects)
            {
                visit(rect.shapeId);
            }
            visit(c.droplets.followShape);
            visit(c.lensFlare.followShape);
            visit(c.debug.shape);
            visit(c.spotlight.clipShape);
        }

        bool HasShapeId(const Config &c, uint32_t id)
        {
            for (const Shape &shape : c.shapes)
            {
                if (shape.id == id)
                {
                    return true;
                }
            }
            return false;
        }
    } // namespace

    size_t RepointDanglingShapeReferences(Config &config)
    {
        size_t repointed = 0;
        const Config &view = config;
        ForEachShapeReference(config, [&](uint32_t &ref)
                              {
                                  if (ref != 0 && !HasShapeId(view, ref))
                                  {
                                      ref = 0;
                                      ++repointed;
                                  }
                              });
        return repointed;
    }

    size_t ResolveDuplicateShapeIds(Config &config)
    {
        size_t changed = 0;
        std::vector<Shape> &shapes = config.shapes;
        for (size_t i = 1; i < shapes.size(); ++i)
        {
            if (shapes[i].id == 0)
            {
                continue;
            }
            bool duplicate = false;
            for (size_t j = 0; j < i && !duplicate; ++j)
            {
                duplicate = shapes[j].id == shapes[i].id;
            }
            if (duplicate)
            {
                shapes[i].id = 0;
                shapes[i].id = LightIds::NextFreeId(shapes, MAX_SHAPES + 1);
                ++changed;
            }
        }
        return changed;
    }

    bool HasDuplicateShapeIds(const Config &config)
    {
        for (size_t i = 1; i < config.shapes.size(); ++i)
        {
            for (size_t j = 0; j < i; ++j)
            {
                if (config.shapes[i].id != 0 && config.shapes[j].id == config.shapes[i].id)
                {
                    return true;
                }
            }
        }
        return false;
    }

    bool HasDanglingShapeReferences(const Config &config)
    {
        bool dangling = false;
        ForEachShapeReference(config, [&](const uint32_t &ref)
                              {
                                  dangling = dangling || (ref != 0 && !HasShapeId(config, ref));
                              });
        return dangling;
    }
} // namespace EdgeLighting
