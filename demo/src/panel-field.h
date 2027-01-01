#ifndef _EDGE_LIGHTING_DEMO_PANEL_FIELD_H_
#define _EDGE_LIGHTING_DEMO_PANEL_FIELD_H_

// The plain model a table-driven panel is drawn from. It mirrors the library's
// field table (FieldDescriptor) with this directory's own types, so the panel
// includes no library header: a backend (config-field-backend) fills these from
// the field table. The split dates from when a C ABI demo shared the panel; it
// stays because it keeps the ImGui code apart from the library's types. The numeric
// values of the enums are the table's (a backend casts), nothing here depends
// on them beyond that.

#include <cstdint>
#include <string>
#include <vector>

namespace DemoCommon
{
    typedef enum class PanelType
    {
        BOOL = 0,
        INT = 1,
        UINT = 2,
        FLOAT = 3,
        VEC2 = 4,
        VEC3 = 5,
        VEC4 = 6,
        ENUM = 7
    } PanelType;

    typedef enum class PanelHint
    {
        NONE = 0,
        COLOR = 1,
        COLOR_HDR = 2,
        APP_POSITION = 3
    } PanelHint;

    typedef enum class PanelCollectionId
    {
        NONE = 0,
        NEON_RECTS = 1,
        ARCS = 2,
        SEGMENTS = 3,
        RECT_STOPS = 4,
        ARC_STOPS = 5,
        SEGMENT_STOPS = 6,
        LAMPS = 7,
        SHAPES = 8
    } PanelCollectionId;

    /// The indices that address a field inside its collections; the ones its
    /// collection does not use are ignored by the backend.
    typedef struct PanelIndex
    {
        int rect = 0;
        int item = 0;
        int stop = 0;
    } PanelIndex;

    /// One leaf of the Config as the panel sees it.
    typedef struct PanelField
    {
        int id = 0; ///< The table's field id (FieldId)
        std::string path;
        PanelType type = PanelType::FLOAT;
        PanelCollectionId collection = PanelCollectionId::NONE;
        double min = 0.0;
        double max = 0.0;
        double softMin = 0.0;
        double softMax = 0.0;
        int enumCount = 0;
        std::vector<std::string> enumNames;
        bool readOnly = false;
        PanelHint hint = PanelHint::NONE;
        std::string help;
    } PanelField;

    /// One collection (vector) of the Config.
    typedef struct PanelCollection
    {
        PanelCollectionId id = PanelCollectionId::NONE;
        int cap = 0;
        bool usesRect = false;
        bool usesItem = false;
    } PanelCollection;

    /// A value read or written by field type: BOOL in @c b, INT / UINT / ENUM in
    /// @c i, FLOAT in f[0], VEC2 / VEC3 / VEC4 in f[0..1] / f[0..2] / f[0..3].
    typedef struct FieldValue
    {
        bool b = false;
        int i = 0;
        float f[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    } FieldValue;

    /// Number of components of a VEC type, 1 for a FLOAT.
    inline int ComponentCount(PanelType type)
    {
        switch (type)
        {
        case PanelType::VEC2:
        {
            return 2;
        }
        case PanelType::VEC3:
        {
            return 3;
        }
        case PanelType::VEC4:
        {
            return 4;
        }
        default:
        {
            return 1;
        }
        }
    }

    /// The table's field ids the shared compound tools address by number (the
    /// demo static_asserts each against FieldId).
    namespace PanelFieldId
    {
        constexpr int NEON_ENABLE = 0;
        constexpr int SHAPE_ID = 50;
        constexpr int SHAPE_ENABLE = 51;
        constexpr int SHAPE_GEOMETRY_WIDTH = 52;
        constexpr int SHAPE_GEOMETRY_HEIGHT = 53;
        constexpr int SHAPE_GEOMETRY_POSITION = 54;
        constexpr int SHAPE_GEOMETRY_CORNER_RADIUS = 55;
        constexpr int SHAPE_GLOW_SIDE = 57;
        constexpr int RECT_SHAPE_ID = 132;
        constexpr int RECT_ENABLE = 105;
        constexpr int RECT_OPAQUE_MODE = 108;
        constexpr int RECT_STOP_POSITION = 200;
        constexpr int ARC_LENGTH = 301;
        constexpr int ARC_STOP_POSITION = 304;
        constexpr int SEGMENT_POSITION = 400;
        constexpr int SEGMENT_LENGTH = 401;
        constexpr int SEGMENT_BOOST = 402;
        constexpr int SEGMENT_STOP_POSITION = 404;
        constexpr int RECT_INSIDE_CUTOFF_ENABLE = 123;
        constexpr int RECT_OUTSIDE_CUTOFF_ENABLE = 126;
        constexpr int DEBUG_ENABLE = 600;
        constexpr int DEBUG_SHOW_WIREFRAME = 603;
        constexpr int DEBUG_SHARED_BUFFER_INSET_SIZE = 606;
        constexpr int DEBUG_OPAQUE_ONLY = 607;
        constexpr int DEBUG_SHAPE = 608;
        constexpr int DEBUG_RECT = 609;
        constexpr int DROPLETS_ENABLE = 700;
        constexpr int DROPLETS_FOLLOW_SHAPE = 707;
        constexpr int LENS_FLARE_ENABLE = 800;
        constexpr int LENS_FLARE_FOLLOW_SHAPE = 816;
        constexpr int SPOTLIGHT_ENABLE = 900;
        constexpr int SPOTLIGHT_RESOLUTION_SCALE = 901;
        constexpr int SPOTLIGHT_CLIP_FOLLOWS_SHAPE = 902;
        constexpr int SPOTLIGHT_CLIP_SHAPE = 903;
        constexpr int CLIP_AREA_POSITION = 910;
        constexpr int CLIP_AREA_WIDTH = 911;
        constexpr int CLIP_AREA_HEIGHT = 912;
        constexpr int CLIP_AREA_CORNER_RADIUS = 913;
        constexpr int CLIP_AREA_MODE = 915;
        constexpr int LAMP_POSITION = 920;
        constexpr int LAMP_ANGLE = 921;
        constexpr int LAMP_INTENSITY = 927;
        constexpr int LAMP_TINT = 931;
        constexpr int LAMP_ENABLE = 932;
        constexpr int LAMP_CLIPPED = 933;
    } // namespace PanelFieldId
} // namespace DemoCommon

#endif // _EDGE_LIGHTING_DEMO_PANEL_FIELD_H_
