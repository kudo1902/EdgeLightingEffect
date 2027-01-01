#ifndef _EDGE_LIGHTING_BASE_LUT_H_
#define _EDGE_LIGHTING_BASE_LUT_H_

#include "gl/texture-2d.h"
#include "gl/version-stamp.h"
#include <array>
#include <cstddef>
#include <cstdint>

namespace EdgeLighting
{

    /// Base of the baked colour LUTs: owns the texture and its upload format.
    ///
    ///   - **RGBA8, never float**: edge devices often cannot sample float
    ///     textures, so LUTs bake on the CPU and quantise through
    ///     @c ColorUtils::ToByte. @ref Upload is the one place that names a
    ///     format.
    ///   - **An upload never writes the texture it last wrote**: a frame still in
    ///     flight may be sampling it, and the driver then waits for the GPU. Uploads
    ///     go round @ref TEXTURE_COUNT textures, each made when first reached, so a
    ///     LUT uploaded once owns one.
    ///   - **The texture is a derived value**: only @ref Upload writes it, not
    ///     even a subclass otherwise, so it always holds the last bake.
    ///
    /// Not polymorphic: the protected, non-virtual destructor makes deleting
    /// through a @c BaseLUT* a compile error.
    class BaseLUT
    {
    public:
        /// Bind for sampling. Until the first @ref Upload there is no image behind
        /// it: see @ref IsValid.
        void Bind(int unit = 0) const { current().texture.Bind(unit); }

        /// Whether this LUT holds an image worth sampling: a texture name can exist,
        /// or outlive a context loss, with nothing uploaded to it.
        bool IsValid() const { return current().texture.IsValid() && HasUploaded(); }

        /// The raw texture name, for reading the image back
        /// (@c CaptureUtil::ReadTexture2D). Not for binding or writing, nor for
        /// keeping: the next @ref Upload moves to another texture.
        GLuint GetId() const { return current().texture.GetId(); }

        /// Which LUT this is and which image it holds: every @ref Upload bumps it,
        /// re-bakes and cross-fade frames alike. A pass that reads the texture names
        /// this in its key. The id moves with the LUT.
        const Stamp &GetStamp() const { return mStamp; }

        /// The stamp's version; see @ref GetStamp.
        uint64_t GetVersion() const { return mStamp.GetVersion(); }

    protected:
        BaseLUT() = default;
        ~BaseLUT() = default; // Protected and non-virtual: see the class comment.
        // Declaring the destructor suppresses these, and Texture2D is move-only.
        BaseLUT(BaseLUT &&) noexcept = default;
        BaseLUT &operator=(BaseLUT &&) noexcept = default;

        /// Whether the texture holds an upload made in the current context: false
        /// before the first and again after a context loss, so a subclass that gates
        /// its bake on this re-uploads by itself.
        bool HasUploaded() const { return current().HoldsImage(); }

        /// Upload one baked RGBA8 image and set the sampling: LINEAR, V clamped.
        /// Puts back the active texture unit and unit 0's binding, so a bake may run
        /// between a pass's binds and its draw.
        ///
        /// @param data   @p width * @p height * 4 bytes, RGBA8.
        /// @param wrapS  @c GL_REPEAT for a cyclic ring, @c GL_CLAMP_TO_EDGE for
        ///               spans laid head-to-tail.
        void Upload(const unsigned char *data, int width, int height, GLint wrapS)
        {
            GLint prevUnit = GL_TEXTURE0;
            glGetIntegerv(GL_ACTIVE_TEXTURE, &prevUnit);
            // Unit 0 is the one Texture2D::Bind is about to overwrite.
            glActiveTexture(GL_TEXTURE0);
            GLint prevTexture = 0;
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTexture);

            if (HasUploaded())
            {
                mCurrent = (mCurrent + 1) % TEXTURE_COUNT;
            }
            Slot &slot = mSlots[mCurrent];

            // Respecify only when the slot has no image in this context or its shape
            // changed: SetData reallocates the storage, and a cross-fade uploads a
            // same-sized ring every frame. Respecifying at the same size is no way
            // round the wait either: Apple's driver keeps the storage.
            const bool respecify = !slot.HoldsImage() || width != slot.width || height != slot.height;
            if (respecify)
            {
                slot.texture.SetData(data, width, height, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE);
                slot.width = width;
                slot.height = height;
            }
            else
            {
                slot.texture.SetSubData(data, width, height, GL_RGBA, GL_UNSIGNED_BYTE);
            }
            if (respecify || wrapS != slot.wrapS)
            {
                slot.texture.SetParams(GL_LINEAR, GL_LINEAR, wrapS, GL_CLAMP_TO_EDGE);
                slot.wrapS = wrapS;
            }
            slot.uploaded = true;
            slot.generation = GLContext::Generation();
            mStamp.Bump();

            glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTexture));
            glActiveTexture(static_cast<GLenum>(prevUnit));
        }

    private:
        /// How many textures the uploads go round: the frame being written and the
        /// two a driver usually keeps in flight behind it.
        static constexpr size_t TEXTURE_COUNT = 3;

        /// One texture and the image it holds.
        typedef struct Slot
        {
            Texture2D texture;
            bool uploaded = false;   ///< @ref Upload has put an image in it...
            uint64_t generation = 0; ///< ...in this context generation.
            int width = 0;           ///< The image's shape, to tell a rewrite from a reallocation.
            int height = 0;
            GLint wrapS = 0; ///< The wrap last set; 0, no valid wrap, before the first upload.

            /// Whether the image is there in the current context.
            bool HoldsImage() const { return uploaded && generation == GLContext::Generation(); }
        } Slot;

        /// The slot last uploaded: the one sampled.
        const Slot &current() const { return mSlots[mCurrent]; }

        std::array<Slot, TEXTURE_COUNT> mSlots;
        size_t mCurrent = 0;
        /// See @ref GetStamp.
        Stamp mStamp;
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_BASE_LUT_H_
