#ifndef _EDGE_LIGHTING_FRAMEBUFFER_H_
#define _EDGE_LIGHTING_FRAMEBUFFER_H_

#include "core/gl-context.h"
#include "gl/gl-header.h"
#include "gl/gl-state.h"
#include "gl/version-stamp.h"
#include "renderer/frame-context.h"
#include "util/log-util.h"
#include <string>
#include <utility>

namespace EdgeLighting
{
    /// RAII wrapper around a GL framebuffer + its colour attachment(s).
    ///
    /// The attachment defaults to RGBA8 / LINEAR; @ref Resize takes explicit
    /// format and filter parameters for callers that need otherwise (the
    /// emission pre-pass asks for RGBA16F / NEAREST). It also takes a count:
    /// one attachment by default, up to @ref MAX_COLOR_ATTACHMENTS for a pass
    /// that writes several outputs from one draw. All attachments of one
    /// framebuffer share its size, format and filter.
    ///
    /// Typical use is "render to texture, then sample it in a later pass".
    /// Restore the caller's target from the context rather than assuming the
    /// default framebuffer or a viewport at the origin - under an
    /// @c OffscreenCapture it is a real FBO, and a host may draw into a
    /// sub-rectangle:
    /// @code
    ///     // ctx is the FrameContext the renderer was handed: its target, not a query of GL
    ///     mBuffer.Resize(w, h);   // no-op when size unchanged
    ///     mBuffer.Bind();         // sets framebuffer AND viewport
    ///     // ... draw ...
    ///     RestoreTarget(ctx);     // Bind() changed both; put them back from the context
    ///     mBuffer.BindTexture(0); // sample the result in the next pass
    /// @endcode
    ///
    /// Move-only ownership. Pass a @p name (e.g. via brace-init at declaration:
    /// @c Framebuffer mFoo{"MyPass.Foo"}; ) so log lines are attributable when
    /// several FBOs live in one process.
    ///
    /// Context loss (see @ref GLContext): the FBO and its textures are a stale
    /// group once the context is lost. They are forgotten - never deleted, by
    /// the destructor, @ref Release or @ref Resize - the first time anything
    /// asks, and the object then reads as one that was never allocated
    /// (@ref IsValid false, size 0), so the next @ref Resize allocates for real
    /// whatever size it is asked for. The stamp has been renewed by then.
    class Framebuffer
    {
    public:
        Framebuffer() = default;

        explicit Framebuffer(const char *name)
            : mName(name ? name : "unnamed") {}

        ~Framebuffer() { destroy(); }

        Framebuffer(const Framebuffer &) = delete;
        Framebuffer &operator=(const Framebuffer &) = delete;

        /// Largest attachment count @ref Resize accepts. Sized for what the
        /// neon's reduced pass used to write (colour + two gather targets);
        /// its gather buffer now takes at most two. GL 3.3 guarantees 8 draw
        /// buffers and GLES 3.0 guarantees 4, so this is never the driver's
        /// limit on a conforming one.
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
              mStamp(std::move(other.mStamp))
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
                other.mFbo = 0;
                other.mAttachmentCount = 1;
                other.mWidth = 0;
                other.mHeight = 0;
            }
            return *this;
        }

        /// Allocates or resizes the colour attachment(s) to @p width × @p height.
        /// No-op when the FBO already exists at the requested size **and** the
        /// same format / filter / attachment count - safe to call every frame
        /// from the render loop.
        /// Logs a warning with the FBO's name if the framebuffer ends up
        /// incomplete.
        ///
        /// The format parameters default to the historical RGBA8 / LINEAR
        /// behaviour, so existing callers are unaffected. They exist for the
        /// emission pre-pass, which needs @c GL_RGBA16F (segment boosts stack
        /// above 1.0) and @c GL_NEAREST (its consumer uses @c texelFetch, and a
        /// filtered read across sample boundaries would blend neighbouring
        /// perimeter samples together).
        ///
        /// @p colorAttachments is how many colour attachments to give the FBO,
        /// 1 to @ref MAX_COLOR_ATTACHMENTS, attached at
        /// @c GL_COLOR_ATTACHMENT0 + i and written by fragment output location
        /// i. Above 1, @c glDrawBuffers is set once here, at creation - draw
        /// buffers are framebuffer state, so they persist with the FBO and
        /// cost nothing per frame. At 1 it is not called at all and the FBO is
        /// exactly the one this class has always built. Outside that range the
        /// call is refused, like an invalid size, rather than clamped: a pass
        /// whose shader writes three outputs into a two-attachment buffer has a
        /// bug worth hearing about. So is a driver that reports fewer draw
        /// buffers than asked for, which is checked on the allocation path only.
        ///
        /// @warning Every attachment is blended by the one blend state - GLES 3.0
        ///          has no per-attachment blend. A pass that writes DATA rather
        ///          than colour to an extra attachment must disable blending
        ///          for that draw, or premultiplied-over will mix it with
        ///          whatever the attachment held.
        ///
        /// @note Format, filter and attachment count are tracked alongside the
        ///       size, so a caller that changes any of them on an existing FBO
        ///       forces a reallocation instead of silently keeping the old one.
        /// @note Leaves the draw framebuffer binding exactly as it found it,
        ///       including on the failure path. It binds this FBO internally to
        ///       attach and validate, then puts the caller's target back - it
        ///       must NOT settle on 0, because "the target I was handed" is a
        ///       real FBO under an @c OffscreenCapture, and a caller that reads
        ///       @ref GetBoundId after calling this would otherwise capture 0
        ///       and redirect its later passes to the window.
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
                    LOG_E("Framebuffer[%s]: %d attachments requested, driver allows %d attachments / %d draw buffers.",
                          mName.c_str(), colorAttachments, maxAttachments, maxDrawBuffers);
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
                LOG_E("Framebuffer[%s] incomplete after resize to %dx%d (status=0x%x).",
                      mName.c_str(), width, height, status);
                destroy();
                return false;
            }

            mWidth = width;
            mHeight = height;
            mInternalFormat = internalFormat;
            mFilter = filter;
            mAttachmentCount = colorAttachments;
            mStamp.Bump();
            LOG_I("Framebuffer[%s] sized to %dx%d (id=%u, tex=%u, attachments=%d).",
                  mName.c_str(), mWidth, mHeight, mFbo, mTextures[0], mAttachmentCount);
            return true;
        }

        /// Free the FBO and its colour attachment(s), returning the object to the
        /// state a fresh construction leaves it in. A no-op when nothing is
        /// allocated, so it is safe to call every time the owner's gate says
        /// the buffer is not wanted rather than only on the transition.
        ///
        /// This is the counterpart @ref Resize needs to be useful for a buffer
        /// whose need comes and goes: an offscreen colour target is
        /// @c width * height * 4 bytes, so a renderer that allocated one for a
        /// scaled pass and was then switched off holds megabytes it will never
        /// read. Resize alone cannot give that back - it only ever trades one
        /// allocation for another.
        ///
        /// Re-arming costs exactly one @ref Resize on the next frame that
        /// draws, which is already the path every scaled pass takes; Resize's
        /// own early-out means a buffer that is still wanted at the same size
        /// is never reallocated, so this cannot introduce per-frame churn on
        /// its own. What it CAN do is churn under a caller that toggles its
        /// gate every frame - that is the caller's to avoid, and none of the
        /// gates in this library move faster than a UI action.
        ///
        /// @pre A GL context is current - this deletes GL objects.
        /// @note If this framebuffer is the one currently BOUND, GL reverts the
        ///       binding to 0 as it is deleted, which under an
        ///       @c OffscreenCapture is not the target the caller was drawing
        ///       into. Call it outside a pass, not in the middle of one.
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

        /// Clear every colour attachment - transparent black by default, which
        /// is what a premultiplied-alpha layer wants under it, and what an
        /// extra data attachment wants where its pass draws nothing.
        ///
        /// @c glClearBufferfv, not @c glClearColor + @c glClear: the colour is
        /// an ARGUMENT, so no global clear-colour state is saved, overwritten
        /// and put back. GL 3.0 / GLES 3.0 core.
        ///
        /// @pre @ref Bind has run. A clear acts on whatever is BOUND, not on
        ///      the object it is called through, so without the bind this
        ///      wipes the framebuffer the caller was drawing into - under an
        ///      @c OffscreenCapture, the capture. Keep the two calls adjacent;
        ///      detecting it here would cost a @c glGetIntegerv per clear.
        ///
        /// @note The early-out covers the other half of that: @ref Resize
        ///       destroys the attachment when it fails, and a @ref Bind on the
        ///       wreckage binds framebuffer 0. No attachment, nothing to clear.
        ///
        /// @note SCISSOR still applies, and on an offscreen target it is
        ///       almost never wanted - the host's box is in the CALLER's
        ///       coordinate space, which this attachment is not in. Wrap the
        ///       whole excursion in a state with the scissor off
        ///       (@ref PipelineState::Opaque, applied through @ref GLState);
        ///       this method cannot, because that has to cover the draws too.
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

        /// The id currently bound for drawing; 0 means the window's default
        /// framebuffer. Note this is the DRAW binding
        /// (GL_FRAMEBUFFER_BINDING is GL_DRAW_FRAMEBUFFER_BINDING) - code that
        /// splits read from draw, as the capture readback does, must save the
        /// read binding separately.
        ///
        /// @note This is a GL state query, and a state query can force a driver
        ///       sync - on a tile-based GPU (the Mali / Tizen targets) that is
        ///       the kind of call that stalls a pipeline. The effect asks it ONCE
        ///       per frame (@c EdgeLightingEffect::Render(w, h)) and hands the
        ///       answer to every renderer in the @ref FrameContext; no renderer
        ///       queries it (review finding I5).
        ///
        ///       Do NOT "optimise" it back to @ref BindDefault. The reason this
        ///       exists is that "the target I was handed" is a real FBO under an
        ///       @c OffscreenCapture, and assuming 0 sends the renderer's output
        ///       to the window while the capture comes back empty.
        static GLuint GetBoundId()
        {
            GLint id = 0;
            glGetIntegerv(GL_FRAMEBUFFER_BINDING, &id);
            return static_cast<GLuint>(id);
        }

        /// Binds a raw framebuffer id for both reading and drawing. Inverse of
        /// @ref GetBoundId: pair them to save and restore the caller's target
        /// around an offscreen pass. Does NOT touch the viewport.
        static void BindId(GLuint id)
        {
            glBindFramebuffer(GL_FRAMEBUFFER, id);
        }

        /// Binds colour attachment @p attachment (default 0) to texture unit
        /// @p unit (default GL_TEXTURE0) for sampling in a subsequent pass. An
        /// attachment this framebuffer does not have binds texture 0, so a
        /// bad index samples black rather than another attachment.
        void BindTexture(GLuint unit = 0, int attachment = 0) const
        {
            glActiveTexture(GL_TEXTURE0 + unit);
            glBindTexture(GL_TEXTURE_2D, GetTextureId(attachment));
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
