#ifndef _EDGE_LIGHTING_SCALED_TARGET_H_
#define _EDGE_LIGHTING_SCALED_TARGET_H_

#include "buffer/shared-buffer.h"
#include "gl/pass-key.h"
#include <glm/glm.hpp>
#include <memory>
#include <vector>

namespace EdgeLighting
{
    /// What a layer's RenderOffscreen leaves for its Render in the same frame:
    /// whether it ran, and for which viewport. Render runs it itself when
    /// @ref FrameCore::NeedsPrepare.
    typedef struct FrameCore
    {
        bool prepared = false;  ///< RenderOffscreen ran for this frame and Render has not consumed it.
        glm::ivec2 viewport{0}; ///< The viewport it ran for.

        /// Start a frame, with nothing to composite yet.
        void Begin(const glm::ivec2 &viewportSize)
        {
            prepared = true;
            viewport = viewportSize;
        }

        /// Whether Render has to run the offscreen phase itself.
        bool NeedsPrepare(const glm::ivec2 &viewportSize) const
        {
            return !prepared || viewport != viewportSize;
        }
    } FrameCore;

    /// A layer whose offscreen phase draws one reduced-resolution buffer.
    typedef struct ScaledFrame : FrameCore
    {
        bool scaledReady = false; ///< The target holds this frame's image: the blit draws.
    } ScaledFrame;

    /// A reduced-resolution buffer: a @ref SharedBuffer (format tiers, windowed
    /// clear, version) and the @ref PassCache that says whether it already holds a
    /// pass's output. The neon, the lens flare and the spotlight each draw into
    /// one; the neon keeps its reuse keys elsewhere (NeonRectState) and leaves the
    /// cache unused.
    ///
    /// The blit is each layer's own, since each reads the buffer differently, and
    /// so is any rule that pins a layer's scale to 1.0.
    class ScaledTarget
    {
    public:
        typedef SharedBuffer::Format Format;

        /// The formats every reduced buffer uses, best first: half float, which keeps
        /// slow gradients to a fraction of a level so the blit can dither once per
        /// destination pixel, then RGBA8, where the pass has to dither.
        static std::vector<Format> DefaultFormats();

        /// @p name labels the buffer in log lines; @p consequence says what the
        /// fallback format costs. Creates no GL object.
        ScaledTarget(const char *name, std::vector<Format> formats, const char *consequence);

        ScaledTarget(const ScaledTarget &) = delete;
        ScaledTarget &operator=(const ScaledTarget &) = delete;

        /// A buffer's texels along one axis at @p scale of @p viewport px:
        /// truncated, and at least one.
        static int ExtentFor(int viewport, float scale);

        /// @ref ExtentFor on both axes: the size of a buffer covering the whole
        /// viewport at @p scale.
        static glm::ivec2 SizeFor(const glm::ivec2 &viewport, float scale);

        /// Size to @p texels, bind and clear it whole, and forget the reuse key until
        /// @ref Commit. Applies @ref PipelineState::Opaque through @p gl.
        /// @return false if no format allocates; nothing is bound then.
        bool Begin(GLState &gl, const glm::ivec2 &texels);

        /// SharedBuffer::BeginWrite with its window, origin and grid. Forgets the
        /// reuse key as the other @c Begin does.
        bool Begin(GLState &gl, const glm::ivec2 &texels, const glm::ivec4 &window, const glm::ivec2 &origin,
                   const glm::ivec2 &grid);

        /// Whether the buffer still holds what a pass would draw under @p key.
        /// @p bypass is the pass's verification bit, which forces a redraw.
        bool Reusable(const PassKey &key, bool bypass) const;

        /// Record that the pass drew under @p key.
        void Commit(const PassKey &key);

        /// Forget what the buffer holds, without freeing it.
        void Invalidate() { mCache.Invalidate(); }

        /// Delete the GL buffer (the tier stays) and forget what it held.
        void Release();

        /// See SharedBuffer::HoldsSubLevels.
        bool HoldsSubLevels() const { return mBuffer->HoldsSubLevels(); }

        /// The buffer itself, for what a layer does to it directly.
        SharedBuffer &Buffer() { return *mBuffer; }
        const SharedBuffer &Buffer() const { return *mBuffer; }
        SharedBuffer *operator->() { return mBuffer.get(); }
        const SharedBuffer *operator->() const { return mBuffer.get(); }

        /// The buffer as a shared pointer, for the registry.
        std::shared_ptr<SharedBuffer> Share() const { return mBuffer; }

    private:
        std::shared_ptr<SharedBuffer> mBuffer;
        PassCache mCache;
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_SCALED_TARGET_H_
