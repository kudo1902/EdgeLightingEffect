#include "capi-internal.h"

namespace
{
    /// Copies a C layer array into RendererLayers, checking only its C shape:
    /// a non-negative count and a non-null array when the count is not zero.
    /// The flag values are the enum's (see the static_asserts in
    /// capi-internal.h); whether each names exactly one layer, once, is
    /// EdgeLightingEffect::IsValidLayerList's to judge.
    bool CopyLayerArray(const uint32_t *order, int32_t count, const char *fn,
                        std::vector<EdgeLighting::RendererLayer> &out)
    {
        if (count < 0 || (count > 0 && !order))
        {
            LOG_E("%s: invalid layer list (order=%p, count=%d)", fn, (const void *)order, count);
            return false;
        }
        out.clear();
        for (int32_t i = 0; i < count; i++)
        {
            out.push_back(static_cast<EdgeLighting::RendererLayer>(order[i]));
        }
        return true;
    }

    /// Fresh effect, then the layers in @p order, then Initialize. A renderer
    /// that fails is dropped by Initialize and the rest keep running.
    /// Re-initialising a handle replaces its whole stack.
    el_result_e InitLayers(el_effect_handle_t effect, const std::vector<EdgeLighting::RendererLayer> &order)
    {
        effect->impl = std::make_unique<EdgeLighting::EdgeLightingEffect>();
        for (EdgeLighting::RendererLayer layer : order)
        {
            effect->impl->AddRenderer(layer);
        }
        if (!effect->impl->Initialize())
        {
            LOG_E("renderer initialisation failed - %zu of %zu layers kept",
                  effect->impl->GetLayerOrder().size(), order.size());
            return EL_ERROR_INIT_FAILED;
        }
        return EL_SUCCESS;
    }

    /// Shared entry check for every call that drives, reorders or queries the
    /// effect itself rather than the staging config: @c impl is created by
    /// @ref InitLayers, so until el_effect_init* has run there is no effect to
    /// call into. Those calls used to dereference it unchecked and crashed the
    /// host on a handle that had been created but not yet initialised.
    bool IsInitialized(el_effect_handle_t effect, const char *fn)
    {
        if (!effect->impl)
        {
            LOG_E("%s: effect is not initialised", fn);
            return false;
        }
        return true;
    }
}

// ==========================================================================
// Effect - preserved segment pool
// ==========================================================================

// The preserved pool is the one piece of config state the generic field
// surface cannot create: ids are handed out here, read through
// EL_CFG_NEON_RECT_PRESERVED_ID, and every other field of an entry is
// addressed by its index in the pool (el-field.h).

el_result_e el_effect_acquire_preserved_segment(el_effect_handle_t effect, uint32_t *outId)
{
    VALIDATE_EFFECT_PTR(effect, "el_effect_acquire_preserved_segment");
    VALIDATE_OUT_PTR(outId, "el_effect_acquire_preserved_segment");
    EdgeLighting::NeonRectConfig *rect = effect->config.GetPrimaryRect();
    if (!rect)
    {
        LOG_E("%s: the neon group has no rect (rects is empty)", "el_effect_acquire_preserved_segment");
        return EL_ERROR_INVALID_HANDLE;
    }
    uint32_t id = EdgeLighting::SegmentUtils::AcquireSegment(*rect);
    if (id == 0)
    {
        LOG_E("el_effect_acquire_preserved_segment: pool full (cap=%d)",
              EdgeLighting::NeonRectConfig::MAX_SEGMENT_BOOSTS_CAP);
        return EL_ERROR_INVALID_PARAMETER;
    }
    *outId = id;
    LOG_I("effect=%p, id=%u", (void *)effect, id);
    return EL_SUCCESS;
}

el_result_e el_effect_release_preserved_segment(el_effect_handle_t effect, uint32_t id)
{
    VALIDATE_EFFECT_PTR(effect, "el_effect_release_preserved_segment");
    EdgeLighting::NeonRectConfig *rect = effect->config.GetPrimaryRect();
    if (!rect)
    {
        LOG_E("%s: the neon group has no rect (rects is empty)", "el_effect_release_preserved_segment");
        return EL_ERROR_INVALID_HANDLE;
    }
    if (!EdgeLighting::SegmentUtils::ReleaseSegment(*rect, id))
    {
        LOG_E("el_effect_release_preserved_segment: no preserved entry with id %u", id);
        return EL_ERROR_INVALID_PARAMETER;
    }
    LOG_I("effect=%p, id=%u", (void *)effect, id);
    return EL_SUCCESS;
}

el_result_e el_effect_find_preserved_segment(el_effect_handle_t effect, uint32_t id, int32_t *outIndex)
{
    VALIDATE_EFFECT_PTR(effect, "el_effect_find_preserved_segment");
    VALIDATE_OUT_PTR(outIndex, "el_effect_find_preserved_segment");
    const EdgeLighting::NeonRectConfig *rect = effect->config.GetPrimaryRect();
    if (!rect)
    {
        LOG_E("%s: the neon group has no rect (rects is empty)", "el_effect_find_preserved_segment");
        return EL_ERROR_INVALID_HANDLE;
    }
    const int index = EdgeLighting::SegmentUtils::FindPreservedSegment(*rect, id);
    if (index < 0)
    {
        LOG_E("el_effect_find_preserved_segment: no preserved entry with id %u", id);
        return EL_ERROR_INVALID_PARAMETER;
    }
    *outIndex = static_cast<int32_t>(index);
    return EL_SUCCESS;
}

// ==========================================================================
// Effect lifecycle
// ==========================================================================

el_effect_handle_t el_effect_create(void)
{
    try
    {
        auto *fx = new el_effect_handle_impl();
        LOG_I("effect=%p", (void *)fx);
        return fx;
    }
    catch (const std::exception &e)
    {
        LOG_E("exception: %s", e.what());
        return nullptr;
    }
}

el_result_e el_effect_destroy(el_effect_handle_t effect)
{
    LOG_I("effect=%p", (void *)effect);
    if (!effect)
    {
        return EL_SUCCESS;
    }
    delete effect;
    return EL_SUCCESS;
}

el_result_e el_effect_init(el_effect_handle_t effect)
{
    return el_effect_init_with_renderers(effect, EL_RENDERER_ALL);
}

el_result_e el_effect_init_with_renderers(el_effect_handle_t effect, uint32_t rendererMask)
{
    LOG_I("effect=%p, rendererMask=0x%x", (void *)effect, rendererMask);
    VALIDATE_EFFECT_PTR(effect, "el_effect_init_with_renderers");
    try
    {
        // The mask decides INCLUSION only; the order is the default one.
        std::vector<EdgeLighting::RendererLayer> order;
        for (EdgeLighting::RendererLayer layer : EdgeLighting::EdgeLightingEffect::GetDefaultLayerOrder())
        {
            if (rendererMask & static_cast<uint32_t>(layer))
            {
                order.push_back(layer);
            }
        }
        return InitLayers(effect, order);
    }
    catch (const std::exception &e)
    {
        LOG_E("exception: %s", e.what());
        return mapExceptionToResult(e);
    }
}

el_result_e el_effect_init_with_renderer_order(el_effect_handle_t effect,
                                               const uint32_t *order, int32_t count)
{
    LOG_I("effect=%p, count=%d", (void *)effect, count);
    VALIDATE_EFFECT_PTR(effect, "el_effect_init_with_renderer_order");
    try
    {
        // Validated BEFORE InitLayers replaces the effect, so a malformed
        // list leaves any previous stack running.
        std::vector<EdgeLighting::RendererLayer> layers;
        if (!CopyLayerArray(order, count, "el_effect_init_with_renderer_order", layers) ||
            !EdgeLighting::EdgeLightingEffect::IsValidLayerList(layers))
        {
            return EL_ERROR_INVALID_PARAMETER;
        }
        return InitLayers(effect, layers);
    }
    catch (const std::exception &e)
    {
        LOG_E("exception: %s", e.what());
        return mapExceptionToResult(e);
    }
}

el_result_e el_effect_set_renderer_order(el_effect_handle_t effect,
                                         const uint32_t *order, int32_t count)
{
    LOG_I("effect=%p, count=%d", (void *)effect, count);
    VALIDATE_EFFECT_PTR(effect, "el_effect_set_renderer_order");
    if (!IsInitialized(effect, "el_effect_set_renderer_order"))
    {
        return EL_ERROR_INVALID_HANDLE;
    }
    try
    {
        std::vector<EdgeLighting::RendererLayer> layers;
        if (!CopyLayerArray(order, count, "el_effect_set_renderer_order", layers) ||
            !effect->impl->SetLayerOrder(layers))
        {
            return EL_ERROR_INVALID_PARAMETER;
        }
        return EL_SUCCESS;
    }
    catch (const std::exception &e)
    {
        LOG_E("exception: %s", e.what());
        return mapExceptionToResult(e);
    }
}

el_result_e el_effect_get_renderer_count(el_effect_handle_t effect, int32_t *outCount)
{
    VALIDATE_EFFECT_PTR(effect, "el_effect_get_renderer_count");
    VALIDATE_OUT_PTR(outCount, "el_effect_get_renderer_count");
    *outCount = effect->impl ? static_cast<int32_t>(effect->impl->GetLayerOrder().size()) : 0;
    return EL_SUCCESS;
}

el_result_e el_effect_get_renderer_at(el_effect_handle_t effect, int32_t index, uint32_t *outLayer)
{
    VALIDATE_EFFECT_PTR(effect, "el_effect_get_renderer_at");
    VALIDATE_OUT_PTR(outLayer, "el_effect_get_renderer_at");
    const std::vector<EdgeLighting::RendererLayer> order =
        effect->impl ? effect->impl->GetLayerOrder() : std::vector<EdgeLighting::RendererLayer>();
    if (index < 0 || static_cast<size_t>(index) >= order.size())
    {
        LOG_E("el_effect_get_renderer_at: index %d out of range (size=%zu)", index, order.size());
        return EL_ERROR_INVALID_PARAMETER;
    }
    *outLayer = static_cast<uint32_t>(order[static_cast<size_t>(index)]);
    return EL_SUCCESS;
}

el_result_e el_effect_capture(el_effect_handle_t effect)
{
    LOG_I("effect=%p", (void *)effect);
    VALIDATE_EFFECT_PTR(effect, "el_effect_capture");
    if (!IsInitialized(effect, "el_effect_capture"))
    {
        return EL_ERROR_INVALID_HANDLE;
    }
    try
    {
        effect->config = effect->impl->GetConfig();
        return EL_SUCCESS;
    }
    catch (const std::exception &e)
    {
        LOG_E("exception: %s", e.what());
        return mapExceptionToResult(e);
    }
}

el_result_e el_effect_update(el_effect_handle_t effect, float deltaTime)
{
    VALIDATE_EFFECT_PTR(effect, "el_effect_update");
    REQUIRE_FINITE("el_effect_update", EL_ERROR_INVALID_PARAMETER, deltaTime);
    if (!IsInitialized(effect, "el_effect_update"))
    {
        return EL_ERROR_INVALID_HANDLE;
    }
    try
    {
        effect->impl->SetConfig(effect->config);
        effect->impl->Update(deltaTime);
        return EL_SUCCESS;
    }
    catch (const std::exception &e)
    {
        LOG_E("exception: %s", e.what());
        return mapExceptionToResult(e);
    }
}

el_result_e el_effect_render(el_effect_handle_t effect,
                             int32_t viewportWidth, int32_t viewportHeight)
{
    VALIDATE_EFFECT_PTR(effect, "el_effect_render");
    if (!IsInitialized(effect, "el_effect_render"))
    {
        return EL_ERROR_INVALID_HANDLE;
    }
    try
    {
        effect->impl->Render(viewportWidth, viewportHeight);
        return EL_SUCCESS;
    }
    catch (const std::exception &e)
    {
        LOG_E("exception: %s", e.what());
        return mapExceptionToResult(e);
    }
}

el_result_e el_effect_clock_play(el_effect_handle_t effect)
{
    VALIDATE_EFFECT_PTR(effect, "el_effect_clock_play");
    if (!IsInitialized(effect, "el_effect_clock_play"))
    {
        return EL_ERROR_INVALID_HANDLE;
    }
    if (effect->impl->GetClock().IsPlaying())
    {
        return EL_SUCCESS;
    }
    LOG_I("effect=%p", (void *)effect);
    effect->impl->GetClock().Play();
    return EL_SUCCESS;
}

el_result_e el_effect_clock_pause(el_effect_handle_t effect)
{
    VALIDATE_EFFECT_PTR(effect, "el_effect_clock_pause");
    if (!IsInitialized(effect, "el_effect_clock_pause"))
    {
        return EL_ERROR_INVALID_HANDLE;
    }
    if (!effect->impl->GetClock().IsPlaying())
    {
        return EL_SUCCESS;
    }
    LOG_I("effect=%p", (void *)effect);
    effect->impl->GetClock().Pause();
    return EL_SUCCESS;
}

el_result_e el_effect_clock_is_playing(el_effect_handle_t effect, el_bool_t *outPlaying)
{
    VALIDATE_EFFECT_PTR(effect, "el_effect_clock_is_playing");
    VALIDATE_OUT_PTR(outPlaying, "el_effect_clock_is_playing");
    if (!IsInitialized(effect, "el_effect_clock_is_playing"))
    {
        return EL_ERROR_INVALID_HANDLE;
    }
    *outPlaying = effect->impl->GetClock().IsPlaying() ? 1 : 0;
    LOG_D("effect=%p, playing=%d", (void *)effect, *outPlaying);
    return EL_SUCCESS;
}

// --- Animation attachment ---

el_result_e el_effect_attach_animation(el_effect_handle_t effect, el_animation_handle_t anim)
{
    LOG_I("effect=%p, anim=%p", (void *)effect, (void *)anim);
    VALIDATE_EFFECT_PTR(effect, "el_effect_attach_animation");
    VALIDATE_ANIM_PTR(anim, "el_effect_attach_animation");
    if (!IsInitialized(effect, "el_effect_attach_animation"))
    {
        return EL_ERROR_INVALID_HANDLE;
    }
    if (anim->ptr)
    {
        effect->impl->Attach(anim->ptr);
    }
    return EL_SUCCESS;
}

el_result_e el_effect_detach_animation(el_effect_handle_t effect, el_animation_handle_t anim)
{
    LOG_I("effect=%p, anim=%p", (void *)effect, (void *)anim);
    VALIDATE_EFFECT_PTR(effect, "el_effect_detach_animation");
    VALIDATE_ANIM_PTR(anim, "el_effect_detach_animation");
    if (!IsInitialized(effect, "el_effect_detach_animation"))
    {
        return EL_ERROR_INVALID_HANDLE;
    }
    if (anim->ptr)
    {
        effect->impl->Detach(anim->ptr);
    }
    return EL_SUCCESS;
}

el_result_e el_effect_detach_all_animations(el_effect_handle_t effect)
{
    LOG_I("effect=%p", (void *)effect);
    VALIDATE_EFFECT_PTR(effect, "el_effect_detach_all_animations");
    if (!IsInitialized(effect, "el_effect_detach_all_animations"))
    {
        return EL_ERROR_INVALID_HANDLE;
    }
    effect->impl->GetAnimationManager().DetachAll();
    return EL_SUCCESS;
}

el_result_e el_effect_get_animation_count(el_effect_handle_t effect, int32_t *outCount)
{
    VALIDATE_EFFECT_PTR(effect, "el_effect_get_animation_count");
    VALIDATE_OUT_PTR(outCount, "el_effect_get_animation_count");
    *outCount = effect->impl ? static_cast<int32_t>(effect->impl->GetAnimationManager().GetCount()) : 0;
    LOG_D("effect=%p, count=%d", (void *)effect, *outCount);
    return EL_SUCCESS;
}

el_result_e el_effect_contains_animation(el_effect_handle_t effect,
                                         el_animation_handle_t anim, el_bool_t *outContains)
{
    VALIDATE_EFFECT_PTR(effect, "el_effect_contains_animation");
    VALIDATE_ANIM_PTR(anim, "el_effect_contains_animation");
    VALIDATE_OUT_PTR(outContains, "el_effect_contains_animation");
    *outContains = (anim->ptr && effect->impl && effect->impl->GetAnimationManager().Contains(anim->ptr)) ? 1 : 0;
    LOG_D("effect=%p, anim=%p, contains=%d", (void *)effect, (void *)anim, *outContains);
    return EL_SUCCESS;
}
