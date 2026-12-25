#ifndef _EDGE_LIGHTING_BASE_LUT_H_
#define _EDGE_LIGHTING_BASE_LUT_H_

#include "gl/texture-2d.h"
#include "gl/version-stamp.h"
#include <cstdint>

namespace EdgeLighting
{

    /// Base of the baked colour LUTs: owns the texture and its upload format.
    ///
    ///   - **RGBA8, never float**: edge devices often cannot sample float
    ///     textures, so LUTs bake on the CPU and quantise through
    ///     @c ColorUtils::ToByte. @ref Upload is the one place that names a
    ///     format.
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
        void Bind(int unit = 0) const { mTexture.Bind(unit); }

        /// Whether this LUT holds an image worth sampling: a texture name can exist,
        /// or outlive a context loss, with nothing uploaded to it.
        bool IsValid() const { return mTexture.IsValid() && HasUploaded(); }

        /// The raw texture name, for reading the image back
        /// (@c CaptureUtil::ReadTexture2D). Not for binding or writing.
        GLuint GetId() const { return mTexture.GetId(); }

        /// Which LUT this is and which image it holds: every @ref Upload bumps it,
        /// re-bakes and cross-fade frames alike. A pass that reads the texture names
        /// this in its key. The id moves with the texture.
        const Stamp &GetStamp() const { return mStamp; }

        /// The stamp's version; see @ref GetStamp.
        uint64_t GetVersion() const { return mStamp.GetVersion(); }

    protected:
        BaseLUT() = default;
        /// See the class comment.
        ~BaseLUT() = default;

        // Declaring the destructor suppresses these, and Texture2D is move-only.
        BaseLUT(BaseLUT &&) noexcept = default;
        BaseLUT &operator=(BaseLUT &&) noexcept = default;

        /// Whether the texture holds an upload made in the current context: false
        /// before the first and again after a context loss, so a subclass that gates
        /// its bake on this re-uploads by itself.
        bool HasUploaded() const { return mUploaded && mUploadedGeneration == GLContext::Generation(); }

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

            // Respecify only when there is no image in this context or the shape
            // changed: SetData reallocates the storage, and a cross-fade uploads a
            // same-sized ring every frame.
            const bool respecify = !HasUploaded() || width != mTextureWidth || height != mTextureHeight;
            if (respecify)
            {
                mTexture.SetData(data, width, height, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE);
                mTextureWidth = width;
                mTextureHeight = height;
            }
            else
            {
                mTexture.SetSubData(data, width, height, GL_RGBA, GL_UNSIGNED_BYTE);
            }
            if (respecify || wrapS != mTextureWrapS)
            {
                mTexture.SetParams(GL_LINEAR, GL_LINEAR, wrapS, GL_CLAMP_TO_EDGE);
                mTextureWrapS = wrapS;
            }
            mUploaded = true;
            mUploadedGeneration = GLContext::Generation();
            mStamp.Bump();

            glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTexture));
            glActiveTexture(static_cast<GLenum>(prevUnit));
        }

    private:
        Texture2D mTexture;
        /// Whether @ref Upload has put an image in @c mTexture.
        bool mUploaded = false;
        /// The context generation of the last @ref Upload; see @ref HasUploaded.
        uint64_t mUploadedGeneration = 0;
        /// See @ref GetStamp.
        Stamp mStamp;
        /// The shape in @c mTexture, so @ref Upload can tell a rewrite from a
        /// reallocation.
        int mTextureWidth = 0;
        int mTextureHeight = 0;
        /// The wrap last set; 0, no valid wrap, before the first upload. Every LUT
        /// today keeps one wrap for life.
        GLint mTextureWrapS = 0;
    };

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_BASE_LUT_H_
