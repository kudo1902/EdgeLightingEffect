#ifndef _EDGE_LIGHTING_DEMO_COMMON_SPOTLIGHT_TOOLS_H_
#define _EDGE_LIGHTING_DEMO_COMMON_SPOTLIGHT_TOOLS_H_

#include "field-backend.h"

namespace DemoCommon
{
    /// The spotlight's hand-written compound tools, which are not a field each:
    /// "Copy shape to clip area" (copy the shape the neon rect @p rect is
    /// drawn on into the clip area once; the clip follows a shape only with
    /// SpotlightConfig::clipFollowsShape) and the two traps the layer has that a
    /// generic widget cannot say - a clipped lamp holds the resolution scale at
    /// 1.0, and a zero-size KEEP_INSIDE area keeps nothing.
    void DrawSpotlightTools(FieldBackend &backend, int rect);
} // namespace DemoCommon

#endif // _EDGE_LIGHTING_DEMO_COMMON_SPOTLIGHT_TOOLS_H_
