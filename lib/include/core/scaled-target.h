#ifndef _EDGE_LIGHTING_SCALED_TARGET_H_
#define _EDGE_LIGHTING_SCALED_TARGET_H_

#include "core/shared-buffer.h"
#include "gl/pass-key.h"
#include <glm/glm.hpp>
#include <memory>
#include <vector>

namespace EdgeLighting
{
    /// What a layer's offscreen phase leaves for its composite phase in the
    /// same frame, in the part the neon, the lens flare and the spotlight all
    /// keep: whether the phase ran for this frame and the viewport it ran for.
    /// A host that calls Render without RenderOffscreen (EdgeLightingEffect
    /// never does) gets the phase run first, when @ref NeedsPrepare.
    typedef struct FrameCore
    {
        bool prepared = false;  ///< RenderOffscreen ran for this frame and Render has not consumed it.
        glm::ivec2 viewport{0}; ///< The viewport it ran for.

        /// Start a frame: nothing to composite yet, which stays true on every
        /// early return of the phase.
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

    /// The one reduced-resolution target the neon, the lens flare and the
    /// spotlight draw into: a thin composition of a @ref SharedBuffer (the
    /// engine: format tiers, windowed clear, version) and a @ref PassCache (the
    /// reuse key). Nothing else is shared on purpose. The blit stays in each
    /// layer, because each reads the buffer differently (the neon applies a
    /// rect's cuts, the flare and the spotlight dither); whether a layer pins
    /// its scale to 1.0 (a clipped lamp) is the caller's policy, upstream of
    /// the target, which releases it.
    ///
    /// The neon does not use the PassCache inside: it takes only the format
    /// list and FrameCore, because its pass keys live in @c mOffscreen.cache
    /// and its buffer is a SharedBuffer registered with the effect.
    class ScaledTarget
    {
    public:
        typedef SharedBuffer::Format Format;

        /// The format list every reduced buffer uses, best first: half float,
        /// which holds the slow gradients of a glow, a haze or a cone to a
        /// fraction of a level (so a pass writes it undithered and a blit
        /// dithers once per destination pixel), then RGBA8 where half float
        /// cannot be rendered to (so the pass dithers too). See V32 in
        /// review-findings.md for why the order matters.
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

        /// Size to @p texels, bind and clear it whole - under
        /// @ref PipelineState::Opaque applied through @p gl, which stays applied
        /// for the draw - and forget the reuse key: a buffer being rewritten describes nothing until Commit.
        /// @return false if no format allocates; nothing is bound then.
        bool Begin(GLState &gl, const glm::ivec2 &texels);
        bool Begin(const glm::ivec2 &texels); ///< For a layer not yet on the state cache; see SharedBuffer::BeginWrite.

        /// SharedBuffer::BeginWrite with its window, origin and grid, for a
        /// producer that clears and draws a part of a larger grid (the neon).
        /// Forgets the reuse key as @ref Begin does.
        bool Begin(GLState &gl, const glm::ivec2 &texels, const glm::ivec4 &window, const glm::ivec2 &origin,
                   const glm::ivec2 &grid);
        bool Begin(const glm::ivec2 &texels, const glm::ivec4 &window, const glm::ivec2 &origin, const glm::ivec2 &grid);

        /// Whether the buffer still holds what a pass would draw under @p key:
        /// allocated, committed under an equal key, and @p bypass (the pass's
        /// verification bit) not set.
        bool Reusable(const PassKey &key, bool bypass) const;

        /// Record that the pass drew under @p key.
        void Commit(const PassKey &key);

        /// Forget what the buffer holds, without freeing it.
        void Invalidate() { mCache.Invalidate(); }

        /// Delete the GL buffer (the tier stays) and forget what it held.
        void Release();

        /// Whether the format the buffer is in keeps sub-level steps, so that a
        /// pass writes it undithered; false for the 8-bit fallback, where the
        /// pass must dither into it too.
        bool HoldsSubLevels() const { return mBuffer->HoldsSubLevels(); }

        /// The engine, for what a layer does to it directly.
        SharedBuffer &Buffer() { return *mBuffer; }
        const SharedBuffer &Buffer() const { return *mBuffer; }
        SharedBuffer *operator->() { return mBuffer.get(); }
        const SharedBuffer *operator->() const { return mBuffer.get(); }

        /// The engine as a shared pointer, for a registry that holds it.
        std::shared_ptr<SharedBuffer> Share() const { return mBuffer; }

    private:
        std::shared_ptr<SharedBuffer> mBuffer;
        PassCache mCache;
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_SCALED_TARGET_H_
