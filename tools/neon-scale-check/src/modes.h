#ifndef _NEON_SCALE_CHECK_MODES_H_
#define _NEON_SCALE_CHECK_MODES_H_

// The modes main.cpp dispatches to. Each takes the whole command line and returns
// the process exit code: 0 when it passed, non-zero otherwise. What a mode checks
// is written at its definition and in README.md.

namespace NeonScaleCheck
{
    int Check(int argc, char **argv);    ///< page.cpp
    int Diff(int argc, char **argv);     ///< cover-diff.cpp
    int Generate(int argc, char **argv); ///< page.cpp
    int Time(int argc, char **argv);

    int AnimationTargetCheck(int argc, char **argv);
    int BatchReferenceCheck(int argc, char **argv);
    int ClockCheck(int argc, char **argv);
    int ContextLossCheck(int argc, char **argv);
    int FlareReuseCheck(int argc, char **argv);
    int HostCheck(int argc, char **argv);
    int InstancesCheck(int argc, char **argv);
    int MirrorsCheck(int argc, char **argv);
    int NotchCheck(int argc, char **argv);
    int Partition(int argc, char **argv);
    int PresetsCheck(int argc, char **argv);
    int RenderPassesReport(int argc, char **argv);
    int SequenceCheck(int argc, char **argv);
    int ShapesCheck(int argc, char **argv);
    int WrapCheck(int argc, char **argv);
    int SharedBufferCheck(int argc, char **argv);
    int SpotlightReuseCheck(int argc, char **argv);
    int StateCallsCheck(int argc, char **argv);
    int UniformsCheck(int argc, char **argv);
}

#endif // _NEON_SCALE_CHECK_MODES_H_
