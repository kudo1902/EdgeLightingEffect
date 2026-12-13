#include "core/edge-lighting.h"
#include "animation/animation-manager.h"
#include "renderer/renderer-registry.h"
#include "util/log-util.h"
#include "util/gl-utils.h"
#include "gl/framebuffer.h"
#include <utility>   // std::swap - refreshActiveConfig swaps the composite scratch
#include <algorithm> // std::find / find_if - the renderer- and layer-order checks

namespace EdgeLighting
{

    EdgeLightingEffect::EdgeLightingEffect()
        : mAnimationManager(std::make_unique<AnimationManager>()),
          mSharedBufferRegistry(std::make_shared<SharedBufferRegistry>())
    {
    }

    EdgeLightingEffect::~EdgeLightingEffect() = default;

    bool EdgeLightingEffect::Initialize()
    {
        GLUtils::LogExtensions();
        GLUtils::LogCaps();

        bool allOk = true;
        for (auto it = mRenderers.begin(); it != mRenderers.end();)
        {
            if (!(*it)->Initialize())
            {
                LOG_E("EdgeLightingEffect: a renderer failed to initialize - removing it.");
                it = mRenderers.erase(it);
                allOk = false;
            }
            else
            {
                ++it;
            }
        }
        // From here on AddRenderer has to initialise what it is handed - this
        // loop is not coming round again for it.
        mInitialized = true;
        return allOk;
    }

    void EdgeLightingEffect::Update(float deltaTime)
    {
        mAnimationManager->Update(mClock.Update(deltaTime));
        refreshActiveConfig();

        // One context for every renderer. No target yet at update time, so
        // those fields stay zero; Render's context carries the same step.
        mLastDeltaTime = deltaTime;
        FrameContext ctx;
        ctx.deltaTime = deltaTime;
        ctx.clockTime = mClock.GetTime();
        for (auto &renderer : mRenderers)
        {
            renderer->Update(ctx);
        }
    }

    void EdgeLightingEffect::Render(int viewportWidth, int viewportHeight)
    {
        // The one query of the bound framebuffer per frame, for a host that
        // draws into whatever is bound with the effect at the target's origin.
        // A host that knows its target says so with the overload below and no
        // query is made.
        Render(Framebuffer::GetBoundId(), glm::ivec2(0), glm::ivec2(viewportWidth, viewportHeight));
    }

    void EdgeLightingEffect::Render(uint32_t targetFbo, const glm::ivec2 &origin, const glm::ivec2 &size)
    {
        FrameContext ctx;
        ctx.targetFbo = targetFbo;
        ctx.viewportOrigin = origin;
        ctx.viewportSize = size;
        ctx.deltaTime = mLastDeltaTime;
        ctx.clockTime = mClock.GetTime();
        // The context is the single source of truth for where the frame goes,
        // so the effect binds it rather than relying on a precondition a host
        // can get wrong; every pass then restores exactly this.
        RestoreTarget(ctx);
        // Two phases: every layer's offscreen work first, then every layer's
        // composite. A layer that reads another's shared image (SharedBufferRegistry)
        // then sees this frame's wherever it sits in the order, and the
        // caller's target is drawn in one unbroken run - see
        // BaseRenderer::RenderOffscreen.
        for (auto &renderer : mRenderers)
        {
            renderer->RenderOffscreen(ctx);
        }
        for (auto &renderer : mRenderers)
        {
            renderer->Render(ctx);
        }
    }

    void EdgeLightingEffect::SetConfig(const Config &config)
    {
        if (config == mBaseConfig)
        {
            return;
        }
        mBaseConfig = config;
        refreshActiveConfig();
    }

    const Config &EdgeLightingEffect::GetConfig() const { return mBaseConfig; }
    const Config &EdgeLightingEffect::GetActiveConfig() const { return mActiveConfig; }

    void EdgeLightingEffect::Attach(const AnimationPtr &a) { mAnimationManager->Attach(a); }
    bool EdgeLightingEffect::Detach(const AnimationPtr &a) { return mAnimationManager->Detach(a); }
    AnimationManager &EdgeLightingEffect::GetAnimationManager() { return *mAnimationManager; }
    const AnimationManager &EdgeLightingEffect::GetAnimationManager() const { return *mAnimationManager; }

    void EdgeLightingEffect::AddRenderer(std::shared_ptr<BaseRenderer> renderer)
    {
        if (!renderer)
        {
            return;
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
            return;
        }
        for (const auto &held : mRenderers)
        {
            if (held->GetRendererId() == id)
            {
                LOG_E("EdgeLightingEffect: renderer id 0x%x is already registered - not added.",
                      static_cast<unsigned>(id));
                return;
            }
        }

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
            LOG_E("EdgeLightingEffect: renderer registered after Initialize failed "
                  "to initialize - not added.");
            return;
        }

        mRenderers.push_back(renderer);
        // Hand over the current composited config, not the base: a renderer
        // joining mid-animation should see what every other renderer sees.
        // Renderers gate their own rebuilds on shader validity, so this is also
        // safe on the pre-Initialize path where nothing is compiled yet.
        renderer->OnConfigChanged(mActiveConfig);
    }

    const std::vector<std::shared_ptr<BaseRenderer>> &EdgeLightingEffect::GetRenderers() const
    {
        return mRenderers;
    }

    bool EdgeLightingEffect::SetRendererOrder(const std::vector<std::shared_ptr<BaseRenderer>> &order)
    {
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
        const size_t before = mRenderers.size();
        AddRenderer(renderer);
        // AddRenderer(ptr) drops a duplicate and a late registration that
        // fails to initialise.
        return mRenderers.size() > before;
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

    Clock &EdgeLightingEffect::GetClock() { return mClock; }
    const Clock &EdgeLightingEffect::GetClock() const { return mClock; }

    void EdgeLightingEffect::refreshActiveConfig()
    {
        if (mAnimationManager->GetCount() == 0)
        {
            if (mActiveConfig == mBaseConfig)
            {
                return;
            }
            mActiveConfig = mBaseConfig;
        }
        else
        {
            // Copy-ASSIGN into the member scratch, never a local copy-construct
            // - the assignment reuses the vector capacity already in there, so
            // this whole path allocates nothing once it has run a frame. See
            // mScratchConfig for the measurements behind that.
            mScratchConfig = mBaseConfig;
            mAnimationManager->Apply(mScratchConfig);
            if (mScratchConfig == mActiveConfig)
            {
                return;
            }
            // SWAP, not move-assign. A move would leave the scratch holding
            // moved-from (empty) vectors, and the next frame's assignment would
            // then have to allocate all of them again - which is the cost this
            // is here to remove. The swap hands the scratch the buffers the
            // outgoing active config owned: already allocated, already the
            // right size for the config it is about to be handed again.
            std::swap(mActiveConfig, mScratchConfig);
        }

        for (auto &renderer : mRenderers)
        {
            renderer->OnConfigChanged(mActiveConfig);
        }
    }

} // namespace EdgeLighting
