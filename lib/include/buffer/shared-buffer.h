#ifndef _EDGE_LIGHTING_SHARED_BUFFER_H_
#define _EDGE_LIGHTING_SHARED_BUFFER_H_

#include "buffer/shared-buffer-view.h"
#include "gl/framebuffer.h"
#include <glm/glm.hpp>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace EdgeLighting
{
    /// One layer's offscreen image, shared with the other renderers: the GL buffer
    /// and the state that says what it holds. The producer draws it as part of its
    /// own frame; nothing is drawn or copied for a reader. Held by shared pointer
    /// between the producer and the effect's @ref SharedBufferRegistry, so a
    /// reader's never dangles: a producer that goes away leaves it not ready.
    ///
    /// @par What a reader relies on
    ///   - It covers the whole viewport it was drawn for: a pass drawn at that
    ///     viewport finds its pixel at <tt>uv = gl_FragCoord.xy / viewport</tt>.
    ///   - Colour attachment 0, GL_LINEAR, clamped to its edge.
    ///   - @ref IsReady is true from the end of the producer's RenderOffscreen,
    ///     which the effect runs for every layer before any layer's Render, so a
    ///     reader sees this frame's image wherever it sits in the layer order.
    ///   - An unchanged (@ref GetId, @ref GetVersion) means unchanged texels.
    ///
    /// @par Writes
    /// The producer writes through @ref BeginWrite, which clears only the windows
    /// this write and the last one draw into: every other texel is 0 already.
    class SharedBuffer : public SharedBufferView
    {
    public:
        /// A format the buffer may be allocated in.
        typedef struct Format
        {
            GLint internalFormat; ///< The sized internal format, e.g. GL_RGBA16F.
            GLenum format;        ///< The pixel format of a transfer, e.g. GL_RGBA.
            GLenum type;          ///< Its component type, e.g. GL_HALF_FLOAT.
            const char *name;     ///< For the fallback log line.
            /// Whether the format keeps steps finer than an 8-bit level, so a pass may
            /// write it undithered and leave the dither to the blit. False for the 8-bit
            /// fallback, where the pass dithers into the buffer.
            bool holdsSubLevels = false;
        } Format;

        /// @p name labels the buffer in log lines. @p formats, best first: each
        /// allocation starts at the best one the driver has not refused.
        /// @p consequence says, in the fallback's log line, what the next format
        /// costs. Creates no GL object.
        SharedBuffer(const char *name, std::vector<Format> formats, const char *consequence);

        SharedBuffer(const SharedBuffer &) = delete;
        SharedBuffer &operator=(const SharedBuffer &) = delete;

        /// A verification hook the library never sets: while @p refuse is set, a
        /// format it returns true for counts as refused by the driver, which is how a
        /// tool reaches the 8-bit fallback. nullptr clears it.
        typedef bool (*FormatRefuser)(GLint internalFormat);
        static void SetFormatRefuser(FormatRefuser refuse);
        /// Whether the hook, if set, refuses @p internalFormat.
        static bool IsFormatRefused(GLint internalFormat);

        // --- Read: any renderer ----------------------------------------------

        /// Whether the buffer's format holds sub-level steps: the producer's pass
        /// dithers into the buffer iff this is false.
        bool HoldsSubLevels() const
        {
            return !mFormats.empty() && mFormats[std::min(mTier, mFormats.size() - 1)].holdsSubLevels;
        }

        /// Whether the buffer holds this frame's image.
        bool IsReady() const override { return mReady && mBuffer.IsValid(); }

        /// Bind colour attachment 0 to texture unit @p unit.
        void BindTexture(GLuint unit) const { mBuffer.BindTexture(unit); }

        /// The GL texture name of attachment 0; 0 while unallocated.
        uint32_t GetTextureId() const override { return mBuffer.GetTextureId(); }

        /// The buffer's size, texels.
        glm::ivec2 GetTexels() const override { return glm::ivec2(mBuffer.GetWidth(), mBuffer.GetHeight()); }

        /// The viewport it was drawn for, px: uv (0, 0) to (1, 1) spans it.
        glm::ivec2 GetViewport() const override { return mViewport; }

        /// Writes so far. Compare for equality only, between reads of one buffer
        /// (@ref GetId).
        uint64_t GetVersion() const override { return mVersion; }

        /// Which buffer this is, unique for the process's life. Key on this, never on
        /// the address, which a new buffer may reuse.
        uint64_t GetId() const override { return mId; }

        /// The window of the last write (x0, y0, x1, y1) in the texels of the grid
        /// (@ref GetGrid), not the buffer's own: every grid texel outside it is 0.
        /// Meaningful while @ref IsReady.
        glm::ivec4 GetWriteWindow() const { return mDirty; }

        /// The texel grid the buffer is part of: the whole viewport at the producer's
        /// scale.
        glm::ivec2 GetGrid() const override { return mGrid; }

        /// The grid texel the buffer's texel (0, 0) is: non-zero for a buffer sized to
        /// a window of the grid, as the neon's are once several rects draw.
        glm::ivec2 GetOrigin() const override { return mOrigin; }

        /// Whether the buffer covers the whole grid. Only such a buffer may be handed
        /// to readers.
        bool IsGridWide() const override { return mOrigin == glm::ivec2(0) && GetTexels() == mGrid; }

        // --- Write: the producer alone ---------------------------------------

        /// Allocate a grid-wide buffer of @p texels in the best format left, or keep
        /// the one that is that already: how a producer learns, before it draws
        /// what the buffer is for, whether there will be one. A new allocation is
        /// not ready and moves the version. Binds nothing; costs no GL call when
        /// nothing changed.
        /// @return false if no format allocates.
        bool Reserve(const glm::ivec2 &texels);

        /// Size the buffer to @p texels in the best format left, bind it, and clear
        /// what may be non-zero: @p window, where this write draws, and the last
        /// write's window, or everything when the texels are undefined. Moves the
        /// version and applies @ref PipelineState::Opaque through @p gl, which stays
        /// applied for the caller's draw.
        ///
        /// A buffer covering only a window of a larger grid passes @p origin, the grid
        /// texel of its (0, 0), and @p grid, the grid's texels (0 means @p texels).
        /// @p window is always in grid texels. The viewport is left at the whole grid
        /// shifted by minus @p origin, so a draw through the grid's projection
        /// rasterises exactly as into a grid-sized buffer. A new origin clears
        /// everything.
        ///
        /// @return false if no format allocates: nothing is bound, so the caller must
        ///         draw nothing or it draws into the caller's framebuffer.
        bool BeginWrite(GLState &gl, const glm::ivec2 &texels, const glm::ivec4 &window,
                        const glm::ivec2 &origin = glm::ivec2(0), const glm::ivec2 &grid = glm::ivec2(0));

        /// Redraw parts of a grid-wide buffer and keep the rest: binds it and moves
        /// the version, clearing nothing. The caller clears (@ref ClearTexels) and
        /// draws each part that changed. @p window is the box of everything non-zero
        /// after those draws.
        /// @return false, having bound nothing, when the buffer holds no defined image
        ///         of @p texels: write it whole instead.
        bool BeginUpdate(GLState &gl, const glm::ivec2 &texels, const glm::ivec4 &window);

        /// Clear @p box (x0, y0, x1, y1 texels) of the buffer bound by
        /// @ref BeginUpdate.
        void ClearTexels(GLState &gl, const glm::ivec4 &box) const
        {
            mBuffer.ClearBufferRect(gl, box.x, box.y, box.z - box.x, box.w - box.y);
        }

        /// Treat the texels as undefined, so the next @ref BeginWrite clears
        /// everything. For verification (NeonBypass::CLEAR).
        void ForgetContents() { mDirtyKnown = false; }

        /// The buffer holds this frame's image, drawn or kept, for a viewport of
        /// @p viewport px.
        void MarkReady(const glm::ivec2 &viewport);

        /// The buffer holds nothing to read this frame.
        void MarkNotReady() { mReady = false; }

        /// Delete the GL buffer. Not ready, and the next write clears it whole.
        void Release();

        /// Start the format walk from the best format again, for a new GL context,
        /// which may render a format the old one refused.
        void ForgetFormatTier() { mTier = 0; }

    private:
        /// Size @c mBuffer, walking the formats. A reallocation or a failure
        /// leaves the contents undefined and the buffer not ready.
        bool allocate(const glm::ivec2 &texels);

        Framebuffer mBuffer;          ///< The image: one attachment.
        std::vector<Format> mFormats; ///< Candidate formats, best first.
        size_t mTier = 0;             ///< Index of the format last allocated; see WalkFormatTiers.
        std::string mConsequence;     ///< What a fallback costs, for its log line.
        glm::ivec2 mOrigin{0};        ///< See @ref GetOrigin.
        glm::ivec2 mGrid{0};          ///< See @ref GetGrid.
        glm::ivec4 mDirty{0};         ///< The last write's window: every texel outside it is 0 while @c mDirtyKnown.
        bool mDirtyKnown = false;     ///< False while the texels are undefined.
        glm::ivec2 mViewport{0};      ///< See @ref GetViewport.
        uint64_t mVersion = 0;        ///< See @ref GetVersion.
        uint64_t mId = 0;             ///< See @ref GetId. Set once, by the constructor.
        bool mReady = false;          ///< See @ref IsReady.
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_SHARED_BUFFER_H_
