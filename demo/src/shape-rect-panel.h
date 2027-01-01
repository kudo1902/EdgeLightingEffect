#ifndef _EDGE_LIGHTING_DEMO_SHAPE_RECT_PANEL_H_
#define _EDGE_LIGHTING_DEMO_SHAPE_RECT_PANEL_H_

#include "field-panel.h"

namespace DemoCommon
{
    /// Make @p panel present shapes and rects by name: titles that say who is
    /// on what, a list of names wherever a field refers to a shape or a rect,
    /// who uses each shape, and buttons from one to the other. @p panel must
    /// outlive its hooks at the same address (they reveal elements in it).
    void InstallShapeRectHooks(FieldPanel &panel);

    /// The "Overview" section of "Shapes and rects": every shape with the rects drawn on it.
    /// Picks the rect the hand-written tools act on (@p targetRect) and jumps
    /// to a shape or a rect in @p panel.
    void DrawShapeRectMap(FieldBackend &backend, FieldPanel &panel, int &targetRect);
} // namespace DemoCommon

#endif // _EDGE_LIGHTING_DEMO_SHAPE_RECT_PANEL_H_
