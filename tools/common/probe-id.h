#ifndef _EDGE_LIGHTING_TOOLS_PROBE_ID_H_
#define _EDGE_LIGHTING_TOOLS_PROBE_ID_H_

#include "renderer/renderer-registry.h"
#include <string>

namespace ToolsCommon
{
    /// A fresh registry id for an ad-hoc probe renderer added by pointer: the
    /// effect refuses a renderer whose id is not registered, and two probes in
    /// one effect need two ids. Each call allocates a new name.
    inline EdgeLighting::RendererId NewProbeId()
    {
        static unsigned counter = 0;
        return EdgeLighting::RendererRegistry::Instance().AllocateId("probe-" + std::to_string(counter++));
    }
} // namespace ToolsCommon

#endif // _EDGE_LIGHTING_TOOLS_PROBE_ID_H_
