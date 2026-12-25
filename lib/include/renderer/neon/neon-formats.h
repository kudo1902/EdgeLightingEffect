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
        /// One candidate texture format of a buffer that walks a list
        /// (@ref ResizeInBestFormat).
        typedef struct TargetFormat
        {
            GLint internalFormat; ///< The sized internal format, e.g. GL_RGBA16F.
            GLenum format;        ///< The pixel format of a transfer, e.g. GL_RGBA.
            GLenum type;          ///< Its component type, e.g. GL_HALF_FLOAT.
            const char *name;     ///< For the fallback log line.
        } TargetFormat;

        /// Emission-table formats, best first. Half float, since arc intensities and
        /// stacked segment boosts pass 1.0; GLES 3.0 renders to it only through an
        /// extension, so RGBA8 follows, which clamps highlights.
        ///
        /// Only buffers that ask for a format a conforming driver may refuse have a
        /// list: these tables, the gather's and ScaledTarget::DefaultFormats. An RGBA8
        /// failure is out of memory, which no other format fixes.
        constexpr TargetFormat EMISSION_FORMATS[] = {
            {GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, "RGBA16F"},
            {GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, "RGBA8"},
        };

        /// Glow-coverage-table formats, best first. Half float for the emission table's
        /// reason; written encoded c / (1 + c), so RGBA8 loses precision rather than
        /// clamping.
        constexpr TargetFormat GLOW_COVER_FORMATS[] = {
            {GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, "RGBA16F"},
            {GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, "RGBA8"},
        };

        /// The same tiers with two channels, for a config with no segments, whose
        /// .b / .a would be 0: half the memory. A row's index is its tier in both
        /// lists, so one refused tier holds for both.
        constexpr TargetFormat GLOW_COVER_FORMATS_RG[] = {
            {GL_RG16F, GL_RG, GL_HALF_FLOAT, "RG16F"},
            {GL_RG8, GL_RG, GL_UNSIGNED_BYTE, "RG8"},
        };

        static_assert(std::size(GLOW_COVER_FORMATS) == std::size(GLOW_COVER_FORMATS_RG),
                      "the glow coverage table's two format lists are walked by one index");

        /// Gather-buffer formats, best first. Half float, because the results are data
        /// the shading amplifies before the tone map: RGBA8 reads up to 3/255 off
        /// (docs/design/neon-resolution-scale-plan.md section 13).
        constexpr TargetFormat GATHER_FORMATS[] = {
            {GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT, "RGBA16F"},
            {GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, "RGBA8"},
        };

        /// Allocate @p buffer at @p width x @p height in the best of the @p count
        /// @p formats the driver gives, walking down from @p tier (WalkFormatTiers).
        /// Logs each fallback with @p what and @p consequence.
        ///
        /// Keep @p tier beside the buffer and pass it back on every call: asking again
        /// for a refused format would reallocate the attachment, and a released buffer
        /// cannot remember the refusal itself.
        /// @return false only if no candidate allocated; there is no attachment then.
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

        /// GL_NEAREST: the table is read with texelFetch, and adjacent texels are
        /// unrelated samples.
        constexpr GLint EMISSION_FILTER = GL_NEAREST;

        /// A rect's rows in the emission atlas: the arc term, then the segment term.
        constexpr int EMISSION_ROWS_PER_RECT = 2;

        /// A field's render-target format.
        typedef struct FieldFormat
        {
            GLint internalFormat; ///< GL_R16F or GL_RG16F.
            GLenum format;        ///< GL_RED or GL_RG.
        } FieldFormat;

        /// The fields' format: Fa alone, or Fa and Fs with segments. The composites'
        /// uFieldSegments must agree, so both read @p segments.
        inline FieldFormat GetFieldFormat(const std::vector<SegmentBoost> &segments)
        {
            return segments.empty() ? FieldFormat{GL_R16F, GL_RED} : FieldFormat{GL_RG16F, GL_RG};
        }
    }
}

#endif
