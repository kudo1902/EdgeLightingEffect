// EdgeLightingEffect: context loss (D6) - telling renderers, rebuilding them,
// and healing an effect that was not told.

#include "core/edge-lighting.h"
#include "core/dispatch-scope.h"
#include "gl/gl-state.h"
#include "util/log-util.h"

namespace EdgeLighting
{

    void EdgeLightingEffect::OnContextLost()
    {
        if (refuseWhileDispatching("OnContextLost"))
        {
            return;
        }
        // First, so everything below - and every destructor from here on - sees
        // every library name as stale and can make no GL call with one.
        GLContext::Lost();
        mSeenGeneration = GLContext::Generation();
        loseRenderers();
    }

    void EdgeLightingEffect::loseRenderers()
    {
        mContextLost = true;
        mLostRefusalLogged = false;
        DispatchScope dispatch(mDispatchDepth);
        for (auto &renderer : mRenderers)
        {
            renderer->OnContextLost();
        }
        // The cache describes the lost context's state; the new one starts
        // from its own defaults and the next Render reads or sets it all.
        mGLState->Forget();
    }

    bool EdgeLightingEffect::OnContextRestored()
    {
        if (refuseWhileDispatching("OnContextRestored"))
        {
            return false;
        }
        if (!mContextLost)
        {
            LOG_W("EdgeLightingEffect: OnContextRestored without OnContextLost - nothing to restore.");
            return true;
        }
        return restoreRenderers();
    }

    bool EdgeLightingEffect::restoreRenderers()
    {
        mContextLost = false;
        mFailedLayers.clear();
        bool allOk = true;
        DispatchScope dispatch(mDispatchDepth);
        // An effect that was never initialised has made no GL object and owes
        // none: its renderers are initialised by Initialize, not here.
        for (auto it = mRenderers.begin(); mInitialized && it != mRenderers.end();)
        {
            if (!(*it)->OnContextRestored())
            {
                mFailedLayers.push_back((*it)->GetRendererId());
                LOG_E("EdgeLightingEffect: a renderer failed to restore its GL objects - removing it.");
                (*it)->setSharedBufferRegistry(nullptr);
                it = mRenderers.erase(it);
                allOk = false;
            }
            else
            {
                ++it;
            }
        }
        // The latest config, including whatever was set while lost (the
        // renderers were not told then), so every renderer's rebuild gates run
        // on state the new context has none of: uploads of LUTs, blocks and
        // meshes.
        for (auto &renderer : mRenderers)
        {
            renderer->OnConfigChanged(mActiveConfig);
        }
        mSeenGeneration = GLContext::Generation();
        return allOk;
    }

    void EdgeLightingEffect::healIfStale()
    {
        if (mContextLost || mSeenGeneration == GLContext::Generation())
        {
            return;
        }
        if (!mInitialized)
        {
            // Nothing built, nothing to rebuild; the renderers' wrappers
            // regenerate on first use.
            mSeenGeneration = GLContext::Generation();
            return;
        }
        LOG_W("EdgeLightingEffect: the GL context generation moved without OnContextLost - rebuilding "
              "(another effect was told of a loss; tell every effect).");
        loseRenderers();
        restoreRenderers();
    }

} // namespace EdgeLighting
