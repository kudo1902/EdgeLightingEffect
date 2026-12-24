#ifndef _EDGE_LIGHTING_SHARED_BUFFER_VIEW_H_
#define _EDGE_LIGHTING_SHARED_BUFFER_VIEW_H_

#include <glm/glm.hpp>
#include <cstdint>

namespace EdgeLighting
{
    /// What a reader may ask of another layer's offscreen image
    /// (@ref SharedBufferRegistry::Find): whether it holds this frame, which GL
    /// texture it is, and how it is laid out. GL-free on purpose - the texture
    /// is a plain @c uint32_t name - so a host's renderer can include it with
    /// whatever GL header it uses. To sample the texture, the GL kit
    /// (@c gl/bind-shared-buffer.h) adds @c BindSharedBuffer(view, unit).
    ///
    /// An abstract interface rather than a copied struct: a reader keeps the
    /// handle across frames and must see the producer's CURRENT state (ready or
    /// not, its version), and the producer's buffer is the one object that
    /// knows it. Read-only: the producer's members (windowed clear, writes,
    /// the format tier) stay on the concrete @ref SharedBuffer.
    ///
    /// The buffer is the neon's reduced image over the whole viewport; uv =
    /// gl_FragCoord.xy / GetViewport(). See @ref SharedBufferId.
    class SharedBufferView
    {
    public:
        virtual ~SharedBufferView() = default;

        /// Whether the buffer holds this frame's image.
        virtual bool IsReady() const = 0;

        /// The GL texture name of attachment 0; 0 while unallocated.
        virtual uint32_t GetTextureId() const = 0;

        /// The buffer's size, texels.
        virtual glm::ivec2 GetTexels() const = 0;

        /// The viewport it was drawn for, px: uv (0, 0) to (1, 1) spans it.
        virtual glm::ivec2 GetViewport() const = 0;

        /// Writes so far. Compared only for equality, and only between reads
        /// of the same buffer (@ref GetId). 64 bits like @c Stamp: a 32-bit count laps
        /// in about two years of a bump per frame, and a lap landing on a key's stored
        /// version would be a stale frame.
        virtual uint64_t GetVersion() const = 0;

        /// Unique among every shared buffer the process ever made, so a key of
        /// (id, version) cannot match a buffer that replaced a destroyed one.
        virtual uint64_t GetId() const = 0;

        /// The texel grid the buffer is a part of: the texels of the whole
        /// viewport at the producer's scale.
        virtual glm::ivec2 GetGrid() const = 0;

        /// The grid texel the buffer's texel (0, 0) is.
        virtual glm::ivec2 GetOrigin() const = 0;

        /// Whether the buffer covers the whole grid, so a reader's uv is its
        /// pixel over the viewport. The buffer a reader finds is always one.
        virtual bool IsGridWide() const = 0;
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_SHARED_BUFFER_VIEW_H_
