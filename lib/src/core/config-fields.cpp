#include "core/config-fields.h"

#include "renderer/spotlight-tuning.h" // SPOT_MAX_LAMPS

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

        // --- Bounds ------------------------------------------------------------
        constexpr double UNBOUNDED = FIELD_UNBOUNDED;                      // float: +/- FLT_MAX
        constexpr double INT_UNBOUNDED = static_cast<double>(INT_MAX);     // int: up to INT_MAX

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

        template <typename C> auto RectOf(C &c, const FieldIndex &i) { return c.GetNeonRect(i.rect); }

        // The members of one rect that are structs of their own.
#define OWNER_IN_RECT(name, member)                                          \
    template <typename C>                                                    \
    auto name(C &c, const FieldIndex &i)                                     \
    {                                                                        \
        auto *r = RectOf(c, i);                                              \
        return r ? &r->member : nullptr;                                     \
    }
        OWNER_IN_RECT(GeometryOf, geometry)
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
        OWNER_ELEMENT(PresOf, preservedSegmentBoosts)
#undef OWNER_ELEMENT

        template <typename C>
        auto PresSegOf(C &c, const FieldIndex &i)
        {
            auto *p = PresOf(c, i);
            return p ? &p->segment : nullptr;
        }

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
        OWNER_STOP(PresStopOf, PresSegOf)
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

#define FIELD(id, path, own, OwnerT, ownerFn, member, coll, mn, mx, smn, smx)                        \
    {                                                                                                \
        FieldId::id, path, TypeOf<decltype(OwnerT::member)>::value, FieldCollection::coll,           \
            FieldOwner::own, mn, mx, smn, smx, NonEnumCount<decltype(OwnerT::member)>(),             \
            FIELD_LOCATORS(OwnerT, ownerFn, member)                                                  \
    }
// An identity leaf (FieldDescriptor::readOnly): the host reads it, never sets it.
#define FIELD_IDENTITY(id, path, own, OwnerT, ownerFn, member, coll, mn, mx, smn, smx)               \
    {                                                                                                \
        FieldId::id, path, TypeOf<decltype(OwnerT::member)>::value, FieldCollection::coll,           \
            FieldOwner::own, mn, mx, smn, smx, NonEnumCount<decltype(OwnerT::member)>(),             \
            FIELD_LOCATORS(OwnerT, ownerFn, member), true                                            \
    }
#define FIELD_BOOL(id, path, own, OwnerT, ownerFn, member, coll)                                     \
    {                                                                                                \
        FieldId::id, path, TypeOf<decltype(OwnerT::member)>::value, FieldCollection::coll,           \
            FieldOwner::own, BoolRange<decltype(OwnerT::member)>(0.0), 1.0, 0.0, 1.0, 0,             \
            FIELD_LOCATORS(OwnerT, ownerFn, member)                                                  \
    }
#define FIELD_ENUM(id, path, own, OwnerT, ownerFn, member, coll, count)                              \
    {                                                                                                \
        FieldId::id, path, TypeOf<decltype(OwnerT::member)>::value, FieldCollection::coll,           \
            FieldOwner::own, 0.0, (count)-1, 0.0, (count)-1,                                         \
            EnumCount<decltype(OwnerT::member)>(count), FIELD_LOCATORS(OwnerT, ownerFn, member)      \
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
            FIELD_BOOL(NEON_ENABLE, "neon.enable", NEON, NeonConfig, NeonOf, enable, NONE),
            FIELD(NEON_RESOLUTION_SCALE, "neon.resolutionScale", NEON, NeonConfig, NeonOf, resolutionScale, NONE, 0.001, 1.0, 0.25, 1.0),
            FIELD(NEON_RECT_GEOMETRY_WIDTH, "neon.rects[].geometry.width", RECT_GEOMETRY, RectGeometry, GeometryOf, width, NEON_RECTS, 1.0, UNBOUNDED, 100.0, 3840.0),
            FIELD(NEON_RECT_GEOMETRY_HEIGHT, "neon.rects[].geometry.height", RECT_GEOMETRY, RectGeometry, GeometryOf, height, NEON_RECTS, 1.0, UNBOUNDED, 100.0, 2160.0),
            FIELD(NEON_RECT_GEOMETRY_POSITION, "neon.rects[].geometry.position", RECT_GEOMETRY, RectGeometry, GeometryOf, position, NEON_RECTS, -UNBOUNDED, UNBOUNDED, -200.0, 2400.0),
            FIELD(NEON_RECT_GEOMETRY_CORNER_RADIUS, "neon.rects[].geometry.cornerRadius", RECT_GEOMETRY, RectGeometry, GeometryOf, cornerRadius, NEON_RECTS, 0.0, UNBOUNDED, 0.0, 1080.0),
            FIELD_ENUM(NEON_RECT_GEOMETRY_WINDING, "neon.rects[].geometry.winding", RECT_GEOMETRY, RectGeometry, GeometryOf, winding, NEON_RECTS, WINDING_COUNT),
            FIELD_BOOL(NEON_RECT_ENABLE, "neon.rects[].enable", NEON_RECT, NeonRectConfig, RectOf, enable, NEON_RECTS),
            FIELD(NEON_RECT_NUM_SAMPLES, "neon.rects[].numSamples", NEON_RECT, NeonRectConfig, RectOf, numSamples, NEON_RECTS, 1.0, NEON_MAX_LOOP_SAMPLES, 8.0, NEON_MAX_LOOP_SAMPLES),
            FIELD(NEON_RECT_GRADIENT_LUT_SIZE, "neon.rects[].gradientLutSize", NEON_RECT, NeonRectConfig, RectOf, gradientLutSize, NEON_RECTS, 4.0, INT_UNBOUNDED, 32.0, 256.0),
            FIELD_ENUM(NEON_RECT_OPAQUE_MODE, "neon.rects[].opaqueMode", NEON_RECT, NeonRectConfig, RectOf, opaqueMode, NEON_RECTS, OPAQUE_MODE_COUNT),
            FIELD(NEON_RECT_OPAQUE_COLOR, "neon.rects[].opaqueColor", NEON_RECT, NeonRectConfig, RectOf, opaqueColor, NEON_RECTS, 0.0, 1.0, 0.0, 1.0),
            FIELD_BOOL(NEON_RECT_OPAQUE_INSIDE_CUTOFF_ENABLE, "neon.rects[].opaqueInsideCutoff.enable", CUTOFF, Cutoff, OpaqueInsideOf, enable, NEON_RECTS),
            FIELD(NEON_RECT_OPAQUE_INSIDE_CUTOFF_SIZE, "neon.rects[].opaqueInsideCutoff.size", CUTOFF, Cutoff, OpaqueInsideOf, size, NEON_RECTS, 0.0, UNBOUNDED, 0.0, 200.0),
            FIELD(NEON_RECT_OPAQUE_INSIDE_CUTOFF_SOFTNESS, "neon.rects[].opaqueInsideCutoff.softness", CUTOFF, Cutoff, OpaqueInsideOf, softness, NEON_RECTS, 0.0, UNBOUNDED, 0.0, 20.0),
            FIELD_BOOL(NEON_RECT_OPAQUE_OUTSIDE_CUTOFF_ENABLE, "neon.rects[].opaqueOutsideCutoff.enable", CUTOFF, Cutoff, OpaqueOutsideOf, enable, NEON_RECTS),
            FIELD(NEON_RECT_OPAQUE_OUTSIDE_CUTOFF_SIZE, "neon.rects[].opaqueOutsideCutoff.size", CUTOFF, Cutoff, OpaqueOutsideOf, size, NEON_RECTS, 0.0, UNBOUNDED, 0.0, 200.0),
            FIELD(NEON_RECT_OPAQUE_OUTSIDE_CUTOFF_SOFTNESS, "neon.rects[].opaqueOutsideCutoff.softness", CUTOFF, Cutoff, OpaqueOutsideOf, softness, NEON_RECTS, 0.0, UNBOUNDED, 0.0, 20.0),
            FIELD(NEON_RECT_LINE_WIDTH, "neon.rects[].lineWidth", NEON_RECT, NeonRectConfig, RectOf, lineWidth, NEON_RECTS, 0.0, UNBOUNDED, 0.0, 20.0),
            FIELD(NEON_RECT_FILAMENT_FALLOFF, "neon.rects[].filamentFalloff", NEON_RECT, NeonRectConfig, RectOf, filamentFalloff, NEON_RECTS, 0.001, UNBOUNDED, 0.001, 5.0),
            FIELD(NEON_RECT_INTENSITY, "neon.rects[].intensity", NEON_RECT, NeonRectConfig, RectOf, intensity, NEON_RECTS, 0.0, UNBOUNDED, 0.0, 3.0),
            FIELD(NEON_RECT_GLOW_RADIUS, "neon.rects[].glowRadius", NEON_RECT, NeonRectConfig, RectOf, glowRadius, NEON_RECTS, 0.0, UNBOUNDED, 0.0, 80.0),
            FIELD(NEON_RECT_BLOOM_STRENGTH, "neon.rects[].bloomStrength", NEON_RECT, NeonRectConfig, RectOf, bloomStrength, NEON_RECTS, 0.0, UNBOUNDED, 0.0, 2.0),
            FIELD_ENUM(NEON_RECT_GLOW_SIDE, "neon.rects[].glowSide", NEON_RECT, NeonRectConfig, RectOf, glowSide, NEON_RECTS, GLOW_SIDE_COUNT),
            FIELD(NEON_RECT_GLOW_SIDE_SOFTNESS, "neon.rects[].glowSideSoftness", NEON_RECT, NeonRectConfig, RectOf, glowSideSoftness, NEON_RECTS, 0.0, UNBOUNDED, 0.0, 20.0),
            FIELD_BOOL(NEON_RECT_INSIDE_CUTOFF_ENABLE, "neon.rects[].insideCutoff.enable", CUTOFF, Cutoff, InsideOf, enable, NEON_RECTS),
            FIELD(NEON_RECT_INSIDE_CUTOFF_SIZE, "neon.rects[].insideCutoff.size", CUTOFF, Cutoff, InsideOf, size, NEON_RECTS, 0.0, UNBOUNDED, 0.0, 200.0),
            FIELD(NEON_RECT_INSIDE_CUTOFF_SOFTNESS, "neon.rects[].insideCutoff.softness", CUTOFF, Cutoff, InsideOf, softness, NEON_RECTS, 0.0, UNBOUNDED, 0.0, 20.0),
            FIELD_BOOL(NEON_RECT_OUTSIDE_CUTOFF_ENABLE, "neon.rects[].outsideCutoff.enable", CUTOFF, Cutoff, OutsideOf, enable, NEON_RECTS),
            FIELD(NEON_RECT_OUTSIDE_CUTOFF_SIZE, "neon.rects[].outsideCutoff.size", CUTOFF, Cutoff, OutsideOf, size, NEON_RECTS, 0.0, UNBOUNDED, 0.0, 200.0),
            FIELD(NEON_RECT_OUTSIDE_CUTOFF_SOFTNESS, "neon.rects[].outsideCutoff.softness", CUTOFF, Cutoff, OutsideOf, softness, NEON_RECTS, 0.0, UNBOUNDED, 0.0, 20.0),
            FIELD_ENUM(NEON_RECT_BLEND_SPACE, "neon.rects[].blendSpace", NEON_RECT, NeonRectConfig, RectOf, blendSpace, NEON_RECTS, BLEND_SPACE_COUNT),
            FIELD(NEON_RECT_HUE_ROTATION_RATE, "neon.rects[].hueRotationRate", NEON_RECT, NeonRectConfig, RectOf, hueRotationRate, NEON_RECTS, -UNBOUNDED, UNBOUNDED, -2.0, 2.0),
            FIELD(NEON_RECT_COLOR_TRANSITION_DURATION, "neon.rects[].colorTransitionDuration", NEON_RECT, NeonRectConfig, RectOf, colorTransitionDuration, NEON_RECTS, 0.0, UNBOUNDED, 0.0, 10.0),
            FIELD(NEON_RECT_STOP_POSITION, "neon.rects[].colorStops[].position", COLOR_STOP, ColorStop, RectStopOf, position, RECT_STOPS, -UNBOUNDED, UNBOUNDED, 0.0, 1.0),
            FIELD(NEON_RECT_STOP_COLOR, "neon.rects[].colorStops[].color", COLOR_STOP, ColorStop, RectStopOf, color, RECT_STOPS, 0.0, 1.0, 0.0, 1.0),
            FIELD(NEON_RECT_ARC_START, "neon.rects[].arcs[].start", ARC, Arc, ArcOf, start, ARCS, -UNBOUNDED, UNBOUNDED, 0.0, 1.0),
            FIELD(NEON_RECT_ARC_LENGTH, "neon.rects[].arcs[].length", ARC, Arc, ArcOf, length, ARCS, 0.0, 1.0, 0.0, 1.0),
            FIELD(NEON_RECT_ARC_INTENSITY, "neon.rects[].arcs[].intensity", ARC, Arc, ArcOf, intensity, ARCS, 0.0, UNBOUNDED, 0.0, 4.0),
            FIELD_ENUM(NEON_RECT_ARC_BLEND_SPACE, "neon.rects[].arcs[].blendSpace", ARC, Arc, ArcOf, blendSpace, ARCS, BLEND_SPACE_COUNT),
            FIELD(NEON_RECT_ARC_STOP_POSITION, "neon.rects[].arcs[].colorStops[].position", COLOR_STOP, ColorStop, ArcStopOf, position, ARC_STOPS, -UNBOUNDED, UNBOUNDED, 0.0, 1.0),
            FIELD(NEON_RECT_ARC_STOP_COLOR, "neon.rects[].arcs[].colorStops[].color", COLOR_STOP, ColorStop, ArcStopOf, color, ARC_STOPS, 0.0, 1.0, 0.0, 1.0),
            FIELD(NEON_RECT_SEGMENT_POSITION, "neon.rects[].segmentBoosts[].position", SEGMENT_BOOST, SegmentBoost, SegOf, position, SEGMENTS, -UNBOUNDED, UNBOUNDED, 0.0, 1.0),
            FIELD(NEON_RECT_SEGMENT_LENGTH, "neon.rects[].segmentBoosts[].length", SEGMENT_BOOST, SegmentBoost, SegOf, length, SEGMENTS, 0.0, UNBOUNDED, 0.02, 0.5),
            FIELD(NEON_RECT_SEGMENT_BOOST, "neon.rects[].segmentBoosts[].boost", SEGMENT_BOOST, SegmentBoost, SegOf, boost, SEGMENTS, 0.0, UNBOUNDED, 0.0, 10.0),
            FIELD_ENUM(NEON_RECT_SEGMENT_BLEND_SPACE, "neon.rects[].segmentBoosts[].blendSpace", SEGMENT_BOOST, SegmentBoost, SegOf, blendSpace, SEGMENTS, BLEND_SPACE_COUNT),
            FIELD(NEON_RECT_SEGMENT_STOP_POSITION, "neon.rects[].segmentBoosts[].colorStops[].position", COLOR_STOP, ColorStop, SegStopOf, position, SEGMENT_STOPS, -UNBOUNDED, UNBOUNDED, 0.0, 1.0),
            FIELD(NEON_RECT_SEGMENT_STOP_COLOR, "neon.rects[].segmentBoosts[].colorStops[].color", COLOR_STOP, ColorStop, SegStopOf, color, SEGMENT_STOPS, 0.0, 1.0, 0.0, 1.0),
            FIELD_IDENTITY(NEON_RECT_PRESERVED_ID, "neon.rects[].preservedSegmentBoosts[].id", PRESERVED_SEGMENT, PreservedSegment, PresOf, id, PRESERVED_SEGMENTS, 1.0, INT_UNBOUNDED, 1.0, INT_UNBOUNDED),
            FIELD(NEON_RECT_PRESERVED_POSITION, "neon.rects[].preservedSegmentBoosts[].segment.position", SEGMENT_BOOST, SegmentBoost, PresSegOf, position, PRESERVED_SEGMENTS, -UNBOUNDED, UNBOUNDED, 0.0, 1.0),
            FIELD(NEON_RECT_PRESERVED_LENGTH, "neon.rects[].preservedSegmentBoosts[].segment.length", SEGMENT_BOOST, SegmentBoost, PresSegOf, length, PRESERVED_SEGMENTS, 0.0, UNBOUNDED, 0.02, 0.5),
            FIELD(NEON_RECT_PRESERVED_BOOST, "neon.rects[].preservedSegmentBoosts[].segment.boost", SEGMENT_BOOST, SegmentBoost, PresSegOf, boost, PRESERVED_SEGMENTS, 0.0, UNBOUNDED, 0.0, 10.0),
            FIELD_ENUM(NEON_RECT_PRESERVED_BLEND_SPACE, "neon.rects[].preservedSegmentBoosts[].segment.blendSpace", SEGMENT_BOOST, SegmentBoost, PresSegOf, blendSpace, PRESERVED_SEGMENTS, BLEND_SPACE_COUNT),
            FIELD(NEON_RECT_PRESERVED_STOP_POSITION, "neon.rects[].preservedSegmentBoosts[].segment.colorStops[].position", COLOR_STOP, ColorStop, PresStopOf, position, PRESERVED_STOPS, -UNBOUNDED, UNBOUNDED, 0.0, 1.0),
            FIELD(NEON_RECT_PRESERVED_STOP_COLOR, "neon.rects[].preservedSegmentBoosts[].segment.colorStops[].color", COLOR_STOP, ColorStop, PresStopOf, color, PRESERVED_STOPS, 0.0, 1.0, 0.0, 1.0),
            FIELD_BOOL(DEBUG_ENABLE, "debug.enable", DEBUG_CONFIG, DebugConfig, DebugOf, enable, NONE),
            FIELD_BOOL(DEBUG_SHOW_GRADIENT_LUT, "debug.showGradientLUT", DEBUG_CONFIG, DebugConfig, DebugOf, showGradientLUT, NONE),
            FIELD_BOOL(DEBUG_SHOW_COLOR_STOPS, "debug.showColorStops", DEBUG_CONFIG, DebugConfig, DebugOf, showColorStops, NONE),
            FIELD_BOOL(DEBUG_SHOW_WIREFRAME, "debug.showWireframe", DEBUG_CONFIG, DebugConfig, DebugOf, showWireframe, NONE),
            FIELD(DEBUG_WIREFRAME_COLOR, "debug.wireframeColor", DEBUG_CONFIG, DebugConfig, DebugOf, wireframeColor, NONE, 0.0, 1.0, 0.0, 1.0),
            FIELD_BOOL(DEBUG_SHOW_SHARED_BUFFER, "debug.showSharedBuffer", DEBUG_CONFIG, DebugConfig, DebugOf, showSharedBuffer, NONE),
            FIELD(DEBUG_SHARED_BUFFER_INSET_SIZE, "debug.sharedBufferInsetSize", DEBUG_CONFIG, DebugConfig, DebugOf, sharedBufferInsetSize, NONE, 0.1, 1.0, 0.1, 1.0),
            FIELD_BOOL(DEBUG_OPAQUE_ONLY, "debug.opaqueOnly", DEBUG_CONFIG, DebugConfig, DebugOf, opaqueOnly, NONE),
            FIELD_BOOL(DROPLETS_ENABLE, "droplets.enable", DROPLETS, DropletsConfig, DropletsOf, enable, NONE),
            FIELD(DROPLETS_AMOUNT, "droplets.amount", DROPLETS, DropletsConfig, DropletsOf, amount, NONE, 0.0, 1.0, 0.0, 1.0),
            FIELD(DROPLETS_SPEED, "droplets.speed", DROPLETS, DropletsConfig, DropletsOf, speed, NONE, -UNBOUNDED, UNBOUNDED, -4.0, 4.0),
            FIELD(DROPLETS_LANES, "droplets.lanes", DROPLETS, DropletsConfig, DropletsOf, lanes, NONE, 1.0, INT_UNBOUNDED, 1.0, 6.0),
            FIELD(DROPLETS_BAND_WIDTH, "droplets.bandWidth", DROPLETS, DropletsConfig, DropletsOf, bandWidth, NONE, 1.0, UNBOUNDED, 4.0, 200.0),
            FIELD(DROPLETS_BAND_OFFSET, "droplets.bandOffset", DROPLETS, DropletsConfig, DropletsOf, bandOffset, NONE, -UNBOUNDED, UNBOUNDED, -50.0, 50.0),
            FIELD(DROPLETS_TINT, "droplets.tint", DROPLETS, DropletsConfig, DropletsOf, tint, NONE, 0.0, UNBOUNDED, 0.0, 1.0),
            FIELD_BOOL(LENS_FLARE_ENABLE, "lensFlare.enable", LENS_FLARE, LensFlareConfig, LensFlareOf, enable, NONE),
            FIELD(LENS_FLARE_PERIMETER_POSITION, "lensFlare.perimeterPosition", LENS_FLARE, LensFlareConfig, LensFlareOf, perimeterPosition, NONE, -UNBOUNDED, UNBOUNDED, 0.0, 1.0),
            FIELD(LENS_FLARE_PERIMETER_OFFSET, "lensFlare.perimeterOffset", LENS_FLARE, LensFlareConfig, LensFlareOf, perimeterOffset, NONE, -UNBOUNDED, UNBOUNDED, -500.0, 500.0),
            FIELD(LENS_FLARE_SIZE, "lensFlare.size", LENS_FLARE, LensFlareConfig, LensFlareOf, size, NONE, 0.0, UNBOUNDED, 0.0, 5.0),
            FIELD(LENS_FLARE_COLOR, "lensFlare.color", LENS_FLARE, LensFlareConfig, LensFlareOf, color, NONE, 0.0, UNBOUNDED, 0.0, 1.0),
            FIELD(LENS_FLARE_INTENSITY, "lensFlare.intensity", LENS_FLARE, LensFlareConfig, LensFlareOf, intensity, NONE, 0.0, UNBOUNDED, 0.0, 4.0),
            FIELD(LENS_FLARE_SPREAD, "lensFlare.spread", LENS_FLARE, LensFlareConfig, LensFlareOf, spread, NONE, 0.0, UNBOUNDED, 0.0, 3.0),
            FIELD(LENS_FLARE_GHOST_SPACING, "lensFlare.ghostSpacing", LENS_FLARE, LensFlareConfig, LensFlareOf, ghostSpacing, NONE, 0.0, UNBOUNDED, 0.1, 4.0),
            FIELD(LENS_FLARE_GHOST_SIZE, "lensFlare.ghostSize", LENS_FLARE, LensFlareConfig, LensFlareOf, ghostSize, NONE, -UNBOUNDED, UNBOUNDED, 1.0, 5.0),
            FIELD(LENS_FLARE_GHOST_OFFSET, "lensFlare.ghostOffset", LENS_FLARE, LensFlareConfig, LensFlareOf, ghostOffset, NONE, -UNBOUNDED, UNBOUNDED, -4.0, 3.0),
            FIELD(LENS_FLARE_GHOST_COLOR, "lensFlare.ghostColor", LENS_FLARE, LensFlareConfig, LensFlareOf, ghostColor, NONE, 0.0, UNBOUNDED, 0.0, 1.0),
            FIELD(LENS_FLARE_GHOST_TINT, "lensFlare.ghostTint", LENS_FLARE, LensFlareConfig, LensFlareOf, ghostTint, NONE, 0.0, 1.0, 0.0, 1.0),
            FIELD(LENS_FLARE_FLARE_CENTER, "lensFlare.flareCenter", LENS_FLARE, LensFlareConfig, LensFlareOf, flareCenter, NONE, -UNBOUNDED, UNBOUNDED, 0.0, 1.0),
            FIELD(LENS_FLARE_RAY_DENSITY, "lensFlare.rayDensity", LENS_FLARE, LensFlareConfig, LensFlareOf, rayDensity, NONE, 0.0, 1.0, 0.0, 1.0),
            FIELD(LENS_FLARE_ROTATION_RATE, "lensFlare.rotationRate", LENS_FLARE, LensFlareConfig, LensFlareOf, rotationRate, NONE, -UNBOUNDED, UNBOUNDED, -2.0, 2.0),
            FIELD(LENS_FLARE_RESOLUTION_SCALE, "lensFlare.resolutionScale", LENS_FLARE, LensFlareConfig, LensFlareOf, resolutionScale, NONE, 0.001, 1.0, 0.25, 1.0),
            FIELD_BOOL(SPOTLIGHT_ENABLE, "spotlight.enable", SPOTLIGHT, SpotlightConfig, SpotlightOf, enable, NONE),
            FIELD(SPOTLIGHT_RESOLUTION_SCALE, "spotlight.resolutionScale", SPOTLIGHT, SpotlightConfig, SpotlightOf, resolutionScale, NONE, 0.125, 1.0, 0.125, 1.0),
            FIELD(SPOTLIGHT_CLIP_AREA_POSITION, "spotlight.clipArea.position", CLIP_AREA, ClipArea, ClipAreaOf, position, NONE, -UNBOUNDED, UNBOUNDED, -200.0, 2400.0),
            FIELD(SPOTLIGHT_CLIP_AREA_WIDTH, "spotlight.clipArea.width", CLIP_AREA, ClipArea, ClipAreaOf, width, NONE, 0.0, UNBOUNDED, 0.0, 2400.0),
            FIELD(SPOTLIGHT_CLIP_AREA_HEIGHT, "spotlight.clipArea.height", CLIP_AREA, ClipArea, ClipAreaOf, height, NONE, 0.0, UNBOUNDED, 0.0, 1600.0),
            FIELD(SPOTLIGHT_CLIP_AREA_CORNER_RADIUS, "spotlight.clipArea.cornerRadius", CLIP_AREA, ClipArea, ClipAreaOf, cornerRadius, NONE, 0.0, UNBOUNDED, 0.0, 400.0),
            FIELD(SPOTLIGHT_CLIP_AREA_EDGE_SOFTNESS, "spotlight.clipArea.edgeSoftness", CLIP_AREA, ClipArea, ClipAreaOf, edgeSoftness, NONE, 0.0, UNBOUNDED, 0.0, 40.0),
            FIELD_ENUM(SPOTLIGHT_CLIP_AREA_MODE, "spotlight.clipArea.mode", CLIP_AREA, ClipArea, ClipAreaOf, mode, NONE, CLIP_MODE_COUNT),
            FIELD(SPOTLIGHT_LAMP_POSITION, "spotlight.lamps[].position", SPOT_LIGHT, SpotLight, LampOf, position, LAMPS, -UNBOUNDED, UNBOUNDED, -200.0, 2400.0),
            FIELD(SPOTLIGHT_LAMP_ANGLE, "spotlight.lamps[].angle", SPOT_LIGHT, SpotLight, LampOf, angle, LAMPS, -UNBOUNDED, UNBOUNDED, -180.0, 360.0),
            FIELD(SPOTLIGHT_LAMP_BEAM_ANGLE, "spotlight.lamps[].beamAngle", SPOT_LIGHT, SpotLight, LampOf, beamAngle, LAMPS, 0.0, 170.0, 3.0, 120.0),
            FIELD(SPOTLIGHT_LAMP_THROW_LENGTH, "spotlight.lamps[].throwLength", SPOT_LIGHT, SpotLight, LampOf, throwLength, LAMPS, 1.0, UNBOUNDED, 20.0, 3000.0),
            FIELD(SPOTLIGHT_LAMP_SPREAD_FALLOFF, "spotlight.lamps[].spreadFalloff", SPOT_LIGHT, SpotLight, LampOf, spreadFalloff, LAMPS, 0.0, 2.0, 0.0, 2.0),
            FIELD(SPOTLIGHT_LAMP_APERTURE_WIDTH, "spotlight.lamps[].apertureWidth", SPOT_LIGHT, SpotLight, LampOf, apertureWidth, LAMPS, 1.0, UNBOUNDED, 2.0, 120.0),
            FIELD(SPOTLIGHT_LAMP_SOFTNESS, "spotlight.lamps[].softness", SPOT_LIGHT, SpotLight, LampOf, softness, LAMPS, 0.0, 1.0, 0.0, 1.0),
            FIELD(SPOTLIGHT_LAMP_INTENSITY, "spotlight.lamps[].intensity", SPOT_LIGHT, SpotLight, LampOf, intensity, LAMPS, 0.0, UNBOUNDED, 0.0, 8.0),
            FIELD(SPOTLIGHT_LAMP_BLOOM, "spotlight.lamps[].bloom", SPOT_LIGHT, SpotLight, LampOf, bloom, LAMPS, 0.0, UNBOUNDED, 0.0, 3.0),
            FIELD(SPOTLIGHT_LAMP_BLOOM_RADIUS, "spotlight.lamps[].bloomRadius", SPOT_LIGHT, SpotLight, LampOf, bloomRadius, LAMPS, 1.0, UNBOUNDED, 4.0, 160.0),
            FIELD(SPOTLIGHT_LAMP_COLOR_TEMP, "spotlight.lamps[].colorTemp", SPOT_LIGHT, SpotLight, LampOf, colorTemp, LAMPS, 1800.0, 8000.0, 1800.0, 8000.0),
            FIELD(SPOTLIGHT_LAMP_TINT, "spotlight.lamps[].tint", SPOT_LIGHT, SpotLight, LampOf, tint, LAMPS, 0.0, UNBOUNDED, 0.0, 1.0),
            FIELD_BOOL(SPOTLIGHT_LAMP_ENABLE, "spotlight.lamps[].enable", SPOT_LIGHT, SpotLight, LampOf, enable, LAMPS),
            FIELD_BOOL(SPOTLIGHT_LAMP_CLIPPED, "spotlight.lamps[].clipped", SPOT_LIGHT, SpotLight, LampOf, clipped, LAMPS)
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
            CHILD(CONFIG, Config, neon),
            CHILD(CONFIG, Config, debug),
            CHILD(CONFIG, Config, droplets),
            CHILD(CONFIG, Config, lensFlare),
            CHILD(CONFIG, Config, spotlight),
            CHILD(NEON, NeonConfig, rects),
            CHILD(NEON_RECT, NeonRectConfig, geometry),
            CHILD(NEON_RECT, NeonRectConfig, opaqueInsideCutoff),
            CHILD(NEON_RECT, NeonRectConfig, opaqueOutsideCutoff),
            CHILD(NEON_RECT, NeonRectConfig, insideCutoff),
            CHILD(NEON_RECT, NeonRectConfig, outsideCutoff),
            CHILD(NEON_RECT, NeonRectConfig, colorStops),
            CHILD(NEON_RECT, NeonRectConfig, segmentBoosts),
            CHILD(NEON_RECT, NeonRectConfig, preservedSegmentBoosts),
            CHILD(NEON_RECT, NeonRectConfig, arcs),
            CHILD(ARC, Arc, colorStops),
            CHILD(SEGMENT_BOOST, SegmentBoost, colorStops),
            CHILD(PRESERVED_SEGMENT, PreservedSegment, segment),
            CHILD(SPOTLIGHT, SpotlightConfig, lamps),
            CHILD(SPOTLIGHT, SpotlightConfig, clipArea)
        };
#undef CHILD

        constexpr size_t CHILD_TABLE_SIZE = sizeof(CHILD_TABLE) / sizeof(CHILD_TABLE[0]);

        const char *const OWNER_NAMES[FIELD_OWNER_COUNT] = {
            "NeonConfig", "NeonRectConfig", "RectGeometry", "Cutoff", "ColorStop", "Arc",
            "SegmentBoost", "PreservedSegment", "DebugConfig", "DropletsConfig",
            "LensFlareConfig", "SpotlightConfig", "ClipArea", "SpotLight", "Config"};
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
        auto RectArcsOf(C &c, const FieldIndex &i) { auto *r = RectOf(c, i); return r ? &r->arcs : nullptr; }
        template <typename C>
        auto RectSegmentsOf(C &c, const FieldIndex &i) { auto *r = RectOf(c, i); return r ? &r->segmentBoosts : nullptr; }
        template <typename C>
        auto RectPreservedOf(C &c, const FieldIndex &i) { auto *r = RectOf(c, i); return r ? &r->preservedSegmentBoosts : nullptr; }
        template <typename C>
        auto RectStopsOf(C &c, const FieldIndex &i) { auto *r = RectOf(c, i); return r ? &r->colorStops : nullptr; }
        template <typename C>
        auto ArcStopsOf(C &c, const FieldIndex &i) { auto *a = ArcOf(c, i); return a ? &a->colorStops : nullptr; }
        template <typename C>
        auto SegmentStopsOf(C &c, const FieldIndex &i) { auto *s = SegOf(c, i); return s ? &s->colorStops : nullptr; }
        template <typename C>
        auto PreservedStopsOf(C &c, const FieldIndex &i) { auto *s = PresSegOf(c, i); return s ? &s->colorStops : nullptr; }

        template <typename V>
        using ElementOf = std::remove_cv_t<std::remove_reference_t<decltype(std::declval<V>()[0])>>;

        // The element a grow appends: the C++ default, except a colour stop (one
        // rule for the rect's, an arc's, a segment's and a preserved segment's).
        template <typename T>
        T DefaultElement() { return T(); }
        template <>
        ColorStop DefaultElement<ColorStop>() { return ColorStop{0.0f, glm::vec4(1.0f)}; }

#define COLLECTION_ROW(id, text, usesRect, usesItem, cap, accessor)                      \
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
            v->resize(static_cast<size_t>(n), DefaultElement<ElementOf<decltype(*v)>>()); \
            return true;                                                                 \
        }                                                                                \
    }
        // In FieldCollection order, NONE excluded.
        const CollectionInfo COLLECTION_TABLE[] = {
            COLLECTION_ROW(NEON_RECTS, "neon.rects", false, false, MAX_NEON_RECTS, RectsOf),
            COLLECTION_ROW(ARCS, "neon.rects[].arcs", true, false, MAX_ARCS, RectArcsOf),
            COLLECTION_ROW(SEGMENTS, "neon.rects[].segmentBoosts", true, false, MAX_SEGMENT_BOOSTS, RectSegmentsOf),
            COLLECTION_ROW(PRESERVED_SEGMENTS, "neon.rects[].preservedSegmentBoosts", true, false, MAX_SEGMENT_BOOSTS, RectPreservedOf),
            COLLECTION_ROW(RECT_STOPS, "neon.rects[].colorStops", true, false, MAX_COLOR_STOPS, RectStopsOf),
            COLLECTION_ROW(ARC_STOPS, "neon.rects[].arcs[].colorStops", true, true, MAX_COLOR_STOPS, ArcStopsOf),
            COLLECTION_ROW(SEGMENT_STOPS, "neon.rects[].segmentBoosts[].colorStops", true, true, MAX_COLOR_STOPS, SegmentStopsOf),
            COLLECTION_ROW(PRESERVED_STOPS, "neon.rects[].preservedSegmentBoosts[].segment.colorStops", true, true, MAX_COLOR_STOPS, PreservedStopsOf),
            COLLECTION_ROW(LAMPS, "spotlight.lamps", false, false, SPOT_MAX_LAMPS, LampsOf)};
#undef COLLECTION_ROW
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

} // namespace EdgeLighting
