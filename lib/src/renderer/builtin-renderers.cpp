#include "renderer/builtin-renderers.h"
#include "renderer/renderer-registry.h"
#include "renderer/neon-renderer.h"
#include "renderer/droplets-renderer.h"
#include "renderer/lens-flare-renderer.h"
#include "renderer/spotlight-renderer.h"
#include "renderer/debug-renderer.h"
#include "util/log-util.h"
#include <utility>

namespace EdgeLighting
{

    // The ONE file that names the concrete renderer classes. The order here is
    // the default compositing order, bottom first: the debug overlays go last
    // because they annotate the layers under them. A new built-in layer is one
    // line here (plus its own files, the CMake source list and its
    // RendererLayer enumerator) - and, only if C hosts need a flag for it, a
    // constant in lib/capi/el-types.h.
    namespace
    {
        /// A refused built-in (a duplicate id or name written into the table
        /// by mistake) would silently leave a layer out of every default
        /// stack, so it is logged loudly with the entry's name.
        void AddBuiltin(RendererRegistry &registry, RendererLayer layer, const char *name,
                        RendererRegistry::Factory factory)
        {
            if (!registry.RegisterBuiltin(layer, name, std::move(factory)))
            {
                LOG_E("RegisterBuiltinRenderers: '%s' was refused - check the table for a duplicate.", name);
            }
        }
    } // namespace

    void RegisterBuiltinRenderers(RendererRegistry &registry)
    {
        AddBuiltin(registry, RendererLayer::NEON, "neon",
                   [] { return std::make_shared<NeonRenderer>(); });
        AddBuiltin(registry, RendererLayer::DROPLETS, "droplets",
                   [] { return std::make_shared<DropletsRenderer>(); });
        AddBuiltin(registry, RendererLayer::LENS_FLARE, "lens-flare",
                   [] { return std::make_shared<LensFlareRenderer>(); });
        AddBuiltin(registry, RendererLayer::SPOTLIGHT, "spotlight",
                   [] { return std::make_shared<SpotlightRenderer>(); });
        AddBuiltin(registry, RendererLayer::DEBUG, "debug",
                   [] { return std::make_shared<DebugRenderer>(); });
    }

} // namespace EdgeLighting
