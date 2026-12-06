#include "panel-labels.h"

#include <algorithm>
#include <cctype>

namespace DemoCommon
{
    std::vector<std::string> SplitPath(const std::string &path)
    {
        std::vector<std::string> parts;
        size_t start = 0;
        while (start <= path.size())
        {
            const size_t dot = path.find('.', start);
            const size_t end = (dot == std::string::npos) ? path.size() : dot;
            parts.push_back(path.substr(start, end - start));
            start = end + 1;
        }
        return parts;
    }

    namespace
    {
        /// "glowRadius" -> {"glow", "Radius"}; a run of capitals ("LUTSize") splits before its last one.
        std::vector<std::string> SplitWords(const std::string &camel)
        {
            std::vector<std::string> words;
            std::string current;
            for (size_t i = 0; i < camel.size(); ++i)
            {
                const char c = camel[i];
                if (!current.empty() && std::isupper(static_cast<unsigned char>(c)))
                {
                    const char prev = camel[i - 1];
                    const bool nextLower =
                        i + 1 < camel.size() && std::islower(static_cast<unsigned char>(camel[i + 1]));
                    const bool prevLower =
                        std::islower(static_cast<unsigned char>(prev)) || std::isdigit(static_cast<unsigned char>(prev));
                    if (prevLower || (std::isupper(static_cast<unsigned char>(prev)) && nextLower))
                    {
                        words.push_back(current);
                        current.clear();
                    }
                }
                current += c;
            }
            if (!current.empty())
            {
                words.push_back(current);
            }
            return words;
        }

        std::string ToLower(std::string word)
        {
            for (char &ch : word)
            {
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            }
            return word;
        }

        std::string ToUpper(std::string word)
        {
            for (char &ch : word)
            {
                ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            }
            return word;
        }
    } // namespace

    std::string Humanize(const std::string &camel)
    {
        const std::vector<std::string> words = SplitWords(camel);
        std::string out;
        for (size_t w = 0; w < words.size(); ++w)
        {
            std::string word = words[w];
            const bool typedAcronym =
                word.size() > 1 &&
                std::all_of(word.begin(), word.end(), [](unsigned char ch) { return std::isupper(ch) != 0; });
            if (!typedAcronym)
            {
                word = ToLower(word);
                if (IsAcronym(word))
                {
                    word = ToUpper(word);
                }
                else if (w == 0)
                {
                    word[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(word[0])));
                }
            }
            out += (w == 0 ? "" : " ") + word;
        }
        return out;
    }

    std::string Singular(const std::string &plural)
    {
        if (plural.size() > 1 && plural.back() == 's' && plural[plural.size() - 2] != 's')
        {
            return plural.substr(0, plural.size() - 1);
        }
        return plural;
    }

    /// Words a label keeps in capitals ("Gradient LUT size").
    bool IsAcronym(const std::string &lowered)
    {
        static const char *const ACRONYMS[] = {"lut", "rgb", "hsv", "hsl", "hdr", "uv"};
        for (const char *a : ACRONYMS)
        {
            if (lowered == a)
            {
                return true;
            }
        }
        return false;
    }


    const char *FormatFor(double span)
    {
        if (span >= 1000.0)
        {
            return "%.0f";
        }
        if (span >= 20.0)
        {
            return "%.1f";
        }
        if (span >= 1.5)
        {
            return "%.2f";
        }
        return "%.3f";
    }
} // namespace DemoCommon
