#include "buffer/shared-buffer.h"
#include "buffer/format-tier-walk.h"
#include "util/log-util.h"
#include <atomic>
#include <utility>

namespace EdgeLighting
{
    namespace
    {
        /// The last id handed out (GetId); 0 is never one. Atomic only so two
        /// GL contexts on two threads cannot hand out the same one.
        std::atomic<uint64_t> gLastSharedBufferId{0};

        /// SetFormatRefuser's hook; null in every shipped build.
        SharedBuffer::FormatRefuser gFormatRefuser = nullptr;
    }

    void SharedBuffer::SetFormatRefuser(FormatRefuser refuse)
    {
        gFormatRefuser = refuse;
    }

    bool SharedBuffer::IsFormatRefused(GLint internalFormat)
    {
        return gFormatRefuser != nullptr && gFormatRefuser(internalFormat);
    }

    SharedBuffer::SharedBuffer(const char *name, std::vector<Format> formats, const char *consequence)
        : mBuffer(name), mFormats(std::move(formats)), mConsequence(consequence ? consequence : ""),
          mId(gLastSharedBufferId.fetch_add(1, std::memory_order_relaxed) + 1)
    {
    }

    bool SharedBuffer::allocate(const glm::ivec2 &texels)
    {
        // What the buffer is before the resize: a reallocation leaves its
        // texels undefined, so the next clear has to be whole.
        const bool wasValid = mBuffer.IsValid();
        const glm::ivec2 wasSize = GetTexels();
        const GLint wasFormat = mBuffer.GetInternalFormat();

        // The format walk resumes from the best format not yet refused, kept here
        // because a released buffer cannot record it. The filter is requested
        // through Resize, the only writer of the tracked value: set on the texture
        // afterwards, the next Resize would reallocate every frame.
        const bool allocated = WalkFormatTiers(
            mFormats.size(), mTier,
            [&](size_t t) {
                const Format &f = mFormats[t];
                return !IsFormatRefused(f.internalFormat) &&
                       mBuffer.Resize(texels.x, texels.y, f.internalFormat, f.format, f.type, GL_LINEAR, 1);
            },
            [&](size_t t) {
                LOG_E("SharedBuffer[%s]: %s unavailable, falling back to %s. %s", mBuffer.GetName(),
                      mFormats[t].name, mFormats[t + 1].name, mConsequence.c_str());
            });
        if (!allocated)
        {
            // The tier is back at 0 (WalkFormatTiers): a total failure is not
            // latched.
            mDirtyKnown = false;
            mReady = false;
            return false;
        }
        if (!wasValid || wasSize != GetTexels() || wasFormat != mBuffer.GetInternalFormat())
        {
            // A new image, holding nothing a reader's key could name.
            mDirtyKnown = false;
            mReady = false;
            ++mVersion;
        }
        return true;
    }

    bool SharedBuffer::Reserve(const glm::ivec2 &texels)
    {
        return allocate(texels);
    }

    bool SharedBuffer::BeginWrite(GLState &gl, const glm::ivec2 &texels, const glm::ivec4 &window,
                                  const glm::ivec2 &origin, const glm::ivec2 &grid)
    {
        // A failed Resize leaves no attachment, and Bind would bind the CALLER's
        // framebuffer, which the clear would then erase. Bail before either.
        if (!allocate(texels))
        {
            return false;
        }
        // A buffer drawn at another origin holds another window's texels, in
        // other places: undefined as far as this write's clear is concerned.
        if (origin != mOrigin)
        {
            mDirtyKnown = false;
        }

        // Bind, then clear: ClearBuffer acts on whatever is BOUND. Only this
        // write's window and the last write's, since every texel outside both is
        // still 0: clearing a whole viewport-sized buffer on every redraw cost a
        // small rect up to 1.65x a frame at 4K on an AMD Radeon Pro 5300M.
        gl.Apply(PipelineState::Opaque());
        mBuffer.Bind();
        if (mDirtyKnown)
        {
            // Both windows are in grid texels and, the origin being unchanged
            // (else mDirtyKnown is false), in the buffer's own after the shift.
            const glm::ivec2 lo = glm::min(glm::ivec2(mDirty.x, mDirty.y), glm::ivec2(window.x, window.y)) - origin;
            const glm::ivec2 hi = glm::max(glm::ivec2(mDirty.z, mDirty.w), glm::ivec2(window.z, window.w)) - origin;
            mBuffer.ClearBufferRect(gl, lo.x, lo.y, hi.x - lo.x, hi.y - lo.y);
        }
        else
        {
            mBuffer.ClearBuffer();
        }
        mOrigin = origin;
        mGrid = (grid.x > 0 && grid.y > 0) ? grid : texels;
        if (origin != glm::ivec2(0) || mGrid != texels)
        {
            // The grid's own viewport, shifted: GL takes a negative origin.
            glViewport(-origin.x, -origin.y, mGrid.x, mGrid.y);
        }
        mDirty = window;
        mDirtyKnown = true;
        ++mVersion;
        return true;
    }

    bool SharedBuffer::BeginUpdate(GLState &gl, const glm::ivec2 &texels, const glm::ivec4 &window)
    {
        if (!mBuffer.IsValid() || !mDirtyKnown || GetTexels() != texels || !IsGridWide())
        {
            return false;
        }
        gl.Apply(PipelineState::Opaque());
        mBuffer.Bind();
        mDirty = window;
        ++mVersion;
        return true;
    }

    void SharedBuffer::MarkReady(const glm::ivec2 &viewport)
    {
        mViewport = viewport;
        mReady = mBuffer.IsValid();
    }

    void SharedBuffer::Release()
    {
        mBuffer.Release();
        mDirtyKnown = false;
        mReady = false;
        // What a reader's key named is gone: a release is a change of content.
        ++mVersion;
    }

} // namespace EdgeLighting
