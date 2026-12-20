// capi-check: the C ABI's generic field surface, headless. See CMakeLists.txt.
// Exit code 0 when every assertion held; every failure names the field's path.

#include "edge-lighting-capi.h"

#include <cfloat>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <vector>

namespace
{
    int gFailures = 0;
    int gChecks = 0;
    bool gVerbose = false;

    void Expect(bool ok, const std::string &path, const char *what)
    {
        ++gChecks;
        if (!ok)
        {
            ++gFailures;
        }
        if (!ok || gVerbose)
        {
            std::printf("  %s: %s: %s\n", ok ? "ok  " : "FAIL", path.c_str(), what);
        }
    }

    void ExpectCode(el_result_e got, el_result_e want, const std::string &path, const char *what)
    {
        ++gChecks;
        if (got != want)
        {
            ++gFailures;
            std::printf("  FAIL: %s: %s (got %d, want %d)\n", path.c_str(), what, (int)got, (int)want);
        }
        else if (gVerbose)
        {
            std::printf("  ok  : %s: %s\n", path.c_str(), what);
        }
    }

    // ----------------------------------------------------------------------
    // A field's value, whatever its type: up to four doubles (a float and an
    // int both fit a double exactly).
    // ----------------------------------------------------------------------
    struct Value
    {
        double c[4] = {0, 0, 0, 0};
        bool operator==(const Value &o) const { return std::memcmp(c, o.c, sizeof(c)) == 0; }
        bool operator!=(const Value &o) const { return !(*this == o); }
    };

    int ComponentsOf(int32_t type)
    {
        switch (static_cast<el_field_type_e>(type))
        {
        case EL_FIELD_TYPE_VEC2: { return 2; }
        case EL_FIELD_TYPE_VEC3: { return 3; }
        case EL_FIELD_TYPE_VEC4: { return 4; }
        default: { return 1; }
        }
    }

    // The typed call family a field type belongs to.
    enum Family { FAM_BOOL, FAM_I32, FAM_F32, FAM_VEC2, FAM_VEC3, FAM_VEC4, FAM_COUNT };

    Family FamilyOf(int32_t type)
    {
        switch (static_cast<el_field_type_e>(type))
        {
        case EL_FIELD_TYPE_BOOL: { return FAM_BOOL; }
        case EL_FIELD_TYPE_INT:
        case EL_FIELD_TYPE_UINT:
        case EL_FIELD_TYPE_ENUM: { return FAM_I32; }
        case EL_FIELD_TYPE_FLOAT: { return FAM_F32; }
        case EL_FIELD_TYPE_VEC2: { return FAM_VEC2; }
        case EL_FIELD_TYPE_VEC3: { return FAM_VEC3; }
        case EL_FIELD_TYPE_VEC4: { return FAM_VEC4; }
        }
        return FAM_F32;
    }

    el_result_e SetFamily(Family family, el_effect_handle_t e, int32_t f, const el_field_index_t *idx, const Value &v)
    {
        float vec[4] = {(float)v.c[0], (float)v.c[1], (float)v.c[2], (float)v.c[3]};
        switch (family)
        {
        case FAM_BOOL: { return el_effect_set_bool(e, f, idx, (el_bool_t)v.c[0]); }
        case FAM_I32: { return el_effect_set_i32(e, f, idx, (int32_t)v.c[0]); }
        case FAM_F32: { return el_effect_set_f32(e, f, idx, vec[0]); }
        case FAM_VEC2: { return el_effect_set_vec2(e, f, idx, vec); }
        case FAM_VEC3: { return el_effect_set_vec3(e, f, idx, vec); }
        case FAM_VEC4: { return el_effect_set_vec4(e, f, idx, vec); }
        case FAM_COUNT: { break; }
        }
        return EL_ERROR_INVALID_PARAMETER;
    }

    el_result_e GetFamily(Family family, el_effect_handle_t e, int32_t f, const el_field_index_t *idx, Value &v)
    {
        float vec[4] = {0, 0, 0, 0};
        el_result_e r = EL_ERROR_INVALID_PARAMETER;
        switch (family)
        {
        case FAM_BOOL:
        {
            el_bool_t b = 0;
            r = el_effect_get_bool(e, f, idx, &b);
            if (r == EL_SUCCESS) { v.c[0] = b; }
            return r;
        }
        case FAM_I32:
        {
            int32_t i = 0;
            r = el_effect_get_i32(e, f, idx, &i);
            if (r == EL_SUCCESS) { v.c[0] = i; }
            return r;
        }
        case FAM_F32: { r = el_effect_get_f32(e, f, idx, vec); break; }
        case FAM_VEC2: { r = el_effect_get_vec2(e, f, idx, vec); break; }
        case FAM_VEC3: { r = el_effect_get_vec3(e, f, idx, vec); break; }
        case FAM_VEC4: { r = el_effect_get_vec4(e, f, idx, vec); break; }
        case FAM_COUNT: { break; }
        }
        if (r == EL_SUCCESS)
        {
            for (int i = 0; i < 4; ++i) { v.c[i] = vec[i]; }
        }
        return r;
    }

    // ----------------------------------------------------------------------
    // Which indices a collection's elements are addressed by. The tool plays a
    // host that knows the shape of its own config (this is not table-derived
    // on purpose: it is what the header documents).
    // ----------------------------------------------------------------------
    struct Shape { bool rect, item, stop; };
    Shape ShapeOf(int32_t collection)
    {
        switch (static_cast<el_collection_e>(collection))
        {
        case EL_COLLECTION_NONE: { return {false, false, false}; }
        case EL_COLLECTION_NEON_RECTS: { return {true, false, false}; }
        case EL_COLLECTION_ARCS:
        case EL_COLLECTION_SEGMENTS: { return {true, true, false}; }
        case EL_COLLECTION_RECT_STOPS: { return {true, false, true}; }
        case EL_COLLECTION_ARC_STOPS:
        case EL_COLLECTION_SEGMENT_STOPS: { return {true, true, true}; }
        case EL_COLLECTION_LAMPS:
        case EL_COLLECTION_SHAPES: { return {false, true, false}; }
        }
        return {false, false, false};
    }

    constexpr int GROWN = 2; // every collection holds two elements; rects stays 1

    el_field_index_t Idx(int rect, int item, int stop)
    {
        el_field_index_t i;
        i.rect = rect;
        i.item = item;
        i.stop = stop;
        return i;
    }

    // Every collection grown to GROWN, parents first.
    bool Populate(el_effect_handle_t e)
    {
        bool ok = true;
        const el_field_index_t rect0 = Idx(0, 0, 0);
        ok &= el_effect_resize(e, EL_COLLECTION_ARCS, &rect0, GROWN) == EL_SUCCESS;
        ok &= el_effect_resize(e, EL_COLLECTION_SEGMENTS, &rect0, GROWN) == EL_SUCCESS;
        ok &= el_effect_resize(e, EL_COLLECTION_RECT_STOPS, &rect0, GROWN) == EL_SUCCESS;
        ok &= el_effect_resize(e, EL_COLLECTION_LAMPS, &rect0, GROWN) == EL_SUCCESS;
        ok &= el_effect_resize(e, EL_COLLECTION_SHAPES, &rect0, GROWN) == EL_SUCCESS;
        for (int item = 0; item < GROWN; ++item)
        {
            const el_field_index_t parent = Idx(0, item, 0);
            ok &= el_effect_resize(e, EL_COLLECTION_ARC_STOPS, &parent, GROWN) == EL_SUCCESS;
            ok &= el_effect_resize(e, EL_COLLECTION_SEGMENT_STOPS, &parent, GROWN) == EL_SUCCESS;
        }
        return ok;
    }

    // ----------------------------------------------------------------------
    // Values to write
    // ----------------------------------------------------------------------
    double Lerp(double a, double b, double t) { return a + (b - a) * t; }

    // A valid value of the field, different from @p avoid, built from t (0..1)
    // along the useful range. Components differ so a swap would show.
    Value Candidate(const el_field_info_t &info, double t, const Value &avoid)
    {
        Value v;
        const int n = ComponentsOf(info.type);
        for (int k = 0; k < n; ++k)
        {
            const double tk = t + 0.07 * k;
            switch (info.type)
            {
            case EL_FIELD_TYPE_BOOL:
            {
                v.c[0] = (avoid.c[0] != 0) ? 0 : 1;
                break;
            }
            case EL_FIELD_TYPE_ENUM:
            {
                // t selects which of the other values (when there are only two, the one).
                const int other = 1 + (int)(t * 10) % (info.enumCount > 1 ? info.enumCount - 1 : 1);
                v.c[0] = ((int)avoid.c[0] + other) % info.enumCount;
                break;
            }
            case EL_FIELD_TYPE_INT:
            case EL_FIELD_TYPE_UINT:
            {
                // An unbounded useful span (the uint id's) is sampled at its low end.
                const double hi = info.softMax > 1e6 ? info.softMin + 1000.0 : info.softMax;
                double x = std::floor(Lerp(info.softMin, hi, tk));
                if (x < info.min) { x = info.min; }
                if (x > info.max) { x = info.max; }
                if (x == avoid.c[0]) { x = (x + 1 <= info.max) ? x + 1 : x - 1; }
                v.c[0] = x;
                break;
            }
            default:
            {
                double x = (double)(float)Lerp(info.softMin, info.softMax, tk);
                if (x < info.min) { x = info.min; }
                if (x > info.max) { x = info.max; }
                if (x == avoid.c[k]) { x = (double)(float)(x + (info.softMax - info.softMin) * 0.01 + 0.0078125); }
                if (x > info.max) { x = info.max; }
                v.c[k] = (double)(float)x;
                break;
            }
            }
        }
        return v;
    }

    // ----------------------------------------------------------------------
    // One field
    // ----------------------------------------------------------------------
    struct Rig
    {
        el_effect_handle_t effect;
        int32_t field;
        el_field_info_t info;
        std::string path;
        Family family;
    };

    // The first and last element of the field's collection.
    void Addresses(const el_field_info_t &info, el_field_index_t &first, el_field_index_t &last)
    {
        const Shape s = ShapeOf(info.collection);
        first = Idx(0, 0, 0);
        last = Idx(0, s.item ? GROWN - 1 : 0, s.stop ? GROWN - 1 : 0);
        // A rect is addressed at 0 only, so a NEON_RECTS field has one element.
    }

    Value Read(const Rig &r, const el_field_index_t &idx)
    {
        Value v;
        el_result_e rc = GetFamily(r.family, r.effect, r.field, &idx, v);
        Expect(rc == EL_SUCCESS, r.path, "get succeeds at a valid index");
        return v;
    }

    // A refused set: the code is the one wanted and nothing changed anywhere.
    void ExpectRefused(const Rig &r, const el_field_index_t &where, const Value &v, el_result_e want,
                       const char *what, const el_field_index_t &watch1, const el_field_index_t &watch2)
    {
        const Value before1 = Read(r, watch1);
        const Value before2 = Read(r, watch2);
        ExpectCode(SetFamily(r.family, r.effect, r.field, &where, v), want, r.path, what);
        Expect(Read(r, watch1) == before1 && Read(r, watch2) == before2, r.path, what);
    }

    // Identity the host reads and never sets (an arc's or segment's id).
    void CheckReadOnly(const Rig &r, const el_field_index_t &first, const el_field_index_t &last)
    {
        Expect(r.info.readOnly != 0, r.path, "reported read-only");
        const Value atFirst = Read(r, first);
        const Value atLast = Read(r, last);
        Expect(atFirst.c[0] >= r.info.min && atLast.c[0] >= r.info.min, r.path, "the handed-out ids are inside the valid range");
        Value v;
        v.c[0] = atFirst.c[0] + 5;
        ExpectRefused(r, first, v, EL_ERROR_NOT_SUPPORTED, "a set of a valid value is refused", first, last);
        v.c[0] = -1;
        ExpectRefused(r, first, v, EL_ERROR_NOT_SUPPORTED, "a set of an out-of-range value is refused", first, last);
        v.c[0] = atFirst.c[0];
        ExpectRefused(r, first, v, EL_ERROR_NOT_SUPPORTED, "even a set of the value it holds is refused", first, last);
        Value f;
        f.c[0] = 1;
        ExpectCode(el_effect_set_f32(r.effect, r.field, &first, 1.0f), EL_ERROR_TYPE_MISMATCH, r.path, "a set of another type");
        const el_field_index_t past = Idx(0, GROWN, 0);
        ExpectCode(SetFamily(r.family, r.effect, r.field, &past, v), EL_ERROR_OUT_OF_RANGE, r.path, "an index past the count is still reported");
        ExpectCode(SetFamily(r.family, r.effect, r.field, nullptr, v), EL_ERROR_INVALID_PARAMETER, r.path, "a NULL index is still refused");
        Value out;
        out.c[0] = 12345.0;
        ExpectCode(GetFamily(r.family, r.effect, r.field, &past, out), EL_ERROR_OUT_OF_RANGE, r.path, "a get past the count");
        Expect(out.c[0] == 12345.0, r.path, "and writes nothing");
    }

    // el_field_enum_name: every value of an ENUM has a name; a non-enum, a value
    // outside 0 .. enumCount - 1, an unknown field and a null out are refused and
    // leave the output alone.
    void CheckEnumNames(const el_field_info_t &info, int32_t field, const std::string &path)
    {
        static const char *const SENTINEL = "sentinel";
        const char *name = SENTINEL;
        if (info.type != EL_FIELD_TYPE_ENUM)
        {
            ExpectCode(el_field_enum_name(field, 0, &name), EL_ERROR_TYPE_MISMATCH, path, "a non-enum has no value names");
            Expect(name == SENTINEL, path, "and the output is untouched");
            return;
        }
        for (int32_t v = 0; v < info.enumCount; ++v)
        {
            name = nullptr;
            ExpectCode(el_field_enum_name(field, v, &name), EL_SUCCESS, path, "an enum value has a name");
            Expect(name && name[0], path, "the name is non-empty");
        }
        name = SENTINEL;
        ExpectCode(el_field_enum_name(field, -1, &name), EL_ERROR_OUT_OF_RANGE, path, "enum name -1 is refused");
        ExpectCode(el_field_enum_name(field, info.enumCount, &name), EL_ERROR_OUT_OF_RANGE, path, "enum name == enumCount is refused");
        Expect(name == SENTINEL, path, "and the output is untouched");
        ExpectCode(el_field_enum_name(field, 0, nullptr), EL_ERROR_INVALID_PARAMETER, path, "a null out is refused");
    }

    void CheckField(el_effect_handle_t effect, int32_t field)
    {
        Rig r;
        r.effect = effect;
        r.field = field;
        r.family = FAM_F32;
        el_field_info_t info;
        if (el_field_info(field, &info) != EL_SUCCESS)
        {
            Expect(false, "field " + std::to_string((int)field), "el_field_info succeeds");
            return;
        }
        r.info = info;
        r.path = info.path;
        r.family = FamilyOf(info.type);

        // Metadata
        Expect(info.path && info.path[0], r.path, "path is non-empty");
        Expect(info.min <= info.softMin && info.softMin <= info.softMax && info.softMax <= info.max, r.path,
               "min <= softMin <= softMax <= max");
        Expect((info.type == EL_FIELD_TYPE_ENUM) == (info.enumCount > 0), r.path, "enumCount only on an ENUM");
        Expect(info.help && info.help[0], r.path, "help is non-empty");
        Expect(info.hint >= EL_FIELD_HINT_NONE && info.hint <= EL_FIELD_HINT_APP_POSITION, r.path, "hint is a known value");
        CheckEnumNames(info, field, r.path);

        el_field_index_t first, last;
        Addresses(info, first, last);
        const bool indexed = info.collection != EL_COLLECTION_NONE;
        const bool twoElements = indexed && info.collection != EL_COLLECTION_NEON_RECTS;
        if (info.readOnly)
        {
            CheckReadOnly(r, first, last);
            return;
        }
        const Value defaultFirst = Read(r, first);
        const Value defaultLast = Read(r, last);

        // Round trip at the first and the last element, different values, no cross-talk.
        const Value a = Candidate(info, 0.30, defaultFirst);
        const Value b = Candidate(info, 0.65, twoElements ? defaultLast : a);
        Expect(a != defaultFirst, r.path, "the first test value differs from the default");
        ExpectCode(SetFamily(r.family, effect, field, &first, a), EL_SUCCESS, r.path, "set at the first element");
        Expect(Read(r, first) == a, r.path, "first element reads back equal");
        // NULL index: all zero, accepted only outside every collection.
        Value viaNull;
        if (indexed)
        {
            ExpectCode(GetFamily(r.family, effect, field, nullptr, viaNull), EL_ERROR_INVALID_PARAMETER, r.path,
                       "a NULL index on a collection field is refused (get)");
            ExpectCode(SetFamily(r.family, effect, field, nullptr, a), EL_ERROR_INVALID_PARAMETER, r.path,
                       "a NULL index on a collection field is refused (set)");
        }
        else
        {
            Expect(GetFamily(r.family, effect, field, nullptr, viaNull) == EL_SUCCESS && viaNull == a, r.path,
                   "a NULL index addresses a top-level field");
        }
        if (twoElements)
        {
            ExpectCode(SetFamily(r.family, effect, field, &last, b), EL_SUCCESS, r.path, "set at the last element");
            Expect(Read(r, last) == b, r.path, "last element reads back equal");
            Expect(Read(r, first) == a, r.path, "the first element is untouched by a write to the last");
        }
        // Idempotent
        ExpectCode(SetFamily(r.family, effect, field, &first, a), EL_SUCCESS, r.path, "setting the same value again");

        // A THIRD value, different from the stored one in every component: a refused
        // vector is built on it, so a set that wrote some components before failing
        // on a later one leaves the stored value changed.
        const Value third = Candidate(info, 0.5, a);
        for (int k = 0; k < ComponentsOf(info.type); ++k)
        {
            Expect(third.c[k] != a.c[k] || info.type == EL_FIELD_TYPE_BOOL, r.path, "the third test value differs in every component");
        }
        const el_field_index_t w1 = first;
        const el_field_index_t w2 = twoElements ? last : first;

        // Bounds: below min / above max (where the field has one).
        const int n = ComponentsOf(info.type);
        const bool isFloat = (info.type == EL_FIELD_TYPE_FLOAT || n > 1);
        const bool isInt = (info.type == EL_FIELD_TYPE_INT || info.type == EL_FIELD_TYPE_UINT);
        if (isFloat || isInt)
        {
            // "Unbounded" is a bound at the type's own limit: exactly +/- FLT_MAX or INT_MAX.
            const double lowLimit = isFloat ? -(double)FLT_MAX : -(double)INT_MAX;
            const double highLimit = isFloat ? (double)FLT_MAX : (double)INT_MAX;
            for (int k = 0; k < n; ++k)
            {
                if (info.min > lowLimit)
                {
                    Value below = third;
                    double x = info.min - (isFloat ? std::fmax(1.0, std::fabs(info.min) * 0.01) : 1.0);
                    if (isFloat && (float)x >= info.min) { x = std::nextafter((double)(float)info.min, -1e30) - 1.0; }
                    below.c[k] = (double)(isFloat ? (float)x : x);
                    ExpectRefused(r, first, below, EL_ERROR_OUT_OF_RANGE, "a component below min is refused", w1, w2);
                }
                if (info.max < highLimit)
                {
                    Value above = third;
                    double x = info.max + (isFloat ? std::fmax(1.0, std::fabs(info.max) * 0.01) : 1.0);
                    above.c[k] = (double)(isFloat ? (float)x : x);
                    ExpectRefused(r, first, above, EL_ERROR_OUT_OF_RANGE, "a component above max is refused", w1, w2);
                }
            }
        }
        // The extremes themselves are accepted on an unbounded side.
        if (isFloat)
        {
            for (int k = 0; k < n; ++k)
            {
                for (const double extreme : {(double)FLT_MAX, -(double)FLT_MAX})
                {
                    const bool bounded = extreme > 0 ? info.max < (double)FLT_MAX : info.min > -(double)FLT_MAX;
                    if (bounded)
                    {
                        continue;
                    }
                    Value v = third;
                    v.c[k] = extreme;
                    ExpectCode(SetFamily(r.family, effect, field, &first, v), EL_SUCCESS, r.path, "FLT_MAX / -FLT_MAX is accepted on an unbounded side");
                    Expect(Read(r, first) == v, r.path, "and reads back equal");
                    ExpectCode(SetFamily(r.family, effect, field, &first, a), EL_SUCCESS, r.path, "restore");
                }
            }
        }
        // Non-finite
        if (isFloat)
        {
            const double bad[3] = {NAN, INFINITY, -INFINITY};
            for (int k = 0; k < n; ++k)
            {
                for (double x : bad)
                {
                    Value v = third;
                    v.c[k] = x;
                    ExpectRefused(r, first, v, EL_ERROR_INVALID_PARAMETER, "a non-finite component is refused", w1, w2);
                }
            }
        }
        // ENUM out of range
        if (info.type == EL_FIELD_TYPE_ENUM)
        {
            Value v;
            v.c[0] = -1;
            ExpectRefused(r, first, v, EL_ERROR_OUT_OF_RANGE, "enum -1 is refused", w1, w2);
            v.c[0] = info.enumCount;
            ExpectRefused(r, first, v, EL_ERROR_OUT_OF_RANGE, "enum == enumCount is refused", w1, w2);
        }
        // Wrong type: every other family is refused, set and get.
        for (int fam = 0; fam < FAM_COUNT; ++fam)
        {
            if (fam == r.family) { continue; }
            const Value before = Read(r, first);
            ExpectCode(SetFamily((Family)fam, effect, field, &first, a), EL_ERROR_TYPE_MISMATCH, r.path,
                       "a set of another type is refused");
            Value out;
            out.c[0] = 12345.0;
            ExpectCode(GetFamily((Family)fam, effect, field, &first, out), EL_ERROR_TYPE_MISMATCH, r.path,
                       "a get of another type is refused");
            Expect(out.c[0] == 12345.0 && Read(r, first) == before, r.path, "a type mismatch changes and writes nothing");
        }
        // Bad indices
        if (indexed)
        {
            const Shape s = ShapeOf(info.collection);
            struct Bad { el_field_index_t at; el_result_e want; const char *what; };
            std::vector<Bad> bad;
            if (s.rect)
            {
                bad.push_back({Idx(1, 0, 0), EL_ERROR_NOT_SUPPORTED, "rect 1 is refused (first rect only)"});
                bad.push_back({Idx(-1, 0, 0), EL_ERROR_INVALID_PARAMETER, "a negative rect is refused"});
                bad.push_back({Idx(1000, 0, 0), EL_ERROR_NOT_SUPPORTED, "a far rect is refused"});
            }
            if (s.item)
            {
                bad.push_back({Idx(0, GROWN, 0), EL_ERROR_OUT_OF_RANGE, "item past the count is refused"});
                bad.push_back({Idx(0, 1000000, 0), EL_ERROR_OUT_OF_RANGE, "a far item is refused"});
                bad.push_back({Idx(0, -1, 0), EL_ERROR_INVALID_PARAMETER, "a negative item is refused"});
            }
            if (s.stop)
            {
                bad.push_back({Idx(0, 0, GROWN), EL_ERROR_OUT_OF_RANGE, "stop past the count is refused"});
                bad.push_back({Idx(0, 0, -1), EL_ERROR_INVALID_PARAMETER, "a negative stop is refused"});
            }
            for (const Bad &b2 : bad)
            {
                ExpectRefused(r, b2.at, a, b2.want, b2.what, w1, w2);
                Value out;
                out.c[0] = 12345.0;
                ExpectCode(GetFamily(r.family, effect, field, &b2.at, out), b2.want, r.path, b2.what);
                Expect(out.c[0] == 12345.0, r.path, "a refused get writes nothing");
            }
        }
        else
        {
            // No collection: the indices are ignored, whatever they hold.
            const el_field_index_t junk = Idx(7, -3, 99);
            const Value c = Candidate(info, 0.5, a);
            ExpectCode(SetFamily(r.family, effect, field, &junk, c), EL_SUCCESS, r.path, "indices are ignored outside a collection");
            Expect(Read(r, first) == c, r.path, "the write reached the one field");
        }
        // Null value pointers.
        switch (r.family)
        {
        case FAM_BOOL: { ExpectCode(el_effect_get_bool(effect, field, &first, nullptr), EL_ERROR_INVALID_PARAMETER, r.path, "null out pointer"); break; }
        case FAM_I32: { ExpectCode(el_effect_get_i32(effect, field, &first, nullptr), EL_ERROR_INVALID_PARAMETER, r.path, "null out pointer"); break; }
        case FAM_F32: { ExpectCode(el_effect_get_f32(effect, field, &first, nullptr), EL_ERROR_INVALID_PARAMETER, r.path, "null out pointer"); break; }
        case FAM_VEC2: { ExpectCode(el_effect_set_vec2(effect, field, &first, nullptr), EL_ERROR_INVALID_PARAMETER, r.path, "null vector"); break; }
        case FAM_VEC3: { ExpectCode(el_effect_set_vec3(effect, field, &first, nullptr), EL_ERROR_INVALID_PARAMETER, r.path, "null vector"); break; }
        case FAM_VEC4: { ExpectCode(el_effect_set_vec4(effect, field, &first, nullptr), EL_ERROR_INVALID_PARAMETER, r.path, "null vector"); break; }
        case FAM_COUNT: { break; }
        }
    }

    // ----------------------------------------------------------------------
    // Collections
    // ----------------------------------------------------------------------
    void CheckCollections(el_effect_handle_t e)
    {
        std::printf("collections\n");
        const el_field_index_t rect0 = Idx(0, 0, 0);
        int32_t n = -99;

        for (int c = EL_COLLECTION_NEON_RECTS; c <= EL_COLLECTION_SHAPES; ++c)
        {
            const int32_t col = c;
            el_collection_info_t info;
            Expect(el_collection_info(col, &info) == EL_SUCCESS, "collection " + std::to_string(c), "info succeeds");
            const std::string path = info.path ? info.path : "?";
            Expect(info.path && info.path[0] && info.cap > 0, path, "path and cap are set");
            const Shape s = ShapeOf(col);
            Expect((info.usesRect != 0) == (s.rect && col != EL_COLLECTION_NEON_RECTS) && (info.usesItem != 0) == (s.item && s.stop), path + " (rect " + std::to_string(info.usesRect) + ", item " + std::to_string(info.usesItem) + ")",
                   "the parent indices are the shape's (item only for a stop vector, rect for all but the rects)");
            const el_field_index_t parent = Idx(0, 0, 0);

            // Every collection grows through the parent that exists.
            ExpectCode(el_effect_get_count(e, col, &parent, &n), EL_SUCCESS, path, "count");
            if (col == EL_COLLECTION_NEON_RECTS)
            {
                Expect(n == 1, path, "one rect");
                ExpectCode(el_effect_resize(e, col, &parent, 2), EL_ERROR_NOT_SUPPORTED, path, "resizing the rects is refused");
                ExpectCode(el_effect_resize(e, col, &parent, 1), EL_ERROR_NOT_SUPPORTED, path, "even to the same size");
                continue;
            }
            ExpectCode(el_effect_resize(e, col, &parent, info.cap), EL_SUCCESS, path, "resize to the cap");
            ExpectCode(el_effect_get_count(e, col, &parent, &n), EL_SUCCESS, path, "count after growing");
            Expect(n == info.cap, path, "the count is the cap");
            ExpectCode(el_effect_resize(e, col, &parent, info.cap + 1), EL_ERROR_OUT_OF_RANGE, path, "cap + 1 is refused");
            ExpectCode(el_effect_resize(e, col, &parent, -1), EL_ERROR_INVALID_PARAMETER, path, "-1 is refused");
            ExpectCode(el_effect_resize(e, col, &parent, INT32_MAX), EL_ERROR_OUT_OF_RANGE, path, "INT32_MAX is refused");
            ExpectCode(el_effect_get_count(e, col, &parent, &n), EL_SUCCESS, path, "count after refusals");
            Expect(n == info.cap, path, "a refused resize changes nothing");
            ExpectCode(el_effect_resize(e, col, &parent, 0), EL_SUCCESS, path, "resize to 0");
            ExpectCode(el_effect_get_count(e, col, &parent, &n), EL_SUCCESS, path, "count at 0");
            Expect(n == 0, path, "empty");
            ExpectCode(el_effect_resize(e, col, &parent, GROWN), EL_SUCCESS, path, "back to the working size");

            // Parent addressing
            const el_field_index_t farRect = Idx(1, 0, 0);
            if (s.rect)
            {
                ExpectCode(el_effect_resize(e, col, &farRect, 1), EL_ERROR_NOT_SUPPORTED, path, "rect 1 is refused");
                ExpectCode(el_effect_get_count(e, col, &farRect, &n), EL_ERROR_NOT_SUPPORTED, path, "rect 1 count is refused");
                const el_field_index_t negRect = Idx(-1, 0, 0);
                ExpectCode(el_effect_resize(e, col, &negRect, 1), EL_ERROR_INVALID_PARAMETER, path, "rect -1 is refused");
            }
            if (s.item && s.stop)
            {
                const el_field_index_t pastItem = Idx(0, GROWN, 0);
                ExpectCode(el_effect_resize(e, col, &pastItem, 1), EL_ERROR_OUT_OF_RANGE, path, "a parent item past the count is refused");
                ExpectCode(el_effect_get_count(e, col, &pastItem, &n), EL_ERROR_OUT_OF_RANGE, path, "its count is refused");
                const el_field_index_t negItem = Idx(0, -1, 0);
                ExpectCode(el_effect_resize(e, col, &negItem, 1), EL_ERROR_INVALID_PARAMETER, path, "a negative parent item is refused");
            }
        }
        // Call-level errors
        ExpectCode(el_effect_get_count(e, EL_COLLECTION_NONE, &rect0, &n), EL_ERROR_INVALID_PARAMETER, "collections", "NONE has no count");
        ExpectCode(el_effect_resize(e, EL_COLLECTION_NONE, &rect0, 1), EL_ERROR_INVALID_PARAMETER, "collections", "NONE cannot be resized");
        ExpectCode(el_effect_resize(e, 99, &rect0, 1), EL_ERROR_INVALID_PARAMETER, "collections", "an unknown collection");
        ExpectCode(el_effect_get_count(e, EL_COLLECTION_ARCS, &rect0, nullptr), EL_ERROR_INVALID_PARAMETER, "collections", "null out");
        ExpectCode(el_effect_get_count(nullptr, EL_COLLECTION_ARCS, &rect0, &n), EL_ERROR_INVALID_HANDLE, "collections", "null effect");
        ExpectCode(el_effect_resize(nullptr, EL_COLLECTION_ARCS, &rect0, 1), EL_ERROR_INVALID_HANDLE, "collections", "null effect resize");
        ExpectCode(el_effect_get_count(e, EL_COLLECTION_ARCS, nullptr, &n), EL_SUCCESS, "collections", "NULL parent = zeros");
    }

    // A grown colour stop is position 0, colour (1,1,1,1), in all three stop collections.
    void CheckGrownStops(el_effect_handle_t e)
    {
        std::printf("grown stops\n");
        struct Kind { int32_t collection; int32_t position; int32_t color; const char *name; };
        const Kind kinds[] = {
            {EL_COLLECTION_RECT_STOPS, EL_CFG_NEON_RECT_STOP_POSITION, EL_CFG_NEON_RECT_STOP_COLOR, "rect"},
            {EL_COLLECTION_ARC_STOPS, EL_CFG_NEON_RECT_ARC_STOP_POSITION, EL_CFG_NEON_RECT_ARC_STOP_COLOR, "arc"},
            {EL_COLLECTION_SEGMENT_STOPS, EL_CFG_NEON_RECT_SEGMENT_STOP_POSITION, EL_CFG_NEON_RECT_SEGMENT_STOP_COLOR, "segment"}};
        const el_field_index_t parent = Idx(0, 0, 0);
        for (const Kind &k : kinds)
        {
            const std::string name = std::string("grown ") + k.name + " stops";
            ExpectCode(el_effect_resize(e, k.collection, &parent, 0), EL_SUCCESS, name, "shrink to 0");
            ExpectCode(el_effect_resize(e, k.collection, &parent, 3), EL_SUCCESS, name, "grow to 3");
            for (int stop = 0; stop < 3; ++stop)
            {
                const el_field_index_t at = Idx(0, 0, stop);
                float color[4] = {-1, -1, -1, -1};
                float position = -1;
                ExpectCode(el_effect_get_vec4(e, k.color, &at, color), EL_SUCCESS, name, "get colour");
                ExpectCode(el_effect_get_f32(e, k.position, &at, &position), EL_SUCCESS, name, "get position");
                Expect(color[0] == 1 && color[1] == 1 && color[2] == 1 && color[3] == 1, name, "a new stop's colour is (1,1,1,1)");
                Expect(position == 0, name, "a new stop's position is 0");
            }
            // A kept stop survives a later grow.
            const el_field_index_t first = Idx(0, 0, 0);
            const float kept[4] = {0.25f, 0.5f, 0.75f, 1.0f};
            ExpectCode(el_effect_set_vec4(e, k.color, &first, kept), EL_SUCCESS, name, "set the first stop");
            ExpectCode(el_effect_resize(e, k.collection, &parent, 4), EL_SUCCESS, name, "grow to 4");
            float back[4] = {0, 0, 0, 0};
            el_effect_get_vec4(e, k.color, &first, back);
            Expect(back[0] == 0.25f && back[2] == 0.75f, name, "a kept stop is untouched by a grow");
            ExpectCode(el_effect_resize(e, k.collection, &parent, GROWN), EL_SUCCESS, name, "back to the working size");
        }
    }

    // ----------------------------------------------------------------------
    // Erase and find-by-id (B6a): ids follow their lights.
    // ----------------------------------------------------------------------
    int32_t ReadId(el_effect_handle_t e, int32_t field, int item)
    {
        const el_field_index_t at = Idx(0, item, 0);
        int32_t id = -1;
        el_effect_get_i32(e, field, &at, &id);
        return id;
    }

    int32_t CountOf(el_effect_handle_t e, int32_t collection, const el_field_index_t &parent)
    {
        int32_t n = -1;
        el_effect_get_count(e, collection, &parent, &n);
        return n;
    }

    void CheckLightIds(el_effect_handle_t e, int32_t collection, int32_t idField, const char *name)
    {
        const std::string path = std::string("erase/find ") + name;
        const el_field_index_t rect0 = Idx(0, 0, 0);
        ExpectCode(el_effect_resize(e, collection, &rect0, 0), EL_SUCCESS, path, "empty the list");
        ExpectCode(el_effect_resize(e, collection, &rect0, 4), EL_SUCCESS, path, "grow to 4");
        for (int i = 0; i < 4; ++i)
        {
            Expect(ReadId(e, idField, i) == i + 1, path, "a grown light's id is index + 1 (unique, from 1)");
        }

        // Erase the middle one: the others keep their ids and shift down.
        ExpectCode(el_effect_erase(e, collection, &rect0, 1), EL_SUCCESS, path, "erase item 1");
        Expect(CountOf(e, collection, rect0) == 3, path, "three left");
        Expect(ReadId(e, idField, 0) == 1 && ReadId(e, idField, 1) == 3 && ReadId(e, idField, 2) == 4, path,
               "ids 1, 3, 4 remain, each with its own light");
        int32_t index = -7;
        ExpectCode(el_effect_find_by_id(e, collection, &rect0, 3, &index), EL_SUCCESS, path, "id 3 is found");
        Expect(index == 1, path, "id 3 moved to item 1");
        ExpectCode(el_effect_find_by_id(e, collection, &rect0, 4, &index), EL_SUCCESS, path, "id 4 is found");
        Expect(index == 2, path, "id 4 moved to item 2");

        // A missing id is a range-style miss; the output is left alone.
        index = 4321;
        ExpectCode(el_effect_find_by_id(e, collection, &rect0, 2, &index), EL_ERROR_OUT_OF_RANGE, path, "an erased id is out of range");
        ExpectCode(el_effect_find_by_id(e, collection, &rect0, 0, &index), EL_ERROR_INVALID_PARAMETER, path, "id 0 is refused");
        ExpectCode(el_effect_find_by_id(e, collection, &rect0, 3, nullptr), EL_ERROR_INVALID_PARAMETER, path, "a null output is refused");
        ExpectCode(el_effect_find_by_id(nullptr, collection, &rect0, 3, &index), EL_ERROR_INVALID_HANDLE, path, "a null effect is refused");
        ExpectCode(el_effect_find_by_id(e, 99, &rect0, 3, &index), EL_ERROR_INVALID_PARAMETER, path, "an unknown collection is refused");
        const el_field_index_t badRect = Idx(1, 0, 0);
        ExpectCode(el_effect_find_by_id(e, collection, &badRect, 3, &index), EL_ERROR_NOT_SUPPORTED, path, "rect 1 is not addressable");
        const el_field_index_t negative = Idx(-1, 0, 0);
        ExpectCode(el_effect_find_by_id(e, collection, &negative, 3, &index), EL_ERROR_INVALID_PARAMETER, path, "a negative rect is refused");
        Expect(index == 4321, path, "every refusal leaves the output untouched");

        // The next grow continues after the highest id (4), not into the gap at 2.
        ExpectCode(el_effect_resize(e, collection, &rect0, 4), EL_SUCCESS, path, "grow by one");
        Expect(ReadId(e, idField, 3) == 5, path, "the new light's id is one past the highest");

        // Erase refusals change nothing.
        ExpectCode(el_effect_erase(e, collection, &rect0, 4), EL_ERROR_OUT_OF_RANGE, path, "erase past the end");
        ExpectCode(el_effect_erase(e, collection, &rect0, -1), EL_ERROR_INVALID_PARAMETER, path, "erase of -1");
        ExpectCode(el_effect_erase(e, collection, &badRect, 0), EL_ERROR_NOT_SUPPORTED, path, "erase under rect 1");
        ExpectCode(el_effect_erase(e, 99, &rect0, 0), EL_ERROR_INVALID_PARAMETER, path, "erase in an unknown collection");
        ExpectCode(el_effect_erase(nullptr, collection, &rect0, 0), EL_ERROR_INVALID_HANDLE, path, "erase on a null effect");
        Expect(CountOf(e, collection, rect0) == 4, path, "refused erases left the count alone");
        Expect(ReadId(e, idField, 0) == 1 && ReadId(e, idField, 3) == 5, path, "and the ids");

        // Erase the highest, then grow: its id is reused (one past the new highest).
        ExpectCode(el_effect_erase(e, collection, &rect0, 3), EL_SUCCESS, path, "erase the highest");
        ExpectCode(el_effect_resize(e, collection, &rect0, 4), EL_SUCCESS, path, "grow again");
        Expect(ReadId(e, idField, 3) == 5, path, "a freed highest id is handed out again");

        // The ids are unique over the whole list.
        bool unique = true;
        for (int i = 0; i < 4; ++i)
        {
            for (int j = i + 1; j < 4; ++j)
            {
                unique = unique && ReadId(e, idField, i) != ReadId(e, idField, j);
            }
        }
        Expect(unique, path, "ids are unique after the erases and grows");

        // Grown to exactly the cap, every light has a non-zero unique id (an
        // off-by-one at the cap left the last one at 0).
        el_collection_info_t capInfo;
        el_collection_info(collection, &capInfo);
        ExpectCode(el_effect_resize(e, collection, &rect0, capInfo.cap), EL_SUCCESS, path, "grow to the cap");
        std::set<int32_t> seen;
        bool allSet = true;
        for (int i = 0; i < capInfo.cap; ++i)
        {
            const int32_t id = ReadId(e, idField, i);
            allSet = allSet && id > 0;
            seen.insert(id);
        }
        Expect(allSet && (int)seen.size() == capInfo.cap, path, "every light at the cap has a non-zero unique id");
        ExpectCode(el_effect_resize(e, collection, &rect0, GROWN), EL_SUCCESS, path, "back to the working size");
    }

    /// A shape that leaves the list - by erase or by a shrinking resize - takes
    /// every reference to it back to 0 (the first shape), so a later grow that
    /// reuses its id cannot retarget them onto a new shape.
    void CheckShapeReferences(el_effect_handle_t e)
    {
        std::printf("shape references\n");
        const el_field_index_t none = Idx(0, 0, 0);
        const int32_t refFields[] = {EL_CFG_DROPLETS_FOLLOW_SHAPE, EL_CFG_LENS_FLARE_FOLLOW_SHAPE, EL_CFG_DEBUG_SHAPE,
                                     EL_CFG_SPOTLIGHT_CLIP_SHAPE, EL_CFG_NEON_RECT_SHAPE_ID};
        const auto pointAll = [&](int32_t id)
        {
            for (const int32_t field : refFields)
            {
                el_effect_set_i32(e, field, &none, id);
            }
        };
        const auto allAre = [&](int32_t id)
        {
            bool all = true;
            for (const int32_t field : refFields)
            {
                int32_t value = -1;
                el_effect_get_i32(e, field, &none, &value);
                all = all && value == id;
            }
            return all;
        };
        ExpectCode(el_effect_resize(e, EL_COLLECTION_SHAPES, &none, 3), EL_SUCCESS, "shape references", "three shapes");
        const int32_t third = ReadId(e, EL_CFG_SHAPE_ID, 2);
        pointAll(third);
        Expect(allAre(third), "shape references", "every reference names shape 3");
        ExpectCode(el_effect_resize(e, EL_COLLECTION_SHAPES, &none, 2), EL_SUCCESS, "shape references", "shrink to 2");
        ExpectCode(el_effect_resize(e, EL_COLLECTION_SHAPES, &none, 3), EL_SUCCESS, "shape references", "grow back to 3");
        Expect(ReadId(e, EL_CFG_SHAPE_ID, 2) == third, "shape references", "the grow reuses the dropped id");
        Expect(allAre(0), "shape references", "a shrink repointed every reference to 0, none landed on the new shape");

        const int32_t second = ReadId(e, EL_CFG_SHAPE_ID, 1);
        pointAll(second);
        ExpectCode(el_effect_erase(e, EL_COLLECTION_SHAPES, &none, 1), EL_SUCCESS, "shape references", "erase shape 2");
        Expect(allAre(0), "shape references", "an erase repointed every reference to 0");
        ExpectCode(el_effect_resize(e, EL_COLLECTION_SHAPES, &none, GROWN), EL_SUCCESS, "shape references", "back to the working size");
    }

    void CheckEraseAndFind(el_effect_handle_t e)
    {
        std::printf("erase and find by id\n");
        CheckLightIds(e, EL_COLLECTION_ARCS, EL_CFG_NEON_RECT_ARC_ID, "arcs");
        CheckLightIds(e, EL_COLLECTION_SEGMENTS, EL_CFG_NEON_RECT_SEGMENT_ID, "segments");
        CheckShapeReferences(e);

        const el_field_index_t rect0 = Idx(0, 0, 0);
        int32_t index = 0;
        // Collections whose elements carry no id.
        for (const int32_t collection : {static_cast<int32_t>(EL_COLLECTION_RECT_STOPS), static_cast<int32_t>(EL_COLLECTION_ARC_STOPS),
                                         static_cast<int32_t>(EL_COLLECTION_LAMPS), static_cast<int32_t>(EL_COLLECTION_NEON_RECTS)})
        {
            ExpectCode(el_effect_find_by_id(e, collection, &rect0, 1, &index), EL_ERROR_NOT_SUPPORTED,
                       "find_by_id " + std::to_string(collection), "a collection without ids");
            el_collection_info_t info;
            el_collection_info(collection, &info);
            Expect(info.hasIds == 0, "collection " + std::to_string(collection), "hasIds is 0");
        }
        for (const int32_t collection : {static_cast<int32_t>(EL_COLLECTION_ARCS), static_cast<int32_t>(EL_COLLECTION_SEGMENTS)})
        {
            el_collection_info_t info;
            el_collection_info(collection, &info);
            Expect(info.hasIds == 1, "collection " + std::to_string(collection), "hasIds is 1");
        }
        ExpectCode(el_effect_erase(e, EL_COLLECTION_NEON_RECTS, &rect0, 0), EL_ERROR_NOT_SUPPORTED, "erase rects", "the rect group is not editable");

        // Erase shifts every other collection down too, with a leaf read to prove it.
        const el_field_index_t lamp0 = Idx(0, 0, 0);
        const float angle0 = 10.0f;
        const float angle1 = 20.0f;
        el_effect_set_f32(e, EL_CFG_SPOTLIGHT_LAMP_ANGLE, &lamp0, angle0);
        const el_field_index_t lamp1 = Idx(0, 1, 0);
        el_effect_set_f32(e, EL_CFG_SPOTLIGHT_LAMP_ANGLE, &lamp1, angle1);
        ExpectCode(el_effect_erase(e, EL_COLLECTION_LAMPS, nullptr, 0), EL_SUCCESS, "erase lamps", "erase lamp 0");
        float angle = 0.0f;
        el_effect_get_f32(e, EL_CFG_SPOTLIGHT_LAMP_ANGLE, &lamp0, &angle);
        Expect(angle == angle1, "erase lamps", "the second lamp shifted down");
        ExpectCode(el_effect_resize(e, EL_COLLECTION_LAMPS, nullptr, GROWN), EL_SUCCESS, "erase lamps", "back to the working size");

        // A stop list under an arc: erase the first stop and the next one moves down.
        const el_field_index_t arc0 = Idx(0, 0, 0);
        ExpectCode(el_effect_resize(e, EL_COLLECTION_ARC_STOPS, &arc0, GROWN), EL_SUCCESS, "erase arc stops", "give arc 0 two stops");
        const float redStop[4] = {1, 0, 0, 1};
        const float blueStop[4] = {0, 0, 1, 1};
        const el_field_index_t stop0 = Idx(0, 0, 0);
        const el_field_index_t stop1 = Idx(0, 0, 1);
        el_effect_set_vec4(e, EL_CFG_NEON_RECT_ARC_STOP_COLOR, &stop0, redStop);
        el_effect_set_vec4(e, EL_CFG_NEON_RECT_ARC_STOP_COLOR, &stop1, blueStop);
        ExpectCode(el_effect_erase(e, EL_COLLECTION_ARC_STOPS, &arc0, 0), EL_SUCCESS, "erase arc stops", "erase stop 0");
        float colour[4] = {0, 0, 0, 0};
        el_effect_get_vec4(e, EL_CFG_NEON_RECT_ARC_STOP_COLOR, &stop0, colour);
        Expect(colour[2] == 1.0f && colour[0] == 0.0f, "erase arc stops", "the second stop shifted down");
        ExpectCode(el_effect_resize(e, EL_COLLECTION_ARC_STOPS, &arc0, GROWN), EL_SUCCESS, "erase arc stops", "back to the working size");
    }

    // ----------------------------------------------------------------------
    // el_animation_bind: every float leaf and every component of a vector leaf
    // is bound once and read back through the generic getters after an apply
    // (the round trip), then every refusal. The element a collection field is
    // bound at is the first one; arcs and segments are addressed by id.
    // ----------------------------------------------------------------------
    el_modulator_handle_t Constant(float v)
    {
        return el_modulator_create_constant(v);
    }

    // The index an animation binds a field at: the first element. An arc or
    // segment (and the stops under one) is addressed by id in item, not by
    // slot (B6b).
    el_field_index_t BindIndex(const el_field_info_t &info, int32_t arcId, int32_t segmentId)
    {
        switch (info.collection)
        {
        case EL_COLLECTION_ARCS:
        case EL_COLLECTION_ARC_STOPS:
        {
            return Idx(0, arcId, 0);
        }
        case EL_COLLECTION_SEGMENTS:
        case EL_COLLECTION_SEGMENT_STOPS:
        {
            return Idx(0, segmentId, 0);
        }
        default:
        {
            return Idx(0, 0, 0);
        }
        }
    }

    // A binding addresses an arc by id: erasing an earlier arc moves the light to
    // another slot and the animation still drives it (and nothing else).
    void CheckAnimationFollowsLight()
    {
        std::printf("animation follows a light by id\n");
        const char *path = "el_animation_bind";
        el_effect_handle_t e = el_effect_create();
        const el_field_index_t none = Idx(0, 0, 0);
        ExpectCode(el_effect_resize(e, EL_COLLECTION_ARCS, &none, 3), EL_SUCCESS, path, "three arcs");
        int32_t id3 = 0;
        const el_field_index_t slot2 = Idx(0, 2, 0);
        ExpectCode(el_effect_get_i32(e, EL_CFG_NEON_RECT_ARC_ID, &slot2, &id3), EL_SUCCESS, path, "the third arc's id");
        for (int i = 0; i < 3; ++i)
        {
            const el_field_index_t at = Idx(0, i, 0);
            el_effect_set_f32(e, EL_CFG_NEON_RECT_ARC_LENGTH, &at, 0.1f);
        }
        el_animation_handle_t anim = el_animation_create_field_bound();
        el_modulator_handle_t m = Constant(0.9f);
        const el_field_index_t byId = Idx(0, id3, 0);
        ExpectCode(el_animation_bind(anim, EL_CFG_NEON_RECT_ARC_LENGTH, &byId, 0, m, EL_COMPOSE_OVERRIDE), EL_SUCCESS, path, "bind by id");
        el_animation_play(anim);
        el_animation_update(anim, 0.1f);

        // Erase the first arc: the third moves to slot 1.
        ExpectCode(el_effect_erase(e, EL_COLLECTION_ARCS, &none, 0), EL_SUCCESS, path, "erase arc 0");
        ExpectCode(el_animation_apply(anim, e), EL_SUCCESS, path, "apply after the erase");
        float first = 0.0f;
        float second = 0.0f;
        const el_field_index_t s0 = Idx(0, 0, 0);
        const el_field_index_t s1 = Idx(0, 1, 0);
        el_effect_get_f32(e, EL_CFG_NEON_RECT_ARC_LENGTH, &s0, &first);
        el_effect_get_f32(e, EL_CFG_NEON_RECT_ARC_LENGTH, &s1, &second);
        Expect(first == 0.1f, path, "the arc now in slot 0 is not written");
        Expect(second == 0.9f, path, "the bound light moved to slot 1 and is still driven");

        // A missing id writes nothing (and does not fail the apply).
        el_field_index_t gone = Idx(0, id3 + 50, 0);
        el_animation_handle_t lost = el_animation_create_field_bound();
        ExpectCode(el_animation_bind(lost, EL_CFG_NEON_RECT_ARC_LENGTH, &gone, 0, m, EL_COMPOSE_OVERRIDE), EL_SUCCESS, path, "bind a missing id");
        el_animation_play(lost);
        el_animation_update(lost, 0.1f);
        ExpectCode(el_animation_apply(lost, e), EL_SUCCESS, path, "apply with a missing light");
        el_effect_get_f32(e, EL_CFG_NEON_RECT_ARC_LENGTH, &s0, &first);
        Expect(first == 0.1f, path, "a missing id leaves every arc alone");
        el_animation_destroy(lost);
        el_animation_destroy(anim);
        el_modulator_destroy(m);
        el_effect_destroy(e);
    }

    void CheckAnimationBind()
    {
        std::printf("animation bind\n");
        const char *path = "el_animation_bind";
        el_effect_handle_t e = el_effect_create();
        Populate(e);
        const el_field_index_t slot0 = Idx(0, 0, 0);
        // The ids of the first arc and the first segment, which the bindings address.
        int32_t arcId = 0;
        int32_t segmentId = 0;
        ExpectCode(el_effect_get_i32(e, EL_CFG_NEON_RECT_ARC_ID, &slot0, &arcId), EL_SUCCESS, path, "the first arc id");
        ExpectCode(el_effect_get_i32(e, EL_CFG_NEON_RECT_SEGMENT_ID, &slot0, &segmentId), EL_SUCCESS, path, "the first segment id");

        el_animation_handle_t anim = el_animation_create_field_bound();
        Expect(anim != nullptr, path, "a field-bound animation");
        std::vector<el_modulator_handle_t> mods;
        struct Channel { int32_t field; int component; float want; std::string name; el_field_index_t read; };
        std::vector<Channel> channels;
        int bound = 0;
        int32_t count = 0;
        el_field_count(&count);
        for (int32_t i = 0; i < count; ++i)
        {
            int32_t field = 0;
            el_field_at(i, &field);
            el_field_info_t info;
            el_field_info(field, &info);
            const int components = (info.type == EL_FIELD_TYPE_FLOAT) ? 1 : (info.type == EL_FIELD_TYPE_VEC2 ? 2 : (info.type == EL_FIELD_TYPE_VEC3 ? 3 : (info.type == EL_FIELD_TYPE_VEC4 ? 4 : 0)));
            const bool isFloat = components > 0;
            const el_field_index_t at = BindIndex(info, arcId, segmentId);
            const el_field_index_t *atPtr = info.collection == EL_COLLECTION_NONE ? nullptr : &at;
            if (!isFloat)
            {
                el_modulator_handle_t m = Constant(0.5f);
                mods.push_back(m);
                // The only read-only leaf is an arc or segment id, a uint: the type
                // check comes first, so it too is a type mismatch.
                ExpectCode(el_animation_bind(anim, field, atPtr, 0, m, EL_COMPOSE_OVERRIDE),
                           EL_ERROR_TYPE_MISMATCH, info.path, "a non-float field is refused");
                continue;
            }
            for (int c = 0; c < components; ++c)
            {
                const float want = 0.125f + 0.015625f * (float)(bound % 40);
                el_modulator_handle_t m = Constant(want);
                mods.push_back(m);
                ExpectCode(el_animation_bind(anim, field, atPtr, c, m, EL_COMPOSE_OVERRIDE), EL_SUCCESS, info.path, "a float channel binds");
                // The same channel is READ at the slot.
                el_field_index_t read = at;
                if (info.collection != EL_COLLECTION_NONE && info.collection != EL_COLLECTION_NEON_RECTS)
                {
                    read.item = 0; // arcs, segments, their stops and lamps are read at the slot
                }
                channels.push_back({field, c, want, std::string(info.path) + "[" + std::to_string(c) + "]", read});
                ++bound;
            }
        }
        Expect(bound > 100, path, "a hundred or more channels were bound");
        el_animation_play(anim);
        el_animation_update(anim, 0.1f);
        ExpectCode(el_animation_apply(anim, e), EL_SUCCESS, path, "apply");
        for (const Channel &ch : channels)
        {
            el_field_info_t info;
            el_field_info(ch.field, &info);
            Value v;
            const el_result_e rc = GetFamily(FamilyOf(info.type), e, ch.field,
                                             info.collection == EL_COLLECTION_NONE ? nullptr : &ch.read, v);
            Expect(rc == EL_SUCCESS && v.c[ch.component] == (double)ch.want, ch.name, "the bound constant reads back through apply");
        }

        // Refusals (each binds nothing: the channel count below does not move).
        const int32_t F = EL_CFG_NEON_RECT_INTENSITY;
        const el_field_index_t r0 = Idx(0, 0, 0);
        el_modulator_handle_t m = Constant(1.0f);
        mods.push_back(m);
        ExpectCode(el_animation_bind(nullptr, F, &r0, 0, m, EL_COMPOSE_OVERRIDE), EL_ERROR_INVALID_HANDLE, path, "null animation");
        ExpectCode(el_animation_bind(anim, F, &r0, 0, nullptr, EL_COMPOSE_OVERRIDE), EL_ERROR_INVALID_HANDLE, path, "null modulator");
        ExpectCode(el_animation_bind(anim, -1, &r0, 0, m, EL_COMPOSE_OVERRIDE), EL_ERROR_INVALID_PARAMETER, path, "negative field");
        ExpectCode(el_animation_bind(anim, 9999, &r0, 0, m, EL_COMPOSE_OVERRIDE), EL_ERROR_INVALID_PARAMETER, path, "unknown field");
        ExpectCode(el_animation_bind(anim, EL_CFG_NEON_RECT_ARC_START, nullptr, 0, m, EL_COMPOSE_OVERRIDE), EL_ERROR_INVALID_PARAMETER, path, "NULL index on a collection field");
        const el_field_index_t negItem = Idx(0, -1, 0);
        ExpectCode(el_animation_bind(anim, EL_CFG_NEON_RECT_ARC_START, &negItem, 0, m, EL_COMPOSE_OVERRIDE), EL_ERROR_INVALID_PARAMETER, path, "negative item");
        const el_field_index_t farRect = Idx(1, 0, 0);
        ExpectCode(el_animation_bind(anim, EL_CFG_NEON_RECT_ARC_START, &farRect, 0, m, EL_COMPOSE_OVERRIDE), EL_ERROR_NOT_SUPPORTED, path, "rect 1");
        const el_field_index_t negRect = Idx(-1, 0, 0);
        ExpectCode(el_animation_bind(anim, EL_CFG_NEON_RECT_ARC_START, &negRect, 0, m, EL_COMPOSE_OVERRIDE), EL_ERROR_INVALID_PARAMETER, path, "negative rect");
        ExpectCode(el_animation_bind(anim, EL_CFG_NEON_RECT_INTENSITY, &r0, 1, m, EL_COMPOSE_OVERRIDE), EL_ERROR_OUT_OF_RANGE, path, "component 1 of a float");
        ExpectCode(el_animation_bind(anim, EL_CFG_NEON_RECT_ARC_START, &r0, -1, m, EL_COMPOSE_OVERRIDE), EL_ERROR_OUT_OF_RANGE, path, "component -1");
        ExpectCode(el_animation_bind(anim, EL_CFG_SPOTLIGHT_LAMP_POSITION, &r0, 2, m, EL_COMPOSE_OVERRIDE), EL_ERROR_OUT_OF_RANGE, path, "component 2 of a vec2");
        ExpectCode(el_animation_bind(anim, EL_CFG_SPOTLIGHT_LAMP_TINT, &r0, 3, m, EL_COMPOSE_OVERRIDE), EL_ERROR_OUT_OF_RANGE, path, "component 3 of a vec3");
        ExpectCode(el_animation_bind(anim, EL_CFG_NEON_RECT_STOP_COLOR, &r0, 4, m, EL_COMPOSE_OVERRIDE), EL_ERROR_OUT_OF_RANGE, path, "component 4 of a vec4");
        ExpectCode(el_animation_bind(anim, EL_CFG_NEON_RECT_ENABLE, &r0, 0, m, EL_COMPOSE_OVERRIDE), EL_ERROR_TYPE_MISMATCH, path, "a bool");
        ExpectCode(el_animation_bind(anim, EL_CFG_NEON_RECT_NUM_SAMPLES, &r0, 0, m, EL_COMPOSE_OVERRIDE), EL_ERROR_TYPE_MISMATCH, path, "an int");
        ExpectCode(el_animation_bind(anim, EL_CFG_NEON_RECT_OPAQUE_MODE, &r0, 0, m, EL_COMPOSE_OVERRIDE), EL_ERROR_TYPE_MISMATCH, path, "an enum");
        ExpectCode(el_animation_bind(anim, EL_CFG_NEON_RECT_ARC_ID, &r0, 0, m, EL_COMPOSE_OVERRIDE), EL_ERROR_TYPE_MISMATCH, path, "an arc id (a uint) is not a float");
        ExpectCode(el_animation_bind(anim, F, &r0, 0, m, 3), EL_ERROR_INVALID_PARAMETER, path, "mode 3");
        ExpectCode(el_animation_bind(anim, F, &r0, 0, m, -1), EL_ERROR_INVALID_PARAMETER, path, "mode -1");
        // A group is not field-bound; a single preset is (B5c: a recipe returns a
        // FieldBoundAnimation), so a host may bind one more channel to it.
        el_animation_handle_t group = el_animation_create(EL_ANIM_SHIMMER);
        ExpectCode(el_animation_bind(group, F, &r0, 0, m, EL_COMPOSE_OVERRIDE), EL_ERROR_INVALID_PARAMETER, path, "an animation that is not field-bound");
        el_animation_destroy(group);
        el_animation_handle_t preset = el_animation_create(EL_ANIM_BREATHING);
        ExpectCode(el_animation_bind(preset, F, &r0, 0, m, EL_COMPOSE_OVERRIDE), EL_SUCCESS, path, "a preset is field-bound");
        // I111: a recipe divides by its duration, so a duration of 0 is refused and the old one kept.
        ExpectCode(el_animation_set_duration(preset, 0.0f), EL_ERROR_INVALID_PARAMETER, path, "a recipe refuses duration 0");
        float keptDuration = 0.0f;
        ExpectCode(el_animation_get_duration(preset, &keptDuration), EL_SUCCESS, path, "duration is readable");
        Expect(keptDuration > 0.0f, path, "the refused duration left the old one in place");
        ExpectCode(el_animation_set_duration(preset, 3.0f), EL_SUCCESS, path, "a recipe takes a positive duration");
        el_animation_destroy(preset);
        el_animation_destroy(anim);

        // ADD and MULTIPLY through apply (no effect-wide collection: applied to the
        // value found): (base + 0.25) * 2 when applied in that order by one animation.
        const float base = 1.0f;
        ExpectCode(el_effect_set_f32(e, EL_CFG_NEON_RECT_INTENSITY, &r0, base), EL_SUCCESS, path, "intensity base");
        el_animation_handle_t mixed = el_animation_create_field_bound();
        el_modulator_handle_t quarter = Constant(0.25f);
        el_modulator_handle_t two = Constant(2.0f);
        mods.push_back(quarter);
        mods.push_back(two);
        ExpectCode(el_animation_bind(mixed, F, &r0, 0, quarter, EL_COMPOSE_ADD), EL_SUCCESS, path, "bind ADD");
        ExpectCode(el_animation_bind(mixed, F, &r0, 0, two, EL_COMPOSE_MULTIPLY), EL_SUCCESS, path, "bind MULTIPLY");
        el_animation_play(mixed);
        el_animation_update(mixed, 0.1f);
        el_animation_apply(mixed, e);
        float got = 0;
        el_effect_get_f32(e, F, &r0, &got);
        Expect(got == (base + 0.25f) * 2.0f, path, "ADD then MULTIPLY: (v + 0.25) * 2");
        el_animation_destroy(mixed);

        // RESTORE through apply (a persistent staging config): the stop restores the
        // captured value once; a later edit to staging is then left alone.
        ExpectCode(el_effect_set_f32(e, EL_CFG_NEON_RECT_INTENSITY, &r0, 1.0f), EL_SUCCESS, path, "restore base");
        el_animation_handle_t restoring = el_animation_create_field_bound();
        el_modulator_handle_t quarterAgain = Constant(0.25f);
        mods.push_back(quarterAgain);
        ExpectCode(el_animation_bind(restoring, F, &r0, 0, quarterAgain, EL_COMPOSE_OVERRIDE), EL_SUCCESS, path, "bind RESTORE channel");
        ExpectCode(el_animation_set_end_action(restoring, EL_END_ACTION_RESTORE), EL_SUCCESS, path, "set RESTORE");
        ExpectCode(el_animation_capture_baseline(restoring, e), EL_SUCCESS, path, "capture baseline");
        el_animation_play(restoring);
        el_animation_update(restoring, 0.1f);
        el_animation_apply(restoring, e);
        el_effect_get_f32(e, F, &r0, &got);
        Expect(got == 0.25f, path, "playing writes the modulator value");
        el_animation_stop(restoring);
        el_animation_apply(restoring, e);
        el_effect_get_f32(e, F, &r0, &got);
        Expect(got == 1.0f, path, "the first apply after the stop restores the baseline");
        el_effect_set_f32(e, EL_CFG_NEON_RECT_INTENSITY, &r0, 0.5f);
        el_animation_apply(restoring, e);
        el_effect_get_f32(e, F, &r0, &got);
        Expect(got == 0.5f, path, "a later edit to staging survives further applies");
        el_animation_destroy(restoring);
        for (el_modulator_handle_t mod : mods)
        {
            el_modulator_destroy(mod);
        }
        el_effect_destroy(e);
    }

    void CheckCallLevel(el_effect_handle_t e)
    {
        std::printf("call level\n");
        float f = 0;
        ExpectCode(el_effect_set_f32(nullptr, EL_CFG_NEON_RESOLUTION_SCALE, nullptr, 0.5f), EL_ERROR_INVALID_HANDLE, "call", "null effect set");
        ExpectCode(el_effect_get_f32(nullptr, EL_CFG_NEON_RESOLUTION_SCALE, nullptr, &f), EL_ERROR_INVALID_HANDLE, "call", "null effect get");
        // Rendering needs GL, so only the refusals that come before any GL
        // call are checked here: the handle and the initialised state. The
        // rectangle refusals (non-positive size, negative origin) sit behind
        // the init check, and the success path draws; both need an initialised
        // effect and so a GL context, which this tool does not have, and NO
        // existing tool covers them: neon-scale-check host calls the C++
        // Render(fbo, origin, size), not the C export.
        ExpectCode(el_effect_render_to(nullptr, 0, 0, 0, 64, 64), EL_ERROR_INVALID_HANDLE, "call", "render_to on a null effect");
        ExpectCode(el_effect_render_to(e, 0, 0, 0, 64, 64), EL_ERROR_INVALID_HANDLE, "call", "render_to before init");
        ExpectCode(el_effect_set_f32(e, -1, nullptr, 0.5f), EL_ERROR_INVALID_PARAMETER, "call", "negative field id");
        ExpectCode(el_effect_set_f32(e, 65536, nullptr, 0.5f), EL_ERROR_INVALID_PARAMETER, "call", "id past 16 bits");
        ExpectCode(el_effect_set_f32(e, 9999, nullptr, 0.5f), EL_ERROR_INVALID_PARAMETER, "call", "an id that names nothing");
        ExpectCode(el_effect_get_f32(e, 9999, nullptr, &f), EL_ERROR_INVALID_PARAMETER, "call", "an unknown id, get");
        int32_t count = 0;
        Expect(el_field_count(&count) == EL_SUCCESS && count > 0, "call", "field count");
        ExpectCode(el_field_count(nullptr), EL_ERROR_INVALID_PARAMETER, "call", "null count");
        const char *name = "sentinel";
        ExpectCode(el_field_enum_name(9999, 0, &name), EL_ERROR_INVALID_PARAMETER, "call", "enum name of an unknown field");
        ExpectCode(el_field_enum_name(-1, 0, &name), EL_ERROR_INVALID_PARAMETER, "call", "enum name of a negative field");
        Expect(std::strcmp(name, "sentinel") == 0, "call", "enum name refusals leave the output untouched");
    }
}

// The library ships no glad: libedge-lighting-c leaves glad's glad_gl* pointers
// undefined and dyld binds them to the HOST's copy when it loads. A real host
// pulls glad.o in by calling gladLoadGLLoader; this check makes no GL call, but
// it has to hold the same object, or the dylib does not load ("symbol not found
// in flat namespace '_glad_glActiveTexture'"). Referencing the loader is enough.
extern "C" int gladLoadGL(void);
__attribute__((used)) static int (*volatile gKeepGladLinked)(void) = &gladLoadGL;

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "-v") == 0 || std::strcmp(argv[i], "--verbose") == 0)
        {
            gVerbose = true;
        }
    }

    // No el_effect_init*: the staging calls touch no GL (see el-field.h).
    el_effect_handle_t effect = el_effect_create();
    if (!effect)
    {
        std::printf("FAIL: el_effect_create\n");
        return 1;
    }
    if (!Populate(effect))
    {
        std::printf("FAIL: could not grow the collections to %d\n", GROWN);
        el_effect_destroy(effect);
        return 1;
    }

    int32_t count = 0;
    if (el_field_count(&count) != EL_SUCCESS)
    {
        std::printf("FAIL: el_field_count\n");
        return 1;
    }
    std::printf("fields (%d)\n", count);
    for (int32_t i = 0; i < count; ++i)
    {
        int32_t field;
        if (el_field_at(i, &field) != EL_SUCCESS)
        {
            Expect(false, "index " + std::to_string(i), "el_field_at succeeds");
            continue;
        }
        CheckField(effect, field);
    }
    CheckCallLevel(effect);
    CheckCollections(effect);
    CheckGrownStops(effect);
    CheckEraseAndFind(effect);
    CheckAnimationBind();
    CheckAnimationFollowsLight();
    el_effect_destroy(effect);

    std::printf("capi-check: %d checks, %d failures\n", gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
