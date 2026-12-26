#ifndef _EDGE_LIGHTING_FRAMEBUFFER_H_
#define _EDGE_LIGHTING_FRAMEBUFFER_H_

#include "core/gl-context.h"
#include "gl/gl-header.h"
#include "gl/gl-state.h"
#include "gl/pixel-store-scope.h"
#include "gl/version-stamp.h"
#include "renderer/frame-context.h"
#include "util/log-util.h"
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace EdgeLighting
{
    /// RAII wrapper around a GL framebuffer and its colour attachment(s): one by
    /// default, up to @ref MAX_COLOR_ATTACHMENTS, all of one size, format and
    /// filter (RGBA8 / LINEAR unless @ref Resize is told otherwise). Move-only;
    /// name it (@c Framebuffer mFoo{"MyPass.Foo"};) so log lines say which.
    ///
    /// @code
    ///     mBuffer.Resize(w, h);   // no-op when nothing changed
    ///     mBuffer.Bind();         // sets the framebuffer AND the viewport
    ///     // ... draw ...
    ///     RestoreTarget(ctx);     // the target from the FrameContext, never 0
    ///     mBuffer.BindTexture(0); // sample it in the next pass
    /// @endcode
    ///
    /// After a context loss (@ref GLContext) the FBO and its textures are
    /// forgotten, never deleted, the first time anything asks; the object then
    /// reads as never allocated and its stamp is renewed.
    class Framebuffer
    {
    public:
        Framebuffer() = default;

        explicit Framebuffer(const char *name)
            : mName(name ? name : "unnamed") {}

        ~Framebuffer() { destroy(); }

        Framebuffer(const Framebuffer &) = delete;
        Framebuffer &operator=(const Framebuffer &) = delete;

        /// Largest attachment count @ref Resize accepts, below the 4 draw buffers
        /// GLES 3.0 guarantees.
        static constexpr int MAX_COLOR_ATTACHMENTS = 3;

        Framebuffer(Framebuffer &&other) noexcept
            : mFbo(other.mFbo),
              mGeneration(other.mGeneration),
              mAttachmentCount(other.mAttachmentCount),
              mWidth(other.mWidth),
              mHeight(other.mHeight),
              mInternalFormat(other.mInternalFormat),
              mFilter(other.mFilter),
              mName(std::move(other.mName)),
              mStamp(std::move(other.mStamp)),
              mLoggedFailures(std::move(other.mLoggedFailures)),
              mLoggedFailuresGeneration(other.mLoggedFailuresGeneration)
        {
            for (int i = 0; i < MAX_COLOR_ATTACHMENTS; ++i)
            {
                mTextures[i] = other.mTextures[i];
                other.mTextures[i] = 0;
            }
            other.mFbo = 0;
            other.mAttachmentCount = 1;
            other.mWidth = 0;
            other.mHeight = 0;
        }

        Framebuffer &operator=(Framebuffer &&other) noexcept
        {
            if (this != &other)
            {
                destroy();
                mFbo = other.mFbo;
                mGeneration = other.mGeneration;
                for (int i = 0; i < MAX_COLOR_ATTACHMENTS; ++i)
                {
                    mTextures[i] = other.mTextures[i];
                    other.mTextures[i] = 0;
                }
                mAttachmentCount = other.mAttachmentCount;
                mWidth = other.mWidth;
                mHeight = other.mHeight;
                mInternalFormat = other.mInternalFormat;
                mFilter = other.mFilter;
                mName = std::move(other.mName);
                mStamp = std::move(other.mStamp);
                mLoggedFailures = std::move(other.mLoggedFailures);
                mLoggedFailuresGeneration = other.mLoggedFailuresGeneration;
                other.mFbo = 0;
                other.mAttachmentCount = 1;
                other.mWidth = 0;
                other.mHeight = 0;
            }
            return *this;
        }

        /// Allocates or resizes the attachment(s) to @p width x @p height; a no-op
        /// when the size, format, filter and attachment count all match, so it is
        /// safe every frame. A change of any of them reallocates. A failure is
        /// logged once per format, with the FBO's name, until an allocation
        /// succeeds: a caller may ask again every frame.
        ///
        /// @p colorAttachments (1 to @ref MAX_COLOR_ATTACHMENTS) are attached at
        /// @c GL_COLOR_ATTACHMENT0 + i, with @c glDrawBuffers set once at creation
        /// above 1. Out of range is refused, not clamped, as is a driver reporting
        /// fewer draw buffers.
        /// @warning Every attachment takes the one blend state (GLES 3.0 has no
        ///          per-attachment blend), so a pass writing DATA draws unblended.
        /// @note Leaves the draw framebuffer binding as it found it, failure
        ///       included - never 0, which under an @c OffscreenCapture is not the
        ///       caller's target.
        /// @return @c true on success (or no-op); @c false on failure.
        bool Resize(int width, int height,
                    GLint internalFormat = GL_RGBA8, GLenum format = GL_RGBA,
                    GLenum type = GL_UNSIGNED_BYTE, GLint filter = GL_LINEAR,
                    int colorAttachments = 1)
        {
            forgetIfStale();
            if (width <= 0 || height <= 0)
            {
                LOG_E("Framebuffer[%s]: invalid size %dx%d requested.", mName.c_str(), width, height);
                return false;
            }
            if (colorAttachments < 1 || colorAttachments > MAX_COLOR_ATTACHMENTS)
            {
                LOG_E("Framebuffer[%s]: invalid attachment count %d requested (1-%d).",
                      mName.c_str(), colorAttachments, MAX_COLOR_ATTACHMENTS);
                return false;
            }

            if (mFbo != 0 && width == mWidth && height == mHeight &&
                internalFormat == mInternalFormat && filter == mFilter &&
                colorAttachments == mAttachmentCount)
            {
                return true;
            }

            // Past the early-out, so this is the allocation path and never a
            // per-frame query. Both limits matter: attachments beyond
            // GL_MAX_COLOR_ATTACHMENTS cannot be attached, and draw buffers
            // beyond GL_MAX_DRAW_BUFFERS cannot be written. A conforming driver
            // passes trivially (see MAX_COLOR_ATTACHMENTS); this is for one
            // that does not, which should fail here, visibly, rather than
            // render with outputs silently dropped.
            if (colorAttachments > 1)
            {
                GLint maxAttachments = 0;
                GLint maxDrawBuffers = 0;
                glGetIntegerv(GL_MAX_COLOR_ATTACHMENTS, &maxAttachments);
                glGetIntegerv(GL_MAX_DRAW_BUFFERS, &maxDrawBuffers);
                if (colorAttachments > maxAttachments || colorAttachments > maxDrawBuffers)
                {
                    if (isNewFailure(internalFormat))
                    {
                        LOG_E("Framebuffer[%s]: %d attachments requested, driver allows %d attachments / %d draw buffers.",
                              mName.c_str(), colorAttachments, maxAttachments, maxDrawBuffers);
                    }
                    return false;
                }
            }

            // Saved before the first bind below and restored on every exit -
            // see the @note above. Read as the DRAW binding, which is what
            // glBindFramebuffer(GL_FRAMEBUFFER, ...) writes.
            GLint prevFbo = 0;
            glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
            // A caller resizing the FBO it currently has bound leaves us
            // holding a name destroy() is about to delete; restoring that would
            // bind a deleted object. GL drops the binding to 0 in that case, so
            // follow it there.
            if (static_cast<GLuint>(prevFbo) == mFbo)
            {
                prevFbo = 0;
            }

            destroy();

            mGeneration = GLContext::Generation();
            glGenTextures(colorAttachments, mTextures);
            // With a host's unpack buffer bound the null pointer below would be an
            // offset into it, and the allocation would fail or copy from it.
            const PixelStoreScope pixelStore(PixelStoreScope::Direction::UNPACK);
            for (int i = 0; i < colorAttachments; ++i)
            {
                glBindTexture(GL_TEXTURE_2D, mTextures[i]);
                glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, width, height, 0, format, type, nullptr);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            }

            glGenFramebuffers(1, &mFbo);
            glBindFramebuffer(GL_FRAMEBUFFER, mFbo);
            for (int i = 0; i < colorAttachments; ++i)
            {
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + i, GL_TEXTURE_2D, mTextures[i], 0);
            }
            // One attachment keeps GL's default draw buffer (attachment 0), so
            // that FBO is byte for byte the one this class always built.
            if (colorAttachments > 1)
            {
                static_assert(MAX_COLOR_ATTACHMENTS == 3,
                              "list one GL_COLOR_ATTACHMENTn per attachment below");
                const GLenum drawBuffers[MAX_COLOR_ATTACHMENTS] = {
                    GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_COLOR_ATTACHMENT2};
                glDrawBuffers(colorAttachments, drawBuffers);
            }

            GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
            glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));

            if (status != GL_FRAMEBUFFER_COMPLETE)
            {
                if (isNewFailure(internalFormat))
                {
                    LOG_E("Framebuffer[%s] incomplete after resize to %dx%d (format=0x%x, status=0x%x); "
                          "not logged again until an allocation succeeds.",
                          mName.c_str(), width, height, static_cast<unsigned>(internalFormat), status);
                }
                destroy();
                return false;
            }

            mWidth = width;
            mHeight = height;
            mInternalFormat = internalFormat;
            mFilter = filter;
            mAttachmentCount = colorAttachments;
            mLoggedFailures.clear();
            mStamp.Bump();
            LOG_I("Framebuffer[%s] sized to %dx%d (id=%u, tex=%u, attachments=%d).",
                  mName.c_str(), mWidth, mHeight, mFbo, mTextures[0], mAttachmentCount);
            return true;
        }

        /// Free the FBO and its attachment(s), back to a fresh construction's state;
        /// a no-op when nothing is allocated, so an owner may call it whenever its
        /// gate says the buffer is not wanted. The next @ref Resize re-arms it.
        /// @note Deleting the BOUND framebuffer reverts the binding to 0, which is
        ///       not the caller's target under an @c OffscreenCapture: call it
        ///       outside a pass.
        void Release()
        {
            forgetIfStale();
            if (mFbo == 0 && mTextures[0] == 0)
            {
                return;
            }
            LOG_I("Framebuffer[%s] released (id=%u, tex=%u, was %dx%d, attachments=%d).",
                  mName.c_str(), mFbo, mTextures[0], mWidth, mHeight, mAttachmentCount);
            destroy();
        }

        /// Activates this framebuffer for rendering and sets the GL viewport
        /// to match its dimensions. Caller is expected to clear if desired.
        ///
        /// @note Viewport travels with the target on purpose - a bound target
        ///       without a matching viewport is a half-configured state. A pass
        ///       that calls this must therefore restore BOTH (see
        ///       @ref GetBoundId / @ref BindId for the framebuffer half).
        ///       The library's passes restore both halves from the
        ///       @ref FrameContext (@ref RestoreTarget), so neither is a query.
        void Bind() const
        {
            forgetIfStale();
            glBindFramebuffer(GL_FRAMEBUFFER, mFbo);
            glViewport(0, 0, mWidth, mHeight);
        }

        /// Clear every colour attachment, transparent black by default, with
        /// @c glClearBufferfv (no global clear colour touched). Does nothing with no
        /// attachment (a failed @ref Resize).
        /// @pre @ref Bind has run: a clear acts on whatever is bound. The scissor
        ///      still applies, so apply a state with it off
        ///      (@ref PipelineState::Opaque) around the whole excursion.
        void ClearBuffer(GLfloat r = 0.0f, GLfloat g = 0.0f,
                         GLfloat b = 0.0f, GLfloat a = 0.0f) const
        {
            if (!IsValid())
            {
                return;
            }

            // Draw buffer i is attachment i - see Resize - so this reaches each
            // of them. One attachment is the one call this always made.
            const GLfloat rgba[4] = {r, g, b, a};
            for (int i = 0; i < mAttachmentCount; ++i)
            {
                glClearBufferfv(GL_COLOR, i, rgba);
            }
        }

        /// @ref ClearBuffer, but only over [x, x + width) x [y, y + height)
        /// of each attachment, in texels: through the scissor, which goes
        /// through @p gl like every other piece of state - switched on with
        /// this box for the clear and back to what @p gl held before - the
        /// test and the box - so the cache stays true and no query is made. The clear is bound by
        /// the colour mask @p gl holds: the caller applies the state it wants
        /// written first. Bind first, as for ClearBuffer. Nothing for an empty
        /// rect.
        void ClearBufferRect(GLState &gl, GLint x, GLint y, GLsizei width, GLsizei height, GLfloat r = 0.0f,
                             GLfloat g = 0.0f, GLfloat b = 0.0f, GLfloat a = 0.0f) const
        {
            if (!IsValid() || width <= 0 || height <= 0)
            {
                return;
            }
            if (!gl.IsKnown())
            {
                gl.Apply(PipelineState::Opaque());
            }
            const PipelineState before = gl.GetCurrent();
            const bool boxKnown = gl.IsBoxKnown();
            gl.Apply(before.WithScissor(x, y, width, height));
            ClearBuffer(r, g, b, a);
            if (boxKnown)
            {
                gl.Restore(before); // the box too, even while the test is off: as found.
            }
            else
            {
                gl.Apply(before); // no box to put back: this state never knew the host's
            }
        }

        /// Restores the default framebuffer. Does NOT touch the viewport - the
        /// caller is responsible for setting it back to the window size.
        ///
        /// Prefer @ref GetBoundId + @ref BindId in a multi-pass renderer:
        /// "the target I started on" is not always the default framebuffer
        /// (an offscreen frame capture makes it a real FBO).
        static void BindDefault()
        {
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        }

        /// The id bound for DRAWING (0 is the window's default framebuffer). A
        /// state query, which can stall a tiler: the effect asks it once per frame
        /// and hands the answer to every renderer in the @ref FrameContext.
        /// Never replace it with @ref BindDefault "BindDefault": under an
        /// @c OffscreenCapture the target is a real FBO.
        static GLuint GetBoundId()
        {
            GLint id = 0;
            glGetIntegerv(GL_FRAMEBUFFER_BINDING, &id);
            return static_cast<GLuint>(id);
        }

        /// Binds a raw framebuffer id for both reading and drawing. Inverse of
        /// @ref GetBoundId "GetBoundId": pair them to save and restore the caller's
        /// target around an offscreen pass. Does NOT touch the viewport.
        static void BindId(GLuint id)
        {
            glBindFramebuffer(GL_FRAMEBUFFER, id);
        }

        /// Binds colour attachment @p attachment (default 0) to texture unit
        /// @p unit (default GL_TEXTURE0) for sampling in a subsequent pass. An
        /// attachment this framebuffer does not have binds texture 0, so a
        /// bad index samples black rather than another attachment. A sampler
        /// object on the unit is unbound, as by @ref Texture2D::Bind.
        void BindTexture(GLuint unit = 0, int attachment = 0) const
        {
            glActiveTexture(GL_TEXTURE0 + unit);
            glBindTexture(GL_TEXTURE_2D, GetTextureId(attachment));
            glBindSampler(unit, 0);
        }

        bool IsValid() const
        {
            forgetIfStale();
            return mFbo != 0;
        }
        /// Which allocation this is. THE RULE: the stamp moves whenever the
        /// storage changes or goes - each (re)allocation in @ref Resize, and
        /// every destruction (@ref Release, a failed Resize, the destructor) of
        /// storage that existed - and never on a draw. The CONTENT of the image is the
        /// drawing pass's to version (@ref ProducedImage); a reallocation
        /// is named here because the old texels are gone.
        const Stamp &GetStamp() const { return mStamp; }
        uint64_t GetVersion() const { return mStamp.GetVersion(); }

        int GetWidth() const
        {
            forgetIfStale();
            return mWidth;
        }
        int GetHeight() const
        {
            forgetIfStale();
            return mHeight;
        }
        GLuint GetId() const
        {
            forgetIfStale();
            return mFbo;
        }

        /// The internal format currently backing the attachment, valid only
        /// while @ref IsValid. Exposed so a caller that wants a preferred
        /// format with a fallback can ask what it actually GOT rather than
        /// tracking that itself: re-requesting the preferred format after the
        /// driver refused it would churn the texture + FBO once per frame,
        /// because @ref Resize treats a format change as a reallocation and
        /// @c destroy resets this to the default on the failure path.
        GLint GetInternalFormat() const
        {
            forgetIfStale();
            return mInternalFormat;
        }
        /// Texture name of colour attachment @p attachment, or 0 if this
        /// framebuffer has no such attachment.
        GLuint GetTextureId(int attachment = 0) const
        {
            forgetIfStale();
            return (attachment >= 0 && attachment < mAttachmentCount) ? mTextures[attachment] : 0;
        }
        /// How many colour attachments the current allocation has: 1 unless a
        /// @ref Resize asked for more, and 1 again after @ref Release.
        int GetAttachmentCount() const
        {
            forgetIfStale();
            return mAttachmentCount;
        }
        const char *GetName() const { return mName.c_str(); }
        void SetName(const char *name) { mName = name ? name : "unnamed"; }

    private:
        /// Whether a failure to allocate @p internalFormat has not been logged since
        /// the last success or in this context; it counts as logged from here on.
        bool isNewFailure(GLint internalFormat)
        {
            if (mLoggedFailuresGeneration != GLContext::Generation())
            {
                mLoggedFailures.clear();
                mLoggedFailuresGeneration = GLContext::Generation();
            }
            if (std::find(mLoggedFailures.begin(), mLoggedFailures.end(), internalFormat) != mLoggedFailures.end())
            {
                return false;
            }
            mLoggedFailures.push_back(internalFormat);
            return true;
        }

        /// Names from a lost context are forgotten, never deleted, and the
        /// object goes back to the state of one never allocated.
        void forgetIfStale() const
        {
            if ((mFbo != 0 || mTextures[0] != 0) && mGeneration != GLContext::Generation())
            {
                mFbo = 0;
                for (int i = 0; i < MAX_COLOR_ATTACHMENTS; ++i)
                {
                    mTextures[i] = 0;
                }
                mAttachmentCount = 1;
                mWidth = 0;
                mHeight = 0;
                mInternalFormat = GL_RGBA8;
                mFilter = GL_LINEAR;
            }
        }

        void destroy()
        {
            forgetIfStale();
            // The stamp's rule: it moves whenever the storage changes OR goes.
            // A key holding it must not match a buffer whose texels were
            // deleted (a failed Resize, a Release) - and a Resize that then
            // allocates bumps it again. Bumped only if something existed, so a
            // repeated Release (a no-op by contract) leaves keys alone.
            if (mFbo != 0 || mTextures[0] != 0)
            {
                mStamp.Bump();
            }
            if (mFbo != 0)
            {
                glDeleteFramebuffers(1, &mFbo);
                mFbo = 0;
            }
            for (int i = 0; i < MAX_COLOR_ATTACHMENTS; ++i)
            {
                if (mTextures[i] != 0)
                {
                    glDeleteTextures(1, &mTextures[i]);
                    mTextures[i] = 0;
                }
            }
            mAttachmentCount = 1;
            mWidth = 0;
            mHeight = 0;
            mInternalFormat = GL_RGBA8;
            mFilter = GL_LINEAR;
        }

    private:
        // Mutable: forgetIfStale runs in the const accessors.
        mutable GLuint mFbo = 0;
        mutable GLuint mTextures[MAX_COLOR_ATTACHMENTS] = {0, 0, 0}; ///< Attachment i at GL_COLOR_ATTACHMENT0 + i.
        uint64_t mGeneration = 0;                                    ///< The context generation the names above were made in.
        mutable int mAttachmentCount = 1;                            ///< Tracked so a count change forces a realloc.
        mutable int mWidth = 0;
        mutable int mHeight = 0;
        mutable GLint mInternalFormat = GL_RGBA8; ///< Tracked so a format change forces a realloc.
        mutable GLint mFilter = GL_LINEAR;        ///< Tracked for the same reason.
        std::string mName = "unnamed";
        Stamp mStamp; ///< See @ref GetStamp.
        std::vector<GLint> mLoggedFailures; ///< Formats whose failure is logged; see @ref isNewFailure.
        uint64_t mLoggedFailuresGeneration = 0;
    };

    /// Put the caller's target back: the framebuffer AND the viewport box the
    /// effect handed the frame (@ref FrameContext), both at once - one function
    /// because the two travel together (@ref Framebuffer::Bind writes both, and
    /// a bound target without a matching viewport is a half-configured state),
    /// so anything that retargets owes the caller both.
    ///
    /// Rebuilt from the context rather than captured from GL: the effect
    /// states where the frame goes, so no pass asks, and a pass that is SKIPPED
    /// leaves the same state a pass that ran restores, with no query in
    /// either. Nothing to restore for a path that never leaves the target.
    inline void RestoreTarget(const FrameContext &ctx)
    {
        Framebuffer::BindId(ctx.targetFbo);
        glViewport(ctx.viewportOrigin.x, ctx.viewportOrigin.y, ctx.viewportSize.x, ctx.viewportSize.y);
    }

} // namespace EdgeLighting

#endif // _EDGE_LIGHTING_FRAMEBUFFER_H_
