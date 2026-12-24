// EdgeLightingEffect: the renderer stack - adding renderers by pointer or id,
// their order, and the host-selectable layer order (C2).

#include "core/edge-lighting.h"
#include "core/dispatch-scope.h"
#include "renderer/renderer-registry.h"
#include "util/log-util.h"
#include <algorithm> // std::find / find_if - the renderer- and layer-order checks

namespace EdgeLighting
{

    bool EdgeLightingEffect::AddRenderer(std::shared_ptr<BaseRenderer> renderer)
    {
        if (!renderer)
        {
            return false;
        }
        if (refuseWhileDispatching("AddRenderer"))
        {
            return false;
        }
        if (mContextLost)
        {
            LOG_E("EdgeLightingEffect: AddRenderer refused - the GL context is lost; call OnContextRestored first.");
            return false;
        }
        healIfStale();
        // One renderer belongs to one effect: a second would replace its
        // registry and the two effects would overwrite each other's config in
        // it (I121). The registry is set by the effect alone, so its presence
        // is the membership.
        if (renderer->GetSharedBufferRegistry())
        {
            LOG_E("EdgeLightingEffect: renderer id 0x%x already belongs to an effect - not added.",
                  static_cast<unsigned>(renderer->GetRendererId()));
            return false;
        }

        // The layer-order calls address a renderer by its id and treat the
        // stack as a PERMUTATION of the ids, which only holds if every id is
        // registered and appears once per effect. (Before the registry a
        // CUSTOM renderer was exempt from both and kept its slot by special
        // case; now it has an id like any other.) So an unregistered or
        // repeated id is refused here rather than corrupting a later reorder.
        const RendererId id = renderer->GetRendererId();
        if (!RendererRegistry::Instance().IsKnown(id))
        {
            LOG_E("EdgeLightingEffect: renderer id 0x%x is not registered (a probe needs "
                  "RendererRegistry::AllocateId) - not added.",
                  static_cast<unsigned>(id));
            return false;
        }
        for (const auto &held : mRenderers)
        {
            if (held->GetRendererId() == id)
            {
                LOG_E("EdgeLightingEffect: renderer id 0x%x is already registered - not added.",
                      static_cast<unsigned>(id));
                return false;
            }
        }

        // The renderer's Initialize and OnConfigChanged are callbacks too.
        DispatchScope dispatch(mDispatchDepth);

        // The shared buffers first, so the renderer holds them from its
        // Initialize on: a producer publishes into them, a reader reads them.
        renderer->setSharedBufferRegistry(mSharedBufferRegistry);

        // Registering after Initialize used to leave the renderer with no
        // shaders: Initialize walks the list exactly once, so nothing would
        // ever compile them, and the renderer's Render then drew with program
        // 0 every frame. Initialise it here instead, and drop it if that fails
        // - the same contract Initialize applies to the batch.
        if (mInitialized && !renderer->Initialize())
        {
            mFailedLayers.push_back(id);
            LOG_E("EdgeLightingEffect: renderer registered after Initialize failed "
                  "to initialize - not added.");
            renderer->setSharedBufferRegistry(nullptr);
            return false;
        }

        mRenderers.push_back(renderer);
        // Hand over the current composited config, not the base: a renderer
        // joining mid-animation should see what every other renderer sees.
        // Renderers gate their own rebuilds on shader validity, so this is also
        // safe on the pre-Initialize path where nothing is compiled yet.
        renderer->OnConfigChanged(mActiveConfig);
        return true;
    }

    const std::vector<std::shared_ptr<BaseRenderer>> &EdgeLightingEffect::GetRenderers() const
    {
        return mRenderers;
    }

    bool EdgeLightingEffect::SetRendererOrder(const std::vector<std::shared_ptr<BaseRenderer>> &order)
    {
        if (refuseWhileDispatching("SetRendererOrder"))
        {
            return false;
        }
        // A permutation check by identity. Quadratic, but over a handful of
        // layers, and only when a host asks for a new order - never per frame.
        // Equal sizes plus "every entry is registered and appears once" is
        // enough: n distinct members of an n-element set are all of it.
        if (order.size() != mRenderers.size())
        {
            LOG_E("EdgeLightingEffect: SetRendererOrder given %zu renderers, %zu registered - "
                  "order unchanged.",
                  order.size(), mRenderers.size());
            return false;
        }
        for (size_t i = 0; i < order.size(); i++)
        {
            const bool registered =
                std::find(mRenderers.begin(), mRenderers.end(), order[i]) != mRenderers.end();
            const bool repeated =
                std::find(order.begin(), order.begin() + i, order[i]) != order.begin() + i;
            if (!registered || repeated)
            {
                LOG_E("EdgeLightingEffect: SetRendererOrder entry %zu is %s - order unchanged.",
                      i, registered ? "a duplicate" : "not a registered renderer");
                return false;
            }
        }
        mRenderers = order;
        return true;
    }

    std::vector<RendererId> EdgeLightingEffect::GetDefaultLayerOrder()
    {
        return RendererRegistry::Instance().GetDefaultOrder();
    }

    bool EdgeLightingEffect::IsValidLayerList(const std::vector<RendererId> &order)
    {
        const RendererRegistry &registry = RendererRegistry::Instance();
        for (size_t i = 0; i < order.size(); i++)
        {
            if (!registry.IsKnown(order[i]))
            {
                LOG_E("EdgeLightingEffect: layer entry %zu (0x%x) names no renderer.",
                      i, static_cast<unsigned>(order[i]));
                return false;
            }
            if (std::find(order.begin(), order.begin() + i, order[i]) != order.begin() + i)
            {
                LOG_E("EdgeLightingEffect: layer entry %zu (0x%x) is repeated.",
                      i, static_cast<unsigned>(order[i]));
                return false;
            }
        }
        return true;
    }

    bool EdgeLightingEffect::AddRenderer(RendererId id)
    {
        if (refuseWhileDispatching("AddRenderer"))
        {
            return false;
        }
        // Before the renderer is constructed (a construction makes no GL call, but the effect is inert while lost).
        if (mContextLost)
        {
            LOG_E("EdgeLightingEffect: AddRenderer refused - the GL context is lost; call OnContextRestored first.");
            return false;
        }
        healIfStale();
        std::shared_ptr<BaseRenderer> renderer = RendererRegistry::Instance().Create(id);
        if (!renderer)
        {
            LOG_E("EdgeLightingEffect: 0x%x names no creatable renderer - not added.",
                  static_cast<unsigned>(id));
            return false;
        }
        if (renderer->GetRendererId() != id)
        {
            LOG_E("EdgeLightingEffect: the renderer made for 0x%x reports id 0x%x - not added.",
                  static_cast<unsigned>(id), static_cast<unsigned>(renderer->GetRendererId()));
            return false;
        }
        // AddRenderer(ptr) drops a duplicate and a late registration that
        // fails to initialise.
        return AddRenderer(renderer);
    }

    std::vector<RendererId> EdgeLightingEffect::GetLayerOrder() const
    {
        std::vector<RendererId> order;
        order.reserve(mRenderers.size());
        for (const auto &renderer : mRenderers)
        {
            order.push_back(renderer->GetRendererId());
        }
        return order;
    }

    bool EdgeLightingEffect::SetLayerOrder(const std::vector<RendererId> &order)
    {
        if (refuseWhileDispatching("SetLayerOrder"))
        {
            return false;
        }
        if (!IsValidLayerList(order))
        {
            return false;
        }
        std::vector<std::shared_ptr<BaseRenderer>> renderers;
        renderers.reserve(order.size());
        for (RendererId want : order)
        {
            auto it = std::find_if(mRenderers.begin(), mRenderers.end(),
                                   [want](const std::shared_ptr<BaseRenderer> &renderer)
                                   {
                                       return renderer->GetRendererId() == want;
                                   });
            if (it == mRenderers.end())
            {
                LOG_E("EdgeLightingEffect: renderer 0x%x is not registered here - order unchanged.",
                      static_cast<unsigned>(want));
                return false;
            }
            renderers.push_back(*it);
        }
        // SetRendererOrder checks the size, so a list that leaves one out is
        // refused there.
        return SetRendererOrder(renderers);
    }

} // namespace EdgeLighting
