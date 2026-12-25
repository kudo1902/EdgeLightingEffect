#ifndef _EDGE_LIGHTING_BUILTIN_RENDERERS_H_
#define _EDGE_LIGHTING_BUILTIN_RENDERERS_H_

namespace EdgeLighting
{

    class RendererRegistry;

    /// Registers the library's own renderers, in the default compositing
    /// order. Called once by @ref RendererRegistry::Instance.
    void RegisterBuiltinRenderers(RendererRegistry &registry);

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_BUILTIN_RENDERERS_H_
