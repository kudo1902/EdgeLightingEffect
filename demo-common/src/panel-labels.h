#ifndef _EDGE_LIGHTING_DEMO_COMMON_PANEL_LABELS_H_
#define _EDGE_LIGHTING_DEMO_COMMON_PANEL_LABELS_H_

#include <string>
#include <vector>

namespace DemoCommon
{
    /// "a.b[].c" -> {"a", "b[]", "c"}.
    std::vector<std::string> SplitPath(const std::string &path);

    /// "glowRadius" -> "Glow radius"; an acronym word ("LUT", "RGB", ...) is
    /// kept in capitals.
    std::string Humanize(const std::string &camel);

    /// "arcs" -> "arc" (what one element of a collection is called).
    std::string Singular(const std::string &plural);

    /// Whether a lower-case word is one the labels spell in capitals.
    bool IsAcronym(const std::string &lowered);

    /// printf format for a slider over @p span: fewer digits where the range is
    /// wide (whole units only from 1000 up, the pixel extents).
    const char *FormatFor(double span);
} // namespace DemoCommon

#endif // _EDGE_LIGHTING_DEMO_COMMON_PANEL_LABELS_H_
