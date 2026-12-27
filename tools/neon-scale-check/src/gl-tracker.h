#ifndef _NEON_SCALE_CHECK_GL_TRACKER_H_
#define _NEON_SCALE_CHECK_GL_TRACKER_H_

// GL call and object-name accounting for `context-loss`.
//
// Wraps (through glad's function pointers, as tools/common's PassRecorder wraps
// glDrawArrays) every GL entry point the library references plus the
// glGen* / glCreate* / glDelete* family, and answers three questions about a
// context loss:
//   (a) was any glDelete* made between OnContextLost and OnContextRestored;
//   (b) after the restore, was any glDelete* made on a name that was NOT
//       generated in the new context;
//   (c) was ANY GL call made between OnContextLost and OnContextRestored.
//
// What (c) covers, exactly: the entry points the library's sources name -
// the list in gl-tracker.cpp must match the grep of `\bgl[A-Z]\w*\(` over lib/src
// and lib/include, plus glClear / glClearColor / glFlush / glFinish - called
// through glad's pointers. A call made through a pointer the tool does not
// wrap (a function the library does not name today) is invisible to it, and so
// is a call made behind glad's back (a dlsym of its own). While the phase is
// LOST the wrapped functions do NOT reach the driver: the call is counted and
// skipped, so a stray call is reported instead of landing on a dead context
// (or, worse, on the new one).
//
// (b) is sound because, when a new context is created, the tracker first burns
// names of every kind up to the highest it ever saw, so every name the library
// generates afterwards is larger than any name of the old context: a delete of
// an old number cannot be mistaken for a delete of a new object that happens to
// reuse it. It fails the run, as a harness limit, if the driver does not hand
// out names that way.

#include <string>
#include <vector>

namespace NeonScaleCheck
{
    namespace GLTracker
    {
        typedef enum class Phase
        {
            OFF,  ///< The harness's own GL work: passed through, not accounted.
            OLD,  ///< Before the loss: names generated are noted (the burn bound).
            LOST, ///< Between OnContextLost and OnContextRestored: every call is a violation.
            NEW,  ///< After the restore: deletes are checked against the new context's names.
        } Phase;

        /// Wrap every entry point. Once per process, after glad is loaded.
        void Install();

        void SetPhase(Phase phase);
        Phase GetPhase();

        /// Zero the violation counters and the new context's name sets.
        void ResetCounts();

        /// Generate (and keep) names of every kind in the NEW context up to
        /// the highest name seen so far, so later names are all above it. Call
        /// with the new context current, before setting the NEW phase.
        void BurnNames();

        /// What was found since ResetCounts.
        typedef struct Report
        {
            int strayCalls = 0;      ///< (c) calls in the LOST phase.
            int lostDeletes = 0;     ///< (a) glDelete* calls in the LOST phase.
            int foreignDeletes = 0;  ///< (b) glDelete* in NEW of a name not generated there.
            int collisions = 0;      ///< Harness limit: a new name at or below the old bound.
            std::vector<std::string> strayNames; ///< Distinct function names of (c), first few.
            std::string firstForeign;            ///< "glDeleteTextures(5)" and the like.

            bool Ok() const { return strayCalls == 0 && lostDeletes == 0 && foreignDeletes == 0 && collisions == 0; }
            std::string Describe() const;
        } Report;

        Report GetReport();
    }
}

#endif
