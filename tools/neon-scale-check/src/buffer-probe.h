#ifndef _NEON_SCALE_CHECK_BUFFER_PROBE_H_
#define _NEON_SCALE_CHECK_BUFFER_PROBE_H_

#include "core/shared-buffer-registry.h"
#include "core/shared-buffer.h"
#include "gl/gl-header.h"
#include "renderer/base-renderer.h"

#include <memory>
#include <vector>

namespace NeonScaleCheck
{
    /// The neon's shared buffer as a reader's Render is handed it - as
    /// `shared-buffer`'s probe takes it - read back as floats.
    class BufferProbe : public EdgeLighting::BaseRenderer
    {
    public:
        bool Initialize() override { return true; }
        void Update(float, double, const EdgeLighting::Config &) override {}
        void Render(int, int, double, const EdgeLighting::Config &) override
        {
            const std::shared_ptr<const EdgeLighting::SharedBuffer> buffer = GetSharedBufferRegistry()->Find(EdgeLighting::SharedBufferId::NEON);
            mReady = buffer && buffer->IsReady();
            mTexels = mReady ? buffer->GetTexels() : glm::ivec2(0);
            mData.clear();
            if (!mReady)
            {
                return;
            }
            mData.assign(size_t(mTexels.x) * size_t(mTexels.y) * 4, 0.0f);
            GLint previous = 0;
            glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previous);
            GLuint fbo = 0;
            glGenFramebuffers(1, &fbo);
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, buffer->GetTextureId(), 0);
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE)
            {
                glPixelStorei(GL_PACK_ALIGNMENT, 1);
                glReadPixels(0, 0, mTexels.x, mTexels.y, GL_RGBA, GL_FLOAT, mData.data());
            }
            glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(previous));
            glDeleteFramebuffers(1, &fbo);
        }
        void OnConfigChanged(const EdgeLighting::Config &) override {}
        EdgeLighting::RendererLayer GetLayer() const override { return EdgeLighting::RendererLayer::CUSTOM; }

        /// Whether the last Render was handed a ready buffer.
        bool IsReady() const { return mReady; }
        /// Its size, texels; 0 when not ready.
        glm::ivec2 GetTexels() const { return mTexels; }
        /// Its texels as RGBA floats, bottom row first; empty when not ready.
        const std::vector<float> &GetData() const { return mData; }

    private:
        bool mReady = false;
        glm::ivec2 mTexels{0};
        std::vector<float> mData;
    };

}

#endif
