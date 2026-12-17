#include "core/scaled-target.h"
#include <algorithm>
#include <utility>

namespace EdgeLighting
{
    std::vector<ScaledTarget::Format> ScaledTarget::DefaultFormats()
    {
        return {
            {GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, "RGBA16F", true},
            {GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, "RGBA8", false},
        };
    }

    ScaledTarget::ScaledTarget(const char *name, std::vector<Format> formats, const char *consequence)
        : mBuffer(std::make_shared<SharedBuffer>(name, std::move(formats), consequence))
    {
    }

    int ScaledTarget::ExtentFor(int viewport, float scale)
    {
        return std::max(static_cast<int>(static_cast<float>(viewport) * scale), 1);
    }

    glm::ivec2 ScaledTarget::SizeFor(const glm::ivec2 &viewport, float scale)
    {
        return glm::ivec2(ExtentFor(viewport.x, scale), ExtentFor(viewport.y, scale));
    }

    bool ScaledTarget::Begin(GLState &gl, const glm::ivec2 &texels)
    {
        return Begin(gl, texels, glm::ivec4(0, 0, texels.x, texels.y), glm::ivec2(0), glm::ivec2(0));
    }

    bool ScaledTarget::Begin(const glm::ivec2 &texels)
    {
        return Begin(texels, glm::ivec4(0, 0, texels.x, texels.y), glm::ivec2(0), glm::ivec2(0));
    }

    bool ScaledTarget::Begin(const glm::ivec2 &texels, const glm::ivec4 &window, const glm::ivec2 &origin,
                             const glm::ivec2 &grid)
    {
        mCache.Invalidate();
        return mBuffer->BeginWrite(texels, window, origin, grid);
    }

    bool ScaledTarget::Begin(GLState &gl, const glm::ivec2 &texels, const glm::ivec4 &window, const glm::ivec2 &origin,
                             const glm::ivec2 &grid)
    {
        // From here the buffer is being rewritten: until Commit it describes
        // nothing, whichever return is taken.
        mCache.Invalidate();
        return mBuffer->BeginWrite(gl, texels, window, origin, grid);
    }

    bool ScaledTarget::Reusable(const PassKey &key, bool bypass) const
    {
        return mBuffer->GetTextureId() != 0 && mCache.Hit(key, bypass);
    }

    void ScaledTarget::Commit(const PassKey &key)
    {
        mCache.Commit(key, true);
    }

    void ScaledTarget::Release()
    {
        mBuffer->Release();
        mCache.Invalidate();
    }

} // namespace EdgeLighting
