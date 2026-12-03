#include "renderer/neon-renderer.h"
#include "util/log-util.h"
#include <algorithm>

namespace EdgeLighting
{
    NeonRenderer::NeonRenderer()
    {
        mInstances.push_back(std::make_unique<NeonInstance>(mPrograms, 0));
    }

    NeonRenderer::~NeonRenderer()
    {
        // The slot back first: a reader holding the buffer then finds it a
        // released, not-ready shell (each instance releases its GL buffer in
        // its own destructor, while the context is still current).
        if (mScaledShared && GetSharedBufferRegistry())
        {
            GetSharedBufferRegistry()->Unregister(SharedBufferId::NEON, mInstances.front()->GetScaledBuffer().get());
        }
    }

    bool NeonRenderer::Initialize()
    {
        if (!mPrograms.EnsureEmissionProgram())
        {
            LOG_E("Failed to compile/link NeonRenderer shaders.");
            return false;
        }
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            if (!instance->Initialize())
            {
                return false;
            }
        }
        mPrograms.SetupFullscreenQuad();
        mInitialized = true;
        // Instance 0's reduced buffer is the neon's shared buffer: claimed
        // once, here, and from then on ready on every frame that draws the
        // glow. A second neon in one effect is refused and keeps its buffer to
        // itself.
        if (GetSharedBufferRegistry() && !mScaledShared)
        {
            mScaledShared =
                GetSharedBufferRegistry()->Register(SharedBufferId::NEON, mInstances.front()->GetScaledBuffer());
        }
        return true;
    }

    void NeonRenderer::Update(float deltaTime, double time, const Config &)
    {
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            instance->Update(deltaTime, time);
        }
    }

    void NeonRenderer::RenderOffscreen(int viewportWidth, int viewportHeight, double time, const Config &)
    {
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            instance->RenderOffscreen(viewportWidth, viewportHeight, time);
        }
    }

    void NeonRenderer::Render(int viewportWidth, int viewportHeight, double time, const Config &)
    {
        // Back to front: instance 0 first, each over what is already there.
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            instance->Render(viewportWidth, viewportHeight, time);
        }
    }

    void NeonRenderer::resizeInstances(const Config &, int count)
    {
        const int old = static_cast<int>(mInstances.size());
        // Released from the end: identity is the index, so removing rect 1 of
        // 3 makes instance 1 take over rect 2's config (a rebuild frame for it)
        // and releases the last. The instances' GL objects go in their
        // destructors, with the context current as it is for every config
        // change.
        if (count < old)
        {
            mInstances.resize(static_cast<size_t>(count));
        }
        for (int i = old; i < count; ++i)
        {
            mInstances.push_back(std::make_unique<NeonInstance>(mPrograms, i));
            mInstances.back()->SetBypass(mBypass);
        }
    }

    void NeonRenderer::OnConfigChanged(const Config &config)
    {
        // The cap, applied here for want of a validation layer: rects past it
        // are ignored, and logged once per change of the configured count.
        const int configured = static_cast<int>(config.neon.rects.size());
        if (configured != mLoggedRectCount)
        {
            if (configured > MAX_NEON_RECTS)
            {
                LOG_W("NeonRenderer: %d neon rects configured but only %d are drawn - the rest are ignored.",
                      configured, MAX_NEON_RECTS);
            }
            mLoggedRectCount = configured;
        }
        const int count = config.GetDrawnNeonRectCount();
        // Instance 0 always exists: it owns the reduced buffer registered as the
        // shared buffer, and an empty group (D10) draws nothing by handing it a
        // disabled rect - which releases its buffers and leaves the shared
        // buffer not ready, exactly as a disabled layer does.
        const int wanted = std::max(count, 1);
        const int old = static_cast<int>(mInstances.size());
        resizeInstances(config, wanted);

        // Each instance gets its own rect and the layer-wide inputs, and
        // nothing else: it cannot see another rect's change, or another
        // layer's. The resolution scale is the group's (D2, by type).
        // OpaqueMode::ALL clears the whole viewport, so it is honoured only on
        // the backmost ENABLED rect (D8): a rect that is disabled is not drawn
        // and does not count, so the rect behind it inherits the right.
        NeonLayerInputs layer;
        layer.enable = config.neon.enable;
        layer.resolutionScale = config.neon.resolutionScale;
        layer.opaqueOnly = config.debug.opaqueOnly;
        NeonRectConfig absent;
        absent.enable = false;
        bool enabledBehind = false;
        for (int i = 0; i < wanted; ++i)
        {
            const NeonRectConfig &rect = i < count ? config.neon.rects[static_cast<size_t>(i)] : absent;
            layer.fillAllAllowed = !rect.enable || !enabledBehind;
            mInstances[static_cast<size_t>(i)]->OnConfigChanged(rect, layer);
            enabledBehind = enabledBehind || rect.enable;
        }

        // An instance created after Initialize builds its GL state from the
        // config it was just handed. One that fails is dropped, with the ones
        // after it: the rest of the layer carries on.
        if (mInitialized)
        {
            for (int i = old; i < wanted; ++i)
            {
                if (!mInstances[static_cast<size_t>(i)]->Initialize())
                {
                    LOG_E("NeonRenderer: neon rect %d failed to initialise - it and the rects after it are dropped.", i);
                    mInstances.resize(static_cast<size_t>(i));
                    break;
                }
            }
        }
    }

    void NeonRenderer::SetBypass(uint32_t mask)
    {
        mBypass = mask;
        for (const std::unique_ptr<NeonInstance> &instance : mInstances)
        {
            instance->SetBypass(mask);
        }
    }
}
