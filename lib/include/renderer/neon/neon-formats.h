#ifndef _EDGE_LIGHTING_NEON_FORMATS_H_
#define _EDGE_LIGHTING_NEON_FORMATS_H_

#include "config/config.h"
#include "buffer/format-tier-walk.h"
#include "gl/framebuffer.h"
#include "util/log-util.h"
#include <iterator>
#include <vector>

namespace EdgeLighting
{
    /// The neon's texture formats: the lists its buffers walk, the walk, and
    /// the constants the passes and the allocations share.
    namespace NeonDetail
    {
        /// One candidate texture format for a buffer that walks a list - the
        /// emission table, the glow coverage table and the gather buffer (see
        /// ResizeInBestFormat).
        typedef struct TargetFormat
        {
            GLint internalFormat; ///< The sized internal format, e.g. GL_RGBA16F.
            GLenum format;        ///< The pixel format of a transfer, e.g. GL_RGBA.
            GLenum type;          ///< Its component type, e.g. GL_HALF_FLOAT.
            const char *name;     ///< For the fallback log line.
        } TargetFormat;

        /// Emission-table formats in PREFERENCE ORDER, best first.
        ///
        /// RGBA16F leads because row 0 carries Arc::intensity and row 1 sums
        /// stacked SegmentBoost::boost values, both of which exceed 1.0 in
        /// ordinary use. GLES 3.0 exposes float colour-renderability only
        /// through an extension, so RGBA8 follows for drivers that refuse it -
        /// the picture is otherwise identical, but highlights above 1.0 clamp.
        ///
        /// Adding a candidate is adding a row; ResizeInBestFormat walks whatever
        /// is here.
        ///
        /// WHY ONLY THIS BUFFER, GLOW_COVER_FORMATS, GATHER_FORMATS AND
        /// ScaledTarget::DefaultFormats HAVE A LIST. They are the only ones that ask for a
        /// format a conforming driver may refuse. RGBA8 - what
        /// LensFlareRenderer's scaled buffer and OffscreenCapture take - is
        /// mandatory colour-renderable in both GL 3.3 core and GLES 3.0, so
        /// there is nothing for those to fall back FROM, and nothing to fall
        /// back TO either: an RGBA8 failure is out-of-memory or a broken
        /// driver, which no other format fixes. They bail instead, and should.
        ///
        /// This one stores arc intensity and stacked segment boosts, which
        /// routinely exceed 1.0; the gather buffer stores data that a shading
        /// pass re-amplifies; the reduced buffer stores output, in [0, 1], but
        /// output the blit dithers on its way out (R7), which 8 bits of storage
        /// would already have rounded - see ScaledTarget::DefaultFormats.
        constexpr TargetFormat EMISSION_FORMATS[] = {
            {GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, "RGBA16F"},
            {GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, "RGBA8"},
        };

        /// Glow-coverage-table formats in PREFERENCE ORDER, best first - walked
        /// by @ref NeonInstance::ensureGlowCoverBuffer. Float for the same
        /// reason as the emission table: the table stores arc coverage TIMES
        /// Arc::intensity, which is unbounded. It is written encoded
        /// c / (1 + c), as the gather buffer is, so the RGBA8 row loses
        /// precision rather than clamping. Half float is texture-filterable in
        /// GLES 3.0 core, which the consumer's linear fetch needs.
        constexpr TargetFormat GLOW_COVER_FORMATS[] = {
            {GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, "RGBA16F"},
            {GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, "RGBA8"},
        };

        /// The same list, row for row, with two channels: the table of a config
        /// with no segments, whose .b / .a (the segments' halo and bloom
        /// coverage) are zero at every texel - half the memory, and half the
        /// bytes per fetch. A row's index is its precision tier in both lists,
        /// so one refused tier (mGlowCover.format) holds for both.
        constexpr TargetFormat GLOW_COVER_FORMATS_RG[] = {
            {GL_RG16F, GL_RG, GL_HALF_FLOAT, "RG16F"},
            {GL_RG8, GL_RG, GL_UNSIGNED_BYTE, "RG8"},
        };

        static_assert(std::size(GLOW_COVER_FORMATS) == std::size(GLOW_COVER_FORMATS_RG),
                      "the glow coverage table's two format lists are walked by one index");

        /// Gather-buffer formats in PREFERENCE ORDER, best first - walked by
        /// ResizeInBestFormat, from @ref NeonPasses::RenderGatherPass.
        ///
        /// RGBA16F leads because the gather's results are DATA that pass 1 and
        /// the edge ring shade from - multiplied by intensity, the falloffs and
        /// the bloom, then tone-mapped - so a storage step is amplified, not
        /// hidden. Measured on the twelve scenes of `probe scenes`
        /// (docs/design/neon-resolution-scale-plan.md section 13): RGBA8 holds 3/255
        /// of the 1.0 render, RGBA16F 1-2, better than the 2-3 of the edge
        /// ring before the gather was split out, which also stored it in
        /// RGBA8. The buffer is usually one or two hundred texels a side
        /// (0.08-0.4 MB at 1080p), so the doubled texel is cheap; the dear
        /// case is a rect small enough to gather at resolutionScale itself
        /// (1.1 MB for a 120 x 80 rect at 0.5). Half float is texture-filterable
        /// in GLES 3.0 core; only RENDERING to it needs an extension, which is
        /// what the RGBA8 row is for.
        constexpr TargetFormat GATHER_FORMATS[] = {
            {GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, "RGBA16F"},
            {GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, "RGBA8"},
        };

        /// Allocate @p buffer at @p width x @p height in the best of the
        /// @p count @p formats the driver will give: walk the list from
        /// @p tier, resizing to each candidate until one allocates. The walk
        /// of every buffer above that has a format list - the emission table,
        /// the glow coverage table, the gather buffer and the reduced buffer.
        ///
        /// @p tier is where the walk resumes, and is left on the format that
        /// allocated. Keep it beside the buffer and pass it back on every call:
        /// re-asking for a format the driver refused would churn the
        /// attachment - Framebuffer::Resize treats a format change as a
        /// reallocation, and its failure path destroys what was there - and a
        /// buffer that is released between uses cannot record the refusal in
        /// its own attachment. So a driver that refused RGBA16F once, and gave
        /// RGBA8, is not asked again, and logs the fallback once. When every
        /// candidate is refused, @p tier goes back to 0 (I116): a total
        /// failure is not evidence about the formats, and latching the last
        /// tier made one transient failure an 8-bit buffer for the session.
        ///
        /// Each fallback is logged as "@p what target unavailable, falling
        /// back to <next>. @p consequence".
        /// @return false only if no candidate allocated, in which case there
        ///         is no attachment at all.
        inline bool ResizeInBestFormat(Framebuffer &buffer, const TargetFormat *formats, size_t count, size_t &tier,
                                       int width, int height, GLint filter, int attachments, const char *what,
                                       const char *consequence)
        {
            return WalkFormatTiers(
                count, tier,
                [&](size_t t) {
                    const TargetFormat &f = formats[t];
                    return buffer.Resize(width, height, f.internalFormat, f.format, f.type, filter, attachments);
                },
                [&](size_t t) {
                    LOG_E("NeonRenderer: %s %s target unavailable, falling back to %s. %s", formats[t].name, what,
                          formats[t + 1].name, consequence);
                });
        }

        /// GL_NEAREST because the consumer reads the table with texelFetch:
        /// adjacent texels are unrelated perimeter samples (and the two rows
        /// are different quantities entirely), so filtering across them is
        /// meaningless.
        constexpr GLint EMISSION_FILTER = GL_NEAREST;

        /// The emission table's two rows (arc term, segment term): a rect's
        /// slice of the atlas is this many rows tall, starting at this times
        /// its index.
        constexpr int EMISSION_ROWS_PER_RECT = 2;

        /// A field's render-target format.
        typedef struct FieldFormat
        {
            GLint internalFormat; ///< GL_R16F or GL_RG16F.
            GLenum format;        ///< GL_RED or GL_RG.
        } FieldFormat;

        /// The fields' format: Fa alone (R16F) without segments, Fa and Fs
        /// (RG16F, twice the memory) with them - the composite's
        /// uFieldSegments has to agree, so both read @p segments.
        inline FieldFormat GetFieldFormat(const std::vector<SegmentBoost> &segments)
        {
            return segments.empty() ? FieldFormat{GL_R16F, GL_RED} : FieldFormat{GL_RG16F, GL_RG};
        }
    }
}

#endif
