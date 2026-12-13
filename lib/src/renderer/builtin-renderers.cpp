#include "renderer/builtin-renderers.h"
#include "renderer/renderer-registry.h"
#include "renderer/neon-renderer.h"
#include "renderer/droplets-renderer.h"
#include "renderer/lens-flare-renderer.h"
#include "renderer/spotlight-renderer.h"
#include "renderer/debug-renderer.h"

namespace EdgeLighting
{

    // The ONE file that names the concrete renderer classes. The order here is
    // the default compositing order, bottom first: the debug overlays go last
    // because they annotate the layers under them. A new built-in layer is one
    // line here (plus its own files, the CMake source list and its
    // RendererLayer enumerator) - and, only if C hosts need a flag for it, a
    // constant in lib/capi/el-types.h.
    void RegisterBuiltinRenderers(RendererRegistry &registry)
    {
        registry.RegisterBuiltin(RendererLayer::NEON, "neon",
                                 [] { return std::make_shared<NeonRenderer>(); });
        registry.RegisterBuiltin(RendererLayer::DROPLETS, "droplets",
                                 [] { return std::make_shared<DropletsRenderer>(); });
        registry.RegisterBuiltin(RendererLayer::LENS_FLARE, "lens-flare",
                                 [] { return std::make_shared<LensFlareRenderer>(); });
        registry.RegisterBuiltin(RendererLayer::SPOTLIGHT, "spotlight",
                                 [] { return std::make_shared<SpotlightRenderer>(); });
        registry.RegisterBuiltin(RendererLayer::DEBUG, "debug",
                                 [] { return std::make_shared<DebugRenderer>(); });
    }

} // namespace EdgeLighting
