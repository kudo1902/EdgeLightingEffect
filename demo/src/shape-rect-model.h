#ifndef _EDGE_LIGHTING_DEMO_SHAPE_RECT_MODEL_H_
#define _EDGE_LIGHTING_DEMO_SHAPE_RECT_MODEL_H_

#include "field-backend.h"

#include <string>
#include <vector>

// What the panel says about shapes and rects: their names, and who uses which
// shape. A shape is named by its ID ("Shape 2"), the number every reference to
// it holds, never by its slot in the list; a rect has no id and is named by its
// index ("Rect 0"), which is also what debug.rect holds. No ImGui here.

namespace DemoCommon
{
    /// A field that names a shape by id, and what the panel calls it.
    typedef struct ShapeReference
    {
        int fieldId = 0;
        const char *label = "";      ///< The widget's label
        const char *user = nullptr;  ///< Who follows the shape; nullptr for a rect, which names itself
        int enableId = -1;           ///< The switch the user needs on to draw
        int secondEnableId = -1;     ///< A second one, or -1
    } ShapeReference;

    /// Every field that names a shape. One missing here is still drawn, as the
    /// plain number the field table makes of it.
    const std::vector<ShapeReference> &GetShapeReferences();

    /// One follower of a shape.
    typedef struct ShapeUse
    {
        int rect = -1;     ///< The rect's index, or -1 for a layer
        std::string name;  ///< "Rect 0", "Droplets"
        bool isOn = false; ///< Its own switches are on (the shape's enable is not asked)
    } ShapeUse;

    /// "Shape 2", for the shape at @p slot of the list.
    std::string GetShapeName(FieldBackend &backend, int slot);
    /// "Shape 2 - 960 x 540", with "(off)" when the shape is disabled.
    std::string GetShapeLabel(FieldBackend &backend, int slot);
    /// "Rect 0".
    std::string GetRectName(int rect);
    /// "Rect 0 - on Shape 2", with "(off)" when the rect is disabled.
    std::string GetRectLabel(FieldBackend &backend, int rect);

    /// Everything that follows the shape at @p slot: rects first, then layers.
    /// A reference of 0 or to a missing id counts for the first shape, as the
    /// library resolves it.
    std::vector<ShapeUse> GetShapeUses(FieldBackend &backend, int slot);

    /// The rect the debug strip and dots annotate: debug.rect clamped to the
    /// list as the library clamps it, or -1 when there is no rect.
    int GetAnnotatedRect(FieldBackend &backend);
} // namespace DemoCommon

#endif // _EDGE_LIGHTING_DEMO_SHAPE_RECT_MODEL_H_
