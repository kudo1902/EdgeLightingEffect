#ifndef _NEON_SCALE_CHECK_HOST_COMMON_H_
#define _NEON_SCALE_CHECK_HOST_COMMON_H_

// What the `host` cases share (host.cpp) with the host-state cases
// (host-state.cpp): the host target and its prefill, the constants of where
// the effect's frame sits in it, and the comparison of a frame against what it
// is owed.

#include "harness.h"

#include "gl/framebuffer.h"
#include "gl/gl-header.h"
#include "gl/capture-util.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace NeonScaleCheck
{
    /// The host-state cases of `neon-scale-check host` (D4): the effect drawn
    /// under hostile GL fixed-function state (blend, colour mask, culling,
    /// depth, stencil, scissor) against the same effect under GL's defaults;
    /// the host's state read back exactly after the frame; the same with
    /// EdgeLightingEffect::SetRestoreHostState(false), where the frame is
    /// still right and nothing is restored; and a host renderer that changes
    /// state behind the library's cache. Scenes are named `state-<scene>`.
    /// Adds the number of scenes run to @p run and returns how many failed.
    int HostStateCheck(const std::string &only, const std::string &dumpDir, bool verbose, int &run);

    namespace HostCommon
    {
        using namespace EdgeLighting;

        static const float STEP = 1.0f / 60.0f;

        /// The host target: the effect's frame plus room on every side for an
        /// origin of either kind and a ring of untouched pixels round it.
        static const int HOST_W = FRAME_WIDTH + 300;
        static const int HOST_H = FRAME_HEIGHT + 200;

        static const glm::ivec2 ORIGIN_ALIGNED(128, 64);
        static const glm::ivec2 ORIGIN_ODD(173, 91);

        /// The box, in the frame's own coordinates, a host scissor clips the
        /// effect to in the scissored mode: well inside the frame, off every
        /// edge the neon draws on.
        static const glm::ivec4 SCISSOR_IN_FRAME(100, 80, 700, 400);

        /// The clear colour behind the effect: the reference is cleared to it
        /// and so is the host's region of the prefill, so what the layers
        /// composite over is the same in both. Exact in 8 bits.
        static const unsigned char CLEAR_BYTES[4] = {5, 5, 8, 255};

        /// The effect's frame at the host target's pixel (x, y), y up, for the
        /// prefill outside it: a hash of the position, so a pixel the effect
        /// touches by mistake is told from the pixel it should have left.
        inline void PatternPixel(int x, int y, unsigned char out[4])
        {
            uint32_t h = static_cast<uint32_t>(x) * 73856093u ^ static_cast<uint32_t>(y) * 19349663u;
            h ^= h >> 13;
            h *= 0x5bd1e995u;
            h ^= h >> 15;
            out[0] = static_cast<unsigned char>(h & 0xff);
            out[1] = static_cast<unsigned char>((h >> 8) & 0xff);
            out[2] = static_cast<unsigned char>((h >> 16) & 0xff);
            out[3] = 255;
        }


        /// The host's target, its prefill upload and the readback.
        class HostTarget
        {
        public:
            HostTarget() : mFramebuffer("Host.Target")
            {
                mFramebuffer.Resize(HOST_W, HOST_H);
                glGenTextures(1, &mPrefillTexture);
                glBindTexture(GL_TEXTURE_2D, mPrefillTexture);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, HOST_W, HOST_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                // Depth and stencil on the host's target too, so a host that
                // switches either test on has something for it to test against
                // (without a buffer the tests always pass and prove nothing).
                glBindFramebuffer(GL_FRAMEBUFFER, mFramebuffer.GetId());
                glGenRenderbuffers(1, &mDepthStencil);
                glBindRenderbuffer(GL_RENDERBUFFER, mDepthStencil);
                glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, HOST_W, HOST_H);
                glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER,
                                          mDepthStencil);
                glBindFramebuffer(GL_FRAMEBUFFER, 0);
                glGenFramebuffers(1, &mPrefillFbo);
                glBindFramebuffer(GL_FRAMEBUFFER, mPrefillFbo);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mPrefillTexture, 0);
            }

            ~HostTarget()
            {
                glDeleteRenderbuffers(1, &mDepthStencil);
                glDeleteFramebuffers(1, &mPrefillFbo);
                glDeleteTextures(1, &mPrefillTexture);
            }

            HostTarget(const HostTarget &) = delete;
            HostTarget &operator=(const HostTarget &) = delete;

            uint32_t GetId() const { return mFramebuffer.GetId(); }

            /// The prefill for a frame placed at @p origin: the pattern
            /// everywhere but the frame's rectangle, which holds the clear
            /// colour. Bottom row first, as GL stores it.
            static std::vector<unsigned char> MakePrefill(const glm::ivec2 &origin)
            {
                std::vector<unsigned char> data(size_t(HOST_W) * HOST_H * 4);
                for (int y = 0; y < HOST_H; ++y)
                {
                    for (int x = 0; x < HOST_W; ++x)
                    {
                        unsigned char *p = &data[(size_t(y) * HOST_W + x) * 4];
                        const bool inside = x >= origin.x && x < origin.x + FRAME_WIDTH && y >= origin.y &&
                                            y < origin.y + FRAME_HEIGHT;
                        if (inside)
                        {
                            std::memcpy(p, CLEAR_BYTES, 4);
                        }
                        else
                        {
                            PatternPixel(x, y, p);
                        }
                    }
                }
                return data;
            }

            /// Write @p data over the whole target, with no scissor, mask or
            /// blend in the way. State is put back as found.
            void Upload(const std::vector<unsigned char> &data)
            {
                glBindTexture(GL_TEXTURE_2D, mPrefillTexture);
                glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, HOST_W, HOST_H, GL_RGBA, GL_UNSIGNED_BYTE, data.data());
                const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
                glDisable(GL_SCISSOR_TEST);
                glBindFramebuffer(GL_READ_FRAMEBUFFER, mPrefillFbo);
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER, mFramebuffer.GetId());
                glBlitFramebuffer(0, 0, HOST_W, HOST_H, 0, 0, HOST_W, HOST_H, GL_COLOR_BUFFER_BIT, GL_NEAREST);
                if (scissor)
                {
                    glEnable(GL_SCISSOR_TEST);
                }
            }

            bool Read(CaptureUtil::Image &out) const { return CaptureUtil::ReadFramebuffer(mFramebuffer, out); }

        private:
            Framebuffer mFramebuffer;
            GLuint mPrefillTexture = 0;
            GLuint mPrefillFbo = 0;
            GLuint mDepthStencil = 0;
        };

        /// What a run of frames found.
        typedef struct Tally
        {
            long inside = 0;     ///< Pixels of the frame's region that differ from what was owed.
            long outside = 0;    ///< Pixels outside it that differ from the prefill.
            int maxLevel = 0;
            glm::ivec2 first{-1, -1}; ///< First differing pixel, host coordinates, y up.
            int stateFailures = 0;
            int sharedFailures = 0;
            std::string note;

            bool Ok() const { return inside == 0 && outside == 0 && stateFailures == 0 && sharedFailures == 0; }
        } Tally;

        inline const unsigned char *ImagePixel(const CaptureUtil::Image &image, int x, int yUp)
        {
            return &image.pixels[(size_t(image.height - 1 - yUp) * image.width + x) * 4];
        }

        /// Judge one frame: @p host against what it is owed. Inside the
        /// frame's rectangle - and, under a scissor, inside its box - that is
        /// the reference; everywhere else the prefill, untouched.
        inline void Compare(const CaptureUtil::Image &host, const CaptureUtil::Image &ref, const std::vector<unsigned char> &prefill,
                     const glm::ivec2 &origin, bool scissor, int tolerance, Tally &tally)
        {
            for (int y = 0; y < HOST_H; ++y)
            {
                for (int x = 0; x < HOST_W; ++x)
                {
                    const int fx = x - origin.x;
                    const int fy = y - origin.y;
                    const bool inFrame = fx >= 0 && fx < FRAME_WIDTH && fy >= 0 && fy < FRAME_HEIGHT;
                    const bool inBox = inFrame && (!scissor || (fx >= SCISSOR_IN_FRAME.x && fx < SCISSOR_IN_FRAME.x + SCISSOR_IN_FRAME.z &&
                                                                 fy >= SCISSOR_IN_FRAME.y && fy < SCISSOR_IN_FRAME.y + SCISSOR_IN_FRAME.w));
                    const unsigned char *owed = inBox ? ImagePixel(ref, fx, fy) : &prefill[(size_t(y) * HOST_W + x) * 4];
                    const unsigned char *got = ImagePixel(host, x, y);
                    int worst = 0;
                    for (int c = 0; c < 4; ++c)
                    {
                        worst = std::max(worst, std::abs(int(owed[c]) - int(got[c])));
                    }
                    if (worst <= (inBox ? tolerance : 0))
                    {
                        continue;
                    }
                    if (inFrame)
                    {
                        ++tally.inside;
                    }
                    else
                    {
                        ++tally.outside;
                    }
                    tally.maxLevel = std::max(tally.maxLevel, worst);
                    if (tally.first.x < 0)
                    {
                        tally.first = glm::ivec2(x, y);
                    }
                }
            }
        }
    } // namespace HostCommon
} // namespace NeonScaleCheck

#endif // _NEON_SCALE_CHECK_HOST_COMMON_H_
