// neon-scale-check: renders the library offscreen and measures or gates what it
// drew. Every mode is a file of its own; README.md says what each checks, when to
// run it and what its output means.
#include "modes.h"

#include <cstdio>
#include <cstring>
#include <iostream>
#include <streambuf>
#include <string>

namespace
{
    /// The library logs every line, INFO included, to std::cout, which would
    /// bury this tool's report under hundreds of resize and lifetime messages.
    /// This passes only its WARN and ERROR lines on, to stderr - a shader that
    /// fails to compile must still be seen. --verbose skips the filter.
    class LogFilter : public std::streambuf
    {
    protected:
        int overflow(int c) override
        {
            if (c == traits_type::eof())
            {
                return traits_type::not_eof(c);
            }
            if (c != '\n')
            {
                mLine.push_back(char(c));
                return c;
            }
            if (mLine.find("][WARN]") != std::string::npos || mLine.find("][ERROR]") != std::string::npos)
            {
                std::fprintf(stderr, "%s\n", mLine.c_str());
            }
            mLine.clear();
            return c;
        }

    private:
        std::string mLine;
    };

    typedef struct Mode
    {
        const char *name;
        int (*run)(int argc, char **argv);
    } Mode;

    const Mode MODES[] = {
        {"generate", NeonScaleCheck::Generate},
        {"check", NeonScaleCheck::Check},
        {"time", NeonScaleCheck::Time},
        {"partition", NeonScaleCheck::Partition},
        {"diff", NeonScaleCheck::Diff},
        {"shared-buffer", NeonScaleCheck::SharedBufferCheck},
        {"sequence", NeonScaleCheck::SequenceCheck},
        {"mirrors", NeonScaleCheck::MirrorsCheck},
        {"state-calls", NeonScaleCheck::StateCallsCheck},
        {"render-passes", NeonScaleCheck::RenderPassesReport},
        {"clock", NeonScaleCheck::ClockCheck},
        {"instances", NeonScaleCheck::InstancesCheck},
        {"notch", NeonScaleCheck::NotchCheck},
        {"batch-reference", NeonScaleCheck::BatchReferenceCheck},
        {"shapes", NeonScaleCheck::ShapesCheck},
        {"wrap", NeonScaleCheck::WrapCheck},
        {"animation-target", NeonScaleCheck::AnimationTargetCheck},
        {"presets", NeonScaleCheck::PresetsCheck},
        {"host", NeonScaleCheck::HostCheck},
        {"context-loss", NeonScaleCheck::ContextLossCheck},
        {"uniforms", NeonScaleCheck::UniformsCheck},
        {"spotlight-reuse", NeonScaleCheck::SpotlightReuseCheck},
        {"flare-reuse", NeonScaleCheck::FlareReuseCheck},
    };
}

int main(int argc, char **argv)
{
    static LogFilter logFilter;
    bool verbose = false;
    for (int i = 1; i < argc; ++i)
    {
        verbose = verbose || std::strcmp(argv[i], "--verbose") == 0;
    }
    if (!verbose)
    {
        std::cout.rdbuf(&logFilter);
    }

    for (const Mode &mode : MODES)
    {
        if (argc >= 2 && std::strcmp(argv[1], mode.name) == 0)
        {
            return mode.run(argc, argv);
        }
    }
    std::fprintf(stderr,
                 "usage:\n"
                 "  neon-scale-check generate <outdir> [--label NAME] [--images] [--no-timing] [--mode MODE] [--verbose]\n"
                 "  neon-scale-check generate <outdir> --set cover [--scene A,B] [--verbose]\n"
                 "  neon-scale-check check [--images-dir DIR] [--verbose]\n"
                 "  neon-scale-check time <out.json> [--label NAME] [--size WxH] [--mode MODE] [--arcs N] [--segments M]\n"
                 "                        [--set cover] [--scene A,B] [--scales 1,0.5] [--gpu] [--passes] [--verbose]\n"
                 "  neon-scale-check partition [--configs N] [--seed S] [--verbose]\n"
                 "  neon-scale-check diff <dirA> <dirB> [--max N] [--within1 PCT]\n"
                 "  neon-scale-check shared-buffer [--images DIR] [--verbose]\n"
                 "  neon-scale-check sequence [--sequences N] [--frames F] [--seed S] [--only K] [--isolate] [--digest]\n"
                 "                            [--dump DIR] [--verbose]\n"
                 "  neon-scale-check mirrors [--only SHORTCUT] [--verbose]\n"
                 "  neon-scale-check instances [--variants V] [--frames F] [--bypass MASK] [--time] [--time-only] [--dither] [--memory] [--grid N] [--dump DIR] [--verbose]\n"
                 "  neon-scale-check notch [--dump DIR] [--frames F]\n"
                 "  neon-scale-check render-passes\n"
                 "  neon-scale-check clock [--frames K] [--dump DIR] [--verbose]\n"
                 "  neon-scale-check host [--only CASE] [--dump DIR] [--verbose]\n"
                 "  neon-scale-check context-loss [--only SCENE] [--verbose] [--max-footprint-mb N]\n"
                 "  neon-scale-check uniforms [--verbose]\n"
                 "  neon-scale-check flare-reuse [--no-time] [--digest] [--force-8bit] [--dump DIR] [--verbose]\n"
                 "  neon-scale-check spotlight-reuse [--digest] [--force-8bit] [--dump DIR] [--verbose]\n"
                 "  neon-scale-check animation-target [--verbose]\n"
                 "  neon-scale-check shapes [--verbose]\n"
                 "  neon-scale-check wrap\n"
                 "  neon-scale-check presets generate DIR [--only SUBSTRING] | presets diff DIR_A DIR_B [--ignore SUBSTRING]...\n");
    return 2;
}
