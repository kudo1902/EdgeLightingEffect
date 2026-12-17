#include "core/shared-buffer.h"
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

    bool SharedBuffer::BeginWrite(GLState &gl, const glm::ivec2 &texels, const glm::ivec4 &window,
                                  const glm::ivec2 &origin, const glm::ivec2 &grid)
    {
        return beginWrite(&gl, texels, window, origin, grid);
    }

    bool SharedBuffer::BeginWrite(const glm::ivec2 &texels, const glm::ivec4 &window, const glm::ivec2 &origin,
                                  const glm::ivec2 &grid)
    {
        return beginWrite(nullptr, texels, window, origin, grid);
    }

    bool SharedBuffer::beginWrite(GLState *gl, const glm::ivec2 &texels, const glm::ivec4 &window,
                                  const glm::ivec2 &origin, const glm::ivec2 &grid)
    {
        // What the buffer is before the resize: a reallocation leaves its
        // texels undefined, so the clear below has to be whole.
        const bool wasValid = mBuffer.IsValid();
        const glm::ivec2 wasSize = GetTexels();
        const GLint wasFormat = mBuffer.GetInternalFormat();

        // The format walk resumes from the best format not yet refused - kept
        // here because a released buffer cannot record it. The filter is
        // requested through Resize, the only writer of the tracked value:
        // setting it on the texture afterwards would leave the two disagreeing
        // and make the next Resize reallocate, every frame.
        bool allocated = false;
        for (; mTier < mFormats.size(); ++mTier)
        {
            const Format &f = mFormats[mTier];
            if (!IsFormatRefused(f.internalFormat) &&
                mBuffer.Resize(texels.x, texels.y, f.internalFormat, f.format, f.type, GL_LINEAR, 1))
            {
                allocated = true;
                break;
            }
            if (mTier + 1 < mFormats.size())
            {
                LOG_E("SharedBuffer[%s]: %s unavailable, falling back to %s. %s", mBuffer.GetName(), f.name,
                      mFormats[mTier + 1].name, mConsequence.c_str());
            }
        }
        if (!allocated)
        {
            // Resize destroys the attachment on its failure path, so the
            // buffer holds id 0, and Bind would bind the CALLER's framebuffer -
            // which a clear, unclipped by the viewport, would then erase. Bail
            // before either.
            mTier = mFormats.empty() ? 0 : mFormats.size() - 1;
            mDirtyKnown = false;
            mReady = false;
            return false;
        }
        // A buffer drawn at another origin holds another window's texels, in
        // other places: undefined as far as this write's clear is concerned.
        if (!wasValid || wasSize != GetTexels() || wasFormat != mBuffer.GetInternalFormat() || origin != mOrigin)
        {
            mDirtyKnown = false;
        }

        // Bind, then clear: ClearBuffer acts on whatever is BOUND, so the bind
        // is its precondition. Only what can hold anything but 0 - this write's
        // window and the last write's; every texel outside both is still the 0
        // a clear left. A whole viewport-sized buffer cleared on every frame
        // that redraws it - every hue and intensity frame - cost a small rect up
        // to 1.65x a frame at 4K on an AMD Radeon Pro 5300M.
        if (gl != nullptr)
        {
            gl->Apply(PipelineState::Opaque());
        }
        mBuffer.Bind();
        if (mDirtyKnown)
        {
            // Both windows are in grid texels and, the origin being unchanged
            // (else mDirtyKnown is false), in the buffer's own after the shift.
            const glm::ivec2 lo = glm::min(glm::ivec2(mDirty.x, mDirty.y), glm::ivec2(window.x, window.y)) - origin;
            const glm::ivec2 hi = glm::max(glm::ivec2(mDirty.z, mDirty.w), glm::ivec2(window.z, window.w)) - origin;
            if (gl != nullptr)
            {
                mBuffer.ClearBufferRect(*gl, lo.x, lo.y, hi.x - lo.x, hi.y - lo.y);
            }
            else
            {
                mBuffer.ClearBufferRect(lo.x, lo.y, hi.x - lo.x, hi.y - lo.y);
            }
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
