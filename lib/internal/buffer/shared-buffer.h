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
    /// One layer's offscreen image, shared with the other renderers: the GL
    /// buffer itself and the state that says what it holds. The producer draws
    /// into it as part of its own frame; readers sample it. Nothing is drawn
    /// for a reader and nothing is copied.
    ///
    /// Owned by shared pointer between the producer and the effect's
    /// @ref SharedBufferRegistry, so a reader never holds a dangling one: a producer
    /// that goes away releases the GL buffer and leaves the object not ready.
    ///
    /// @par The contract a reader relies on
    ///   - It covers the WHOLE viewport it was drawn for (@ref GetViewport): a
    ///     fragment of a pass drawn at that viewport finds its own pixel at
    ///     <tt>uv = gl_FragCoord.xy / viewport</tt>.
    ///   - Colour attachment 0, filtered GL_LINEAR, clamped to its edge.
    ///   - @ref IsReady holds this frame's image from the end of the
    ///     producer's offscreen phase (BaseRenderer::RenderOffscreen), which
    ///     the effect runs for every layer before any layer composites - so a
    ///     reader's Render sees this frame's image wherever it sits in the
    ///     layer order.
    ///   - @ref GetVersion moves whenever the producer redraws it, so an
    ///     unchanged version means unchanged texels - of THIS buffer: two
    ///     buffers' versions are unrelated, and a buffer is told from another
    ///     by @ref GetId, never by its address.
    /// A reader binds it and samples it, and nothing else: the write side of
    /// this class is the producer's alone, and a reader holds it const.
    ///
    /// @par Writes
    /// The producer allocates and clears it through @ref BeginWrite, which
    /// keeps the format tier, the version and which texels may hold anything
    /// but 0 - so a write clears only the window it draws into and the one the
    /// last write drew, rather than the whole viewport-sized buffer.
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
            /// Whether the format keeps steps finer than one 8-bit level, so a
            /// pass may write it undithered and leave the dither to the blit
            /// that reads it back. False for the 8-bit fallback, where the
            /// pass has to dither into the buffer as well.
            bool holdsSubLevels = false;
        } Format;

        /// @p name labels the buffer in log messages. @p formats in preference
        /// order, best first: each allocation walks them from the best one the
        /// driver has not yet refused. @p consequence says, in the log line a
        /// fallback writes, what the next format costs. Creates no GL object.
        SharedBuffer(const char *name, std::vector<Format> formats, const char *consequence);

        SharedBuffer(const SharedBuffer &) = delete;
        SharedBuffer &operator=(const SharedBuffer &) = delete;

        /// A verification hook, in the style of ShaderProgram::SetResolveObserver:
        /// the library never sets it. While @p refuse is set, a format it
        /// returns true for is treated as one the driver refused, so the tier
        /// walk falls to the next format - which is how a tool reaches the
        /// 8-bit fallback (where the flare and the spotlight dither into the
        /// buffer) on a driver that renders half float. nullptr clears it.
        typedef bool (*FormatRefuser)(GLint internalFormat);
        static void SetFormatRefuser(FormatRefuser refuse);
        /// Whether the hook, if set, refuses @p internalFormat.
        static bool IsFormatRefused(GLint internalFormat);

        // --- Read: any renderer ----------------------------------------------

        /// Whether the format the buffer is in (the tier a write would use,
        /// before the first one) holds sub-level steps: the producer's pass
        /// dithers into the buffer iff this is false.
        bool HoldsSubLevels() const
        {
            return !mFormats.empty() && mFormats[std::min(mTier, mFormats.size() - 1)].holdsSubLevels;
        }

        /// Whether the buffer holds this frame's image.
        bool IsReady() const override { return mReady && mBuffer.IsValid(); }

        /// Bind colour attachment 0 to texture unit @p unit.
        void BindTexture(GLuint unit) const { mBuffer.BindTexture(unit); }

        /// The GL texture name of attachment 0; 0 while unallocated. For a
        /// reader that has to attach it elsewhere (a read-back); bind it with
        /// @ref BindTexture to sample it.
        uint32_t GetTextureId() const override { return mBuffer.GetTextureId(); }

        /// The buffer's size, texels.
        glm::ivec2 GetTexels() const override { return glm::ivec2(mBuffer.GetWidth(), mBuffer.GetHeight()); }

        /// The viewport it was drawn for, px: uv (0, 0) to (1, 1) spans it.
        glm::ivec2 GetViewport() const override { return mViewport; }

        /// Writes so far. Compared only for equality, and only between reads
        /// of the same buffer (@ref GetId): every buffer counts from 0.
        uint64_t GetVersion() const override { return mVersion; }

        /// Which buffer this is: unique among every SharedBuffer the process
        /// ever made, so a key of (id, version) cannot match a buffer that
        /// replaced a destroyed one. Its address can: a buffer freed and a new
        /// one made at the same place, written as often, read as the old one
        /// - which kept a removed neon rect in the combined buffer
        /// (NeonRenderer's combine key, mCombineCache).
        uint64_t GetId() const override { return mId; }

        /// The window of the last write, x0, y0, x1, y1, in the texels of the GRID
        /// (@ref GetGrid) - not the buffer's own, which differ by
        /// @ref GetOrigin "GetOrigin": every grid texel outside it is 0. In grid
        /// texels so that a reader, and the neon's combine pass, which draws only
        /// this part of each buffer into one that is a whole grid, never has to
        /// know whether a buffer is the grid or a window of it. Meaningful while
        /// @ref IsReady.
        glm::ivec4 GetWriteWindow() const { return mDirty; }

        /// The texel grid the buffer is a part of: the texels of the whole
        /// viewport at the producer's scale. @ref GetTexels for a buffer that
        /// covers it all.
        glm::ivec2 GetGrid() const override { return mGrid; }

        /// The grid texel the buffer's texel (0, 0) is: (0, 0) for a buffer
        /// that covers the grid, the window's corner for one sized to a window
        /// of it (the neon's instances once several rects draw).
        glm::ivec2 GetOrigin() const override { return mOrigin; }

        /// Whether the buffer covers the whole grid, so that it holds the image
        /// of the whole viewport and a reader's uv is its pixel over the
        /// viewport. Only such a buffer may be handed out as the neon's
        /// shared buffer.
        bool IsGridWide() const override { return mOrigin == glm::ivec2(0) && GetTexels() == mGrid; }

        // --- Write: the producer alone ---------------------------------------

        /// Size the buffer to @p texels in the best format left, bind it, and
        /// clear what may hold anything but 0: @p window - [x0, x1) x [y0, y1)
        /// texels, as x0, y0, x1, y1, where this write draws - and the last
        /// write's window, or the whole buffer when its texels are undefined
        /// (fresh, reallocated or released). Moves the version.
        ///
        /// Applies @ref PipelineState::Opaque through @p gl first - scissor,
        /// blend and mask all off or open - and leaves it applied for the
        /// caller's draw: the buffer is the caller's viewport at a reduced
        /// scale, so a host scissor in window px would land on the wrong
        /// texels. The clear's own scissor goes through @p gl and is put back.
        /// @return false if no format allocates, in which case nothing is bound
        ///         - binding then would bind the CALLER's framebuffer - and the
        ///         caller must draw nothing.
        ///
        /// A buffer that covers only a window of a larger grid (@p grid
        /// texels, the viewport's at the producer's scale) says where it sits:
        /// @p origin is the grid texel of its texel (0, 0). @p window is
        /// always in GRID texels, and so is what @ref GetWriteWindow returns.
        /// The buffer is left bound with the viewport set to the WHOLE grid
        /// shifted by minus @p origin, so a draw through the grid's own
        /// projection rasterises exactly as it would into a grid-sized buffer
        /// and only the target texel moves, by the integer @p origin. A change
        /// of origin leaves the texels undefined (they were another window's),
        /// so the clear is whole. @p grid 0 means @p texels, @p origin 0 the
        /// corner: a buffer that covers its grid.
        bool BeginWrite(GLState &gl, const glm::ivec2 &texels, const glm::ivec4 &window,
                        const glm::ivec2 &origin = glm::ivec2(0), const glm::ivec2 &grid = glm::ivec2(0));

        /// Redraw parts of a buffer that covers its grid and keep the rest:
        /// bind it and move the version, clearing nothing. The caller clears
        /// (@ref ClearTexels) and draws each part that changed. @p window is
        /// the box of everything that may be non-zero AFTER those draws, which
        /// is what a later write's clear and a reader of @ref GetWriteWindow
        /// go by.
        /// @return false, having bound nothing, when the buffer does not hold
        ///         a defined image of @p texels: write it whole instead.
        bool BeginUpdate(GLState &gl, const glm::ivec2 &texels, const glm::ivec4 &window);

        /// Clear @p box (x0, y0, x1, y1 texels) of the buffer bound by
        /// @ref BeginUpdate.
        void ClearTexels(GLState &gl, const glm::ivec4 &box) const
        {
            mBuffer.ClearBufferRect(gl, box.x, box.y, box.z - box.x, box.w - box.y);
        }

        /// Treat the texels as undefined: the next @ref BeginWrite clears the
        /// whole buffer rather than two windows. Moves nothing else. For
        /// verification (NeonBypass::CLEAR) - a producer never needs it.
        void ForgetContents() { mDirtyKnown = false; }

        /// This frame's image is in the buffer, drawn or kept from an earlier
        /// frame, for a viewport of @p viewport px.
        void MarkReady(const glm::ivec2 &viewport);

        /// The buffer holds nothing to read this frame: the layer drew no
        /// image, or a pass failed.
        void MarkNotReady() { mReady = false; }

        /// Delete the GL buffer. Not ready, and the next write clears it whole.
        void Release();

        /// Start the format walk from the best format again. For a new GL
        /// context (the effect's OnContextLost): a refusal the old context
        /// made says nothing about the new one, which may render half float.
        /// The next write allocates in the best format the driver accepts.
        void ForgetFormatTier() { mTier = 0; }

    private:
        Framebuffer mBuffer;          ///< The image: one attachment.
        std::vector<Format> mFormats; ///< Candidate formats, best first.
        size_t mTier = 0;             ///< Index of the best format the driver has not refused. Advances only past a refusal a lower tier then survives (I116).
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
