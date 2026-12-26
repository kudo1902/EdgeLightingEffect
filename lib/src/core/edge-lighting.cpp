// EdgeLightingEffect: construction, the host-state switch, Initialize, Update and
// Render, the clock. The rest of the class is defined beside it, in
// edge-lighting-config.cpp, edge-lighting-renderers.cpp and
// edge-lighting-context.cpp.

#include "core/edge-lighting.h"
#include "core/dispatch-scope.h"
#include "animation/animation-manager.h"
#include "animation/clock.h"
#include "gl/framebuffer.h"
#include "gl/gl-state.h"
#include "gl/gl-utils.h"
#include "util/log-util.h"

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
        // A renderer the host still holds outlives this effect: clear its pointer
        // to this effect's registry, so another effect can take it (AddRenderer
        // refuses one that still has a registry). A renderer only this effect holds
        // dies below with its registry intact, unregistering its slots.
        for (auto &renderer : mRenderers)
        {
            if (renderer.use_count() > 1)
            {
                renderer->setSharedBufferRegistry(nullptr);
            }
        }
    }

    bool EdgeLightingEffect::refuseWhileDispatching(const char *call)
    {
        if (mDispatchDepth == 0)
        {
            return false;
        }
        LOG_E("EdgeLightingEffect: %s refused - called from inside a callback of this effect: an animation's "
              "(OnComplete, OnStateChanged) or a renderer's. Make the call after Update or Render returns.",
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
        /// The first GL entry point the library needs that the host has not loaded,
        /// or nullptr. The library ships no glad: the host loads it
        /// (gladLoadGLLoader). The Linux/GLES build links GL directly, so it has
        /// none.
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
        // Tested BEFORE any GL call: through a null pointer that call is itself the
        // crash. Every layer is reported failed and kept, so Initialize can be
        // called again once the host has loaded glad.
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
        // animation and the renderers' wall delta.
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
        // The one query of the bound framebuffer per frame, for a host that draws
        // into whatever is bound. A host that knows its target uses the overload
        // below.
        Render(Framebuffer::GetBoundId(), glm::ivec2(0), glm::ivec2(viewportWidth, viewportHeight));
    }

    void EdgeLightingEffect::Render(uint32_t targetFbo, const glm::ivec2 &origin, const glm::ivec2 &size)
    {
        if (refuseWhileDispatching("Render") || refuseWhileLost("Render"))
        {
            return;
        }
        // Every way into a frame comes through here, so this is the one place a
        // context the host did not report is noticed at render time.
        healIfStale();
        DispatchScope dispatch(mDispatchDepth);
        FrameContext ctx;
        ctx.targetFbo = targetFbo;
        ctx.viewportOrigin = origin;
        ctx.viewportSize = size;
        ctx.wallDeltaTime = mLastWallDelta;
        ctx.clockTime = mClock.GetTime();
        // The context says where the frame goes, so the effect binds it; every pass
        // then restores exactly this.
        RestoreTarget(ctx);

        // The host's fixed-function state: read once, here, and given back at the
        // end. A fresh read every Render, since the host may change it between
        // frames. With the switch off only the host's scissor is read (the clip a
        // composite honours), and the cache starts unknown so every field is set.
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
        // composite, so a layer that reads another's shared image sees this
        // frame's, and the caller's target is drawn in one unbroken run
        // (BaseRenderer::RenderOffscreen).
        //
        // A host's own renderer sees the state its host set: the captured state is
        // put back before its call. It may change any GL state behind the cache, so
        // the cache is forgotten after it. With the switch off nothing was
        // captured, and that renderer sees whatever the layer before it left.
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

    Clock &EdgeLightingEffect::GetClock() { return mClock; }
    const Clock &EdgeLightingEffect::GetClock() const { return mClock; }

} // namespace EdgeLighting
