#ifndef _EDGE_LIGHTING_DEMO_PANEL_HOOKS_H_
#define _EDGE_LIGHTING_DEMO_PANEL_HOOKS_H_

#include "field-panel.h"

#include <functional>

namespace DemoCommon
{
    /// The demos' Add seeds and trap notes for a FieldPanel, one table for both:
    ///
    ///  - Add seeds: the library's default element draws nothing useful (a
    ///    segment has boost 0, a lamp sits at the origin), so a new segment gets
    ///    boost 4, a new arc a quarter of the perimeter, a new lamp a place above
    ///    the target rect pointing down, and a new colour stop a step past the
    ///    one before it (0.1 on the base gradient, 0.25 on an arc's or a segment's).
    ///  - Notes: Opaque Only needs an opaque mode, the overlays need a lit neon,
    ///    and a lamp's tint can be reset to white.
    ///  - Order: the shapes first, then the renderers together.
    ///
    /// @p targetRect names the neon rect those read (the C++ demo's target).
    void InstallPanelHooks(FieldPanel &panel, const std::function<int()> &targetRect);
} // namespace DemoCommon

#endif // _EDGE_LIGHTING_DEMO_PANEL_HOOKS_H_
