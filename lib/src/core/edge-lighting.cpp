#include "core/edge-lighting.h"
#include "animation/animation-manager.h"
#include "renderer/renderer-registry.h"
#include "util/color-utils.h"
#include "animation/clock.h"
#include "config/config-fields.h"
#include "util/log-util.h"
#include "gl/gl-utils.h"
#include "gl/framebuffer.h"
#include "gl/gl-state.h"
#include <utility>   // std::swap - refreshActiveConfig swaps the composite scratch
#include <algorithm> // std::find / find_if - the renderer- and layer-order checks

namespace EdgeLighting
{

    EdgeLightingEffect::EdgeLightingEffect()
        : mAnimationManager(std::make_unique<AnimationManager>()),
          mSharedBufferRegistry(std::make_shared<SharedBufferRegistry>()),
          mGLState(std::make_unique<GLState>()),
          mSeenGeneration(GLContext::Generation())
    {
    }

    EdgeLightingEffect::~EdgeLightingEffect()
    {
        // A renderer the host still holds outlives this effect with a pointer to
        // this effect's registry. Clear it so the host can register that
        // renderer with another effect (AddRenderer refuses one that still has a
        // registry). A renderer only this effect holds dies below with its
        // registry intact, unregistering its slots as it always did (I121).
        for (auto &renderer : mRenderers)
        {
            if (renderer.use_count() > 1)
            {
                renderer->setSharedBufferRegistry(nullptr);
            }
        }
    }

    namespace
    {
        /// Counts the calls into renderers (and host code) an effect has open.
        /// While it is above 0 the effect's structural calls are refused (I121).
        class DispatchScope
        {
        public:
            explicit DispatchScope(int &depth) : mDepth(depth) { ++mDepth; }
            ~DispatchScope() { --mDepth; }
            DispatchScope(const DispatchScope &) = delete;
            DispatchScope &operator=(const DispatchScope &) = delete;

        private:
            int &mDepth;
        };
    } // namespace

    bool EdgeLightingEffect::refuseWhileDispatching(const char *call)
    {
        if (mDispatchDepth == 0)
        {
            return false;
        }
        LOG_E("EdgeLightingEffect: %s refused - called from inside a renderer callback "
              "(Update, Render, OnConfigChanged or a context call); the effect is walking its renderers.",
              call);
        return true;
    }

    void EdgeLightingEffect::SetRestoreHostState(bool restore)
    {
        if (refuseWhileDispatching("SetRestoreHostState"))
        {
            return;
        }
        mRestoreHostState = restore;
    }

    namespace
    {
        /// The first GL entry point the library needs at once that the host has
        /// not loaded, or nullptr. The library ships no glad: the host loads
        /// it (gladLoadGLLoader) and these pointers are null until it has. One
        /// list, here. The Linux/GLES build links GL directly, so it has none.
        const char *FirstMissingGLEntryPoint()
        {
#if !defined(PLATFORM_LINUX)
            struct Needed
            {
                const char *name;
                bool loaded;
            };
            const Needed needed[] = {
                {"glGetString", glGetString != nullptr},
                {"glGetStringi", glGetStringi != nullptr},
                {"glGenVertexArrays", glGenVertexArrays != nullptr},
                {"glGenBuffers", glGenBuffers != nullptr},
                {"glGenTextures", glGenTextures != nullptr},
                {"glGenFramebuffers", glGenFramebuffers != nullptr},
                {"glCreateProgram", glCreateProgram != nullptr},
            };
            for (const Needed &n : needed)
            {
                if (!n.loaded)
                {
                    return n.name;
                }
            }
#endif
            return nullptr;
        }
    } // namespace

    bool EdgeLightingEffect::Initialize()
    {
        if (refuseWhileDispatching("Initialize"))
        {
            return false;
        }
        if (mContextLost)
        {
            LOG_E("EdgeLightingEffect: Initialize refused - the GL context is lost; call OnContextRestored first.");
            return false;
        }
        // Tested BEFORE any GL call, glGetString included: through a null
        // pointer that call is itself the crash (I115). Every layer is then
        // reported failed and kept, so Initialize can be called again once
        // the host has loaded glad.
        if (const char *missing = FirstMissingGLEntryPoint())
        {
            LOG_E("EdgeLightingEffect: Initialize refused - glad is not loaded (%s is null); call gladLoadGLLoader with a current context first.", missing);
            mFailedLayers.clear();
            for (const auto &renderer : mRenderers)
            {
                mFailedLayers.push_back(renderer->GetRendererId());
            }
            return false;
        }
        {
            GLUtils::LogExtensions();
            GLUtils::LogCaps();
        }

        mFailedLayers.clear();
        bool allOk = true;
        DispatchScope dispatch(mDispatchDepth);
        for (auto it = mRenderers.begin(); it != mRenderers.end();)
        {
            if (!(*it)->Initialize())
            {
                mFailedLayers.push_back((*it)->GetRendererId());
                LOG_E("EdgeLightingEffect: a renderer failed to initialize - removing it.");
                (*it)->setSharedBufferRegistry(nullptr);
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
        mSeenGeneration = GLContext::Generation();
        return allOk;
    }

    const std::vector<RendererId> &EdgeLightingEffect::GetFailedLayers() const
    {
        return mFailedLayers;
    }

    void EdgeLightingEffect::Update(float deltaTime)
    {
        if (refuseWhileDispatching("Update") || refuseWhileLost("Update"))
        {
            return;
        }
        healIfStale();
        DispatchScope dispatch(mDispatchDepth);
        // A host's NaN or negative step is 0 for everyone: the clock, every
        // animation, and the wall delta the renderers read (the coverage table's
        // idle timer would otherwise add NaN and never release).
        deltaTime = SanitizeFrameDelta(deltaTime);
        mAnimationManager->Update(mClock.Update(deltaTime));
        refreshActiveConfig();
        mLastUpdateClock = mClock.GetTime();

        // One context for every renderer. No target yet at update time, so
        // those fields stay zero; Render's context carries the same step.
        mLastWallDelta = deltaTime;
        FrameContext ctx;
        ctx.wallDeltaTime = deltaTime;
        ctx.clockTime = mClock.GetTime();
        for (auto &renderer : mRenderers)
        {
            renderer->Update(ctx);
        }
    }

    bool EdgeLightingEffect::refuseWhileLost(const char *call)
    {
        if (!mContextLost)
        {
            return false;
        }
        if (!mLostRefusalLogged)
        {
            LOG_W("EdgeLightingEffect: %s ignored - the GL context is lost; call OnContextRestored first.", call);
            mLostRefusalLogged = true;
        }
        return true;
    }

    void EdgeLightingEffect::Render(int viewportWidth, int viewportHeight)
    {
        // Before the one GL query below: a lost context answers none.
        if (refuseWhileDispatching("Render") || refuseWhileLost("Render"))
        {
            return;
        }
        // The three-argument overload heals (once, I120).
        // The one query of the bound framebuffer per frame, for a host that
        // draws into whatever is bound with the effect at the target's origin.
        // A host that knows its target says so with the overload below and no
        // query is made.
        Render(Framebuffer::GetBoundId(), glm::ivec2(0), glm::ivec2(viewportWidth, viewportHeight));
    }

    void EdgeLightingEffect::Render(uint32_t targetFbo, const glm::ivec2 &origin, const glm::ivec2 &size)
    {
        if (refuseWhileDispatching("Render") || refuseWhileLost("Render"))
        {
            return;
        }
        // Every way into a frame comes through here, so this is the one place a
        // context the host did not report is noticed at render time (I120).
        healIfStale();
        DispatchScope dispatch(mDispatchDepth);
        FrameContext ctx;
        ctx.targetFbo = targetFbo;
        ctx.viewportOrigin = origin;
        ctx.viewportSize = size;
        ctx.wallDeltaTime = mLastWallDelta;
        ctx.clockTime = mClock.GetTime();
        // The context is the single source of truth for where the frame goes,
        // so the effect binds it rather than relying on a precondition a host
        // can get wrong; every pass then restores exactly this.
        RestoreTarget(ctx);

        // The host's fixed-function state: read once, here, and given back at
        // the end, so no layer needs the host to have set anything and the host
        // finds its own state afterwards. Valid for this frame only - the host
        // may change any of it between frames - hence a fresh read every Render.
        // With the switch off nothing is read but the host's scissor (an input
        // to the frame: the clip a composite honours), and the cache starts
        // unknown so every field of every state is set.
        GLState &gl = *mGLState;
        PipelineState hostState;
        if (mRestoreHostState)
        {
            hostState = gl.Capture();
        }
        else
        {
            gl.Forget();
            gl.CaptureHostClip();
        }
        ctx.glState = &gl;

        // Two phases: every layer's offscreen work first, then every layer's
        // composite. A layer that reads another's shared image (SharedBufferRegistry)
        // then sees this frame's wherever it sits in the order, and the
        // caller's target is drawn in one unbroken run - see
        // BaseRenderer::RenderOffscreen.
        //
        // A host's own renderer (a custom id) sees the state its host set, not
        // whatever the built-in layer before it left (Opaque with the scissor
        // off in the offscreen phase, premultiplied or screen state in the
        // draw phase): the captured state is put back before its call. It may
        // then change any GL state behind the cache, so the cache is forgotten
        // after the call and the next built-in layer sets every field again. A
        // built-in goes through the cache and needs no such care.
        //
        // With the switch off nothing was captured, so there is nothing to put
        // back: the custom renderer sees the previous built-in's state, and the
        // host that chose that must set whatever it relies on itself. The
        // Forget after the call stays.
        const auto callHostRenderer = [&](const std::shared_ptr<BaseRenderer> &renderer, auto &&call) {
            if (IsBuiltin(renderer->GetRendererId()))
            {
                call();
                return;
            }
            if (mRestoreHostState)
            {
                gl.Restore(hostState);
            }
            call();
            gl.Forget();
        };
        for (auto &renderer : mRenderers)
        {
            callHostRenderer(renderer, [&] { renderer->RenderOffscreen(ctx); });
        }
        for (auto &renderer : mRenderers)
        {
            callHostRenderer(renderer, [&] { renderer->Render(ctx); });
        }

        if (mRestoreHostState)
        {
            gl.Restore(hostState);
        }
    }

    void EdgeLightingEffect::SetConfig(const Config &config)
    {
        // From a renderer's callback this would swap mActiveConfig under the
        // caller, which holds pointers into it (I121).
        if (refuseWhileDispatching("SetConfig"))
        {
            return;
        }
        healIfStale();
        // The base never holds a cross-fade overlay: it is derived and
        // stamped into the active config, and a host that hands back
        // GetActiveConfig() would otherwise store a stale one that the
        // equality check below then treats as an edit.
        bool hasOverlay = false;
        for (const NeonRectConfig &rect : config.neon.rects)
        {
            hasOverlay = hasOverlay || rect.colorTransition != ColorTransition();
        }
        // The base is always sane (I118): a NaN or out-of-range value is replaced
        // or clamped here, on a copy, so GetConfig() returns what the renderers
        // see. A clean config with no overlay is not copied.
        const bool needsSanitizing = NeedsSanitizing(config);
        // A shape reference to an id no shape has yet would move onto that
        // shape the day a grow hands the id out (I123): it goes to 0 now.
        const bool dangling = HasDanglingShapeReferences(config);
        // A copied shape carries its original's id: the later one gets a new
        // id, and nothing is repointed to it (I130).
        const bool duplicateIds = HasDuplicateShapeIds(config);
        if (hasOverlay || needsSanitizing || dangling || duplicateIds)
        {
            Config stripped = config;
            for (NeonRectConfig &rect : stripped.neon.rects)
            {
                rect.colorTransition = ColorTransition();
            }
            SanitizeConfig(stripped);
            const size_t reassigned = ResolveDuplicateShapeIds(stripped);
            if (reassigned != 0 && !(stripped == mBaseConfig))
            {
                LOG_W("EdgeLightingEffect: SetConfig gave %zu shape(s) a new id, their id being another shape's.",
                      reassigned);
            }
            const size_t repointed = RepointDanglingShapeReferences(stripped);
            // Once per change: a host that sets the same config every frame
            // stores the same repointed copy and says nothing the second time.
            if (repointed != 0 && !(stripped == mBaseConfig))
            {
                LOG_W("EdgeLightingEffect: SetConfig repointed %zu shape reference(s) naming an id no shape has to 0 "
                      "(the first shape).",
                      repointed);
            }
            setBaseConfig(stripped);
            return;
        }
        setBaseConfig(config);
    }

    void EdgeLightingEffect::setBaseConfig(const Config &config)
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

    Clock &EdgeLightingEffect::GetClock() { return mClock; }
    const Clock &EdgeLightingEffect::GetClock() const { return mClock; }

    void EdgeLightingEffect::refreshActiveConfig()
    {
        // Copy-ASSIGN into the member scratch, never a local copy-construct
        // - the assignment reuses the vector capacity already in there, so
        // this whole path allocates nothing once it has run a frame. See
        // mScratchConfig for the measurements behind that. Built even with no
        // animation attached, since the cross-fade overlay is stamped into
        // the composite and the base never holds it.
        mScratchConfig = mBaseConfig;
        if (mAnimationManager->GetCount() != 0)
        {
            mAnimationManager->Apply(mScratchConfig);
            // An animation may write a NaN or infinity (a modulator gone bad): never
            // let one reach a renderer. Finite overshoots of a row (a recipe's float
            // rounding, an arc length of 1.0033) pass through, as they always did.
            // The base is clean already, so only an animated frame is walked.
            // Allocates nothing.
            SanitizeConfig(mScratchConfig, SanitizeMode::NON_FINITE_ONLY);
        }
        stampColorTransitions(mScratchConfig);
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

        // Lost: the config is kept, the renderers are told at the restore.
        if (mContextLost)
        {
            return;
        }
        DispatchScope dispatch(mDispatchDepth);
        for (auto &renderer : mRenderers)
        {
            renderer->OnConfigChanged(mActiveConfig);
        }
    }

    void EdgeLightingEffect::stampColorTransitions(Config &config)
    {
        std::vector<NeonRectConfig> &rects = config.neon.rects;
        // Keyed by rect INDEX, as the renderers' instances are: removing rect 1
        // of 3 makes index 1 take rect 2's stops and fade from its old ring,
        // exactly as the instance at that index always did. There are no rect
        // ids to key on.
        mFades.resize(rects.size());
        for (size_t i = 0; i < rects.size(); ++i)
        {
            NeonRectConfig &rect = rects[i];
            RectFade &fade = mFades[i];
            const int size = ColorUtils::ClampRingSize(rect.gradientLutSize);

            // The same triple GradientRingLUT's bake guards on, read from the
            // ACTIVE composite so an animated stop colour is seen as it always was.
            const bool changed = !fade.valid || size != fade.size || rect.blendSpace != fade.space ||
                                 rect.colorStops != fade.stops;
            if (changed)
            {
                std::vector<float> to = ColorUtils::BakeRing(rect.colorStops, rect.blendSpace, size);
                ColorTransition overlay;
                // A fade starts only from a ring that exists at the same width,
                // while the clock runs and a duration asks for one. Anything
                // else snaps: the first ring, a width change (rings of two
                // lengths cannot be blended), duration 0, and - owner decision
                // D4 - an edit made while the clock is PAUSED, since a paused
                // fade would show no response to a colour pick at all. A fade
                // already in flight when the clock paused stays in flight,
                // frozen where it was (its overlay is untouched below).
                const bool fades = fade.valid && size == fade.size && mClock.IsPlaying() &&
                                   rect.colorTransitionDuration > 0.0f;
                if (fades)
                {
                    // The ring on screen now is the old overlay at the time the
                    // renderers last drew; a fade still in flight there is
                    // CHASED, not restarted (V34).
                    //
                    // The ring DRAWN was evaluated at mLastUpdateClock, so that
                    // is where it is read from; the new fade's start is capped
                    // at the clock now, so a seek back cannot put it in the
                    // future. After a seek back the two differ, and seeding from
                    // the ring at `start` would show a ring nobody saw.
                    const double start = std::min(mLastUpdateClock, mClock.GetTime());
                    std::vector<float> shown;
                    bool landed = true;
                    if (fade.overlay.Active())
                    {
                        landed = EvaluateRing(fade.overlay, fade.to, mLastUpdateClock, shown);
                    }
                    else
                    {
                        shown = fade.to;
                    }
                    overlay.from = std::move(shown);
                    overlay.startTime = start;
                    overlay.duration = rect.colorTransitionDuration;
                    overlay.chase = !landed;
                }
                fade.stops = rect.colorStops;
                fade.space = rect.blendSpace;
                fade.size = size;
                fade.to = std::move(to);
                fade.overlay = std::move(overlay);
                fade.valid = true;
            }
            else if (fade.overlay.Active() &&
                     (mClock.GetTime() < fade.overlay.startTime ||
                      EvaluateRing(fade.overlay, fade.to, mClock.GetTime(), mFadeScratch)))
            {
                // Also dropped when the clock now stands BEFORE the fade's
                // start (SetTime, Stop, Reset moved it back) with the fade
                // still in flight (I130): left in place it would show the old
                // colours until the clock came round to the start again,
                // replaying a change nobody is making now. An edit made later
                // seeds its own chase from the ring last drawn, as before.

                // Landed: clear it. A landed overlay left in place would show
                // its `from` again whenever the clock goes back before the
                // fade's start (Stop, Reset, SetTime), replaying a colour
                // change nobody made; and it would be evaluated and compared
                // every frame for nothing. Cleared, the ring is `to` exactly -
                // what EvaluateRing returned for the landed fade - so no pixel
                // moves; it costs one OnConfigChanged, on this frame.
                fade.overlay = ColorTransition();
            }
            // Unconditionally, empty included: the composite is rebuilt from
            // the base each refresh and must never carry a stale or host-made overlay.
            rect.colorTransition = fade.overlay;
        }
    }

} // namespace EdgeLighting
