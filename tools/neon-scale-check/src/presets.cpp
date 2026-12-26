#include "modes.h"
#include "presets-cases.h"

#include "harness.h"

#include "config/config-fields.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace NeonScaleCheck
{
    namespace
    {
        using namespace EdgeLighting;

        const int HASH_WIDTH = 480;
        const int HASH_HEIGHT = 270;
        const char *const HASH_PREFIX = "hash ";
        const char *const FRAME_PREFIX = "frame ";

        typedef std::map<std::string, std::string> Dump;

        std::string FloatText(float f)
        {
            uint32_t bits = 0;
            std::memcpy(&bits, &f, sizeof(bits));
            char buf[48];
            std::snprintf(buf, sizeof(buf), "%08x(%.9g)", bits, static_cast<double>(f));
            return buf;
        }

        std::string ValueText(const FieldDescriptor &d, const void *p)
        {
            const int components = d.type == FieldType::VEC2 ? 2 : d.type == FieldType::VEC3 ? 3 : d.type == FieldType::VEC4 ? 4 : 1;
            switch (d.type)
            {
            case FieldType::BOOL:
            {
                return *static_cast<const bool *>(p) ? "true" : "false";
            }
            case FieldType::INT:
            case FieldType::ENUM:
            {
                int32_t v = 0;
                std::memcpy(&v, p, sizeof(v));
                return std::to_string(v);
            }
            case FieldType::UINT:
            {
                uint32_t v = 0;
                std::memcpy(&v, p, sizeof(v));
                return std::to_string(v);
            }
            default:
            {
                break;
            }
            }
            std::string out;
            for (int i = 0; i < components; ++i)
            {
                float f = 0.0f;
                std::memcpy(&f, static_cast<const char *>(p) + i * sizeof(float), sizeof(f));
                out += (i ? " " : "") + FloatText(f);
            }
            return out;
        }

        std::string IndexText(const FieldIndex &i)
        {
            return "[" + std::to_string(i.rect) + "," + std::to_string(i.item) + "," + std::to_string(i.stop) + "]";
        }

        /// The collection whose element a stop collection's parent index names.
        FieldCollection ParentItems(FieldCollection c)
        {
            switch (c)
            {
            case FieldCollection::ARC_STOPS:
            {
                return FieldCollection::ARCS;
            }
            case FieldCollection::SEGMENT_STOPS:
            {
                return FieldCollection::SEGMENTS;
            }
            default:
            {
                return FieldCollection::NEON_RECTS;
            }
            }
        }

        int Count(const Config &config, FieldCollection c, const FieldIndex &parent)
        {
            const CollectionInfo *info = GetCollectionInfo(c);
            return info ? std::max(0, info->count(config, parent)) : 0;
        }

        /// Calls @p f with the index of every element that exists of @p c.
        template <typename F>
        void ForEachElement(const Config &config, FieldCollection c, F f)
        {
            FieldIndex idx;
            switch (c)
            {
            case FieldCollection::NONE:
            {
                f(idx);
                break;
            }
            case FieldCollection::NEON_RECTS:
            {
                for (idx.rect = 0; idx.rect < Count(config, c, idx); ++idx.rect)
                {
                    f(idx);
                }
                break;
            }
            case FieldCollection::LAMPS:
            case FieldCollection::SHAPES:
            {
                for (idx.item = 0; idx.item < Count(config, c, idx); ++idx.item)
                {
                    f(idx);
                }
                break;
            }
            case FieldCollection::ARCS:
            case FieldCollection::SEGMENTS:
            {
                for (idx.rect = 0; idx.rect < Count(config, FieldCollection::NEON_RECTS, FieldIndex()); ++idx.rect)
                {
                    FieldIndex parent;
                    parent.rect = idx.rect;
                    for (idx.item = 0; idx.item < Count(config, c, parent); ++idx.item)
                    {
                        f(idx);
                    }
                }
                break;
            }
            case FieldCollection::RECT_STOPS:
            {
                for (idx.rect = 0; idx.rect < Count(config, FieldCollection::NEON_RECTS, FieldIndex()); ++idx.rect)
                {
                    FieldIndex parent;
                    parent.rect = idx.rect;
                    for (idx.stop = 0; idx.stop < Count(config, c, parent); ++idx.stop)
                    {
                        f(idx);
                    }
                }
                break;
            }
            default:
            {
                const FieldCollection items = ParentItems(c);
                for (idx.rect = 0; idx.rect < Count(config, FieldCollection::NEON_RECTS, FieldIndex()); ++idx.rect)
                {
                    FieldIndex rectParent;
                    rectParent.rect = idx.rect;
                    for (idx.item = 0; idx.item < Count(config, items, rectParent); ++idx.item)
                    {
                        FieldIndex parent = idx;
                        for (idx.stop = 0; idx.stop < Count(config, c, parent); ++idx.stop)
                        {
                            f(idx);
                        }
                        idx.stop = 0;
                    }
                }
                break;
            }
            }
        }

        /// Every leaf of every element of @p config, and every collection's
        /// size, keyed by path and index.
        Dump DumpConfig(const Config &config)
        {
            Dump out;
            size_t count = 0;
            const FieldDescriptor *fields = GetFieldDescriptors(count);
            for (size_t i = 0; i < count; ++i)
            {
                const FieldDescriptor &d = fields[i];
                ForEachElement(config, d.collection, [&](const FieldIndex &idx) {
                    const void *p = d.locateConst(config, idx);
                    out[std::string(d.path) + IndexText(idx)] = p ? ValueText(d, p) : "(null)";
                });
            }
            for (int c = 1; c < FIELD_COLLECTION_COUNT; ++c)
            {
                const FieldCollection coll = static_cast<FieldCollection>(c);
                const CollectionInfo *info = GetCollectionInfo(coll);
                if (!info)
                {
                    continue;
                }
                // The size of the vector each PARENT element holds: one entry per parent.
                FieldCollection parents = FieldCollection::NONE;
                if (info->usesItem)
                {
                    parents = ParentItems(coll);
                }
                else if (info->usesRect)
                {
                    parents = FieldCollection::NEON_RECTS;
                }
                ForEachElement(config, parents, [&](const FieldIndex &idx) {
                    out[std::string("#") + info->name + IndexText(idx)] = std::to_string(info->count(config, idx));
                });
            }
            return out;
        }

        /// Appends the lines that turn @p prev into @p now ("key = value", or
        /// "-key" for a key that is gone).
        void WriteDelta(std::ostream &os, const Dump &prev, const Dump &now)
        {
            for (const auto &kv : now)
            {
                auto it = prev.find(kv.first);
                if (it == prev.end() || it->second != kv.second)
                {
                    os << kv.first << " = " << kv.second << "\n";
                }
            }
            for (const auto &kv : prev)
            {
                if (now.find(kv.first) == now.end())
                {
                    os << "-" << kv.first << "\n";
                }
            }
        }

        void RunCase(const PresetCaseEntry &entry, const std::string &path)
        {
            PresetCase spec = entry.build();
            EdgeLightingEffect effect;
            CreateEffect(effect);
            effect.AddRenderer(RendererLayer::LENS_FLARE);
            effect.AddRenderer(RendererLayer::SPOTLIGHT);
            effect.SetConfig(spec.start);
            for (const AnimationPtr &a : spec.animations)
            {
                if (spec.captureBaseline)
                {
                    a->CaptureBaseline(spec.start);
                }
                effect.Attach(a);
                if (spec.playAtStart)
                {
                    a->Play();
                }
            }

            std::ofstream os(path);
            os << "case " << entry.name << "\n";
            Dump prev;
            for (int frame = 0; frame < PRESET_FRAMES; ++frame)
            {
                if (spec.hook)
                {
                    spec.hook(frame, effect, spec.animations);
                }
                effect.Update(spec.dts[static_cast<size_t>(frame) % spec.dts.size()]);
                const Dump now = DumpConfig(effect.GetActiveConfig());
                os << FRAME_PREFIX << frame << "\n";
                WriteDelta(os, prev, now);
                prev = now;
                char hash[24];
                std::snprintf(hash, sizeof(hash), "%016llx",
                              static_cast<unsigned long long>(HashFrame(RenderOnce(effect, HASH_WIDTH, HASH_HEIGHT))));
                os << HASH_PREFIX << hash << "\n";
            }
        }

        std::vector<std::string> ReadLines(const std::string &path, bool &ok)
        {
            std::ifstream is(path);
            ok = is.good();
            std::vector<std::string> lines;
            std::string line;
            while (std::getline(is, line))
            {
                lines.push_back(line);
            }
            return lines;
        }

        std::vector<std::string> ListTxt(const std::string &dir)
        {
            std::vector<std::string> names;
            if (DIR *d = opendir(dir.c_str()))
            {
                while (dirent *e = readdir(d))
                {
                    const std::string n = e->d_name;
                    if (n.size() > 4 && n.compare(n.size() - 4, 4, ".txt") == 0)
                    {
                        names.push_back(n);
                    }
                }
                closedir(d);
            }
            std::sort(names.begin(), names.end());
            return names;
        }

        bool IsHash(const std::string &line)
        {
            return line.compare(0, std::strlen(HASH_PREFIX), HASH_PREFIX) == 0;
        }

        /// Splits a file's lines into the config lines (frame headers and
        /// deltas, with the frame each belongs to) and the hash per frame.
        void Split(const std::vector<std::string> &lines, std::vector<std::pair<int, std::string>> &config,
                   std::vector<std::string> &hashes)
        {
            int frame = -1;
            for (const std::string &line : lines)
            {
                if (line.compare(0, std::strlen(FRAME_PREFIX), FRAME_PREFIX) == 0)
                {
                    frame = std::atoi(line.c_str() + std::strlen(FRAME_PREFIX));
                    config.push_back({frame, line});
                }
                else if (IsHash(line))
                {
                    hashes.push_back(line.substr(std::strlen(HASH_PREFIX)));
                }
                else
                {
                    config.push_back({frame, line});
                }
            }
        }

        /// Drops the config lines whose text contains any of @p ignore (a key, a
        /// "-key" removal or a "#collection" size line carries its path in the
        /// text). Frame headers stay. Frame hashes are never ignored.
        void DropIgnored(std::vector<std::pair<int, std::string>> &config, const std::vector<std::string> &ignore)
        {
            if (ignore.empty())
            {
                return;
            }
            config.erase(std::remove_if(config.begin(), config.end(),
                                        [&](const std::pair<int, std::string> &line)
                                        {
                                            if (line.second.compare(0, std::strlen(FRAME_PREFIX), FRAME_PREFIX) == 0)
                                            {
                                                return false;
                                            }
                                            for (const std::string &s : ignore)
                                            {
                                                if (line.second.find(s) != std::string::npos)
                                                {
                                                    return true;
                                                }
                                            }
                                            return false;
                                        }),
                         config.end());
        }

        /// Keys the E1 shapes added: only B (the new build) has them. A pre-E1
        /// dump cannot show them, so --legacy-paths does not drop them blindly: it
        /// requires each to hold the value a scene that never heard of shapes
        /// gets (CheckNewKey), so a binding, a default or an erase that moved a
        /// shape reference still shows. Frame hashes are never dropped.
        const char *const LEGACY_NEW_KEYS[] = {"shapes[].id",          "shapes[].enable",      "#shapes",
                                               "neon.rects[].shapeId", ".followShape",         "debug.shape",
                                               "debug.rect",           "clipFollowsShape",     "clipShape"};

        /// The value of a dump line "key[r,i,s] = value" (everything after " = ").
        std::string LineValue(const std::string &line)
        {
            const size_t eq = line.find(" = ");
            return eq == std::string::npos ? std::string() : line.substr(eq + 3);
        }

        /// The first index of a dump line's [rect,item,stop] token.
        bool LineIndex(const std::string &line, int &rect, int &item)
        {
            const size_t open = line.rfind('[', line.find(" = "));
            int stop = 0;
            return open != std::string::npos && std::sscanf(line.c_str() + open, "[%d,%d,%d]", &rect, &item, &stop) == 3;
        }

        /// Whether the new-key @p line holds what an E1-unaware scene gives it:
        /// every shape enabled and numbered by its slot (id = slot + 1), rect r
        /// on the default shape (0) or on shape r + 1 - the shape of "rect i sits
        /// on shape i" - one shape per rect (the #shapes count equals the rect
        /// count, or 1 for an empty group), and every follow / debug / clip
        /// reference left at its default (0 or false).
        bool CheckNewKey(const std::string &line, int rectCount, std::string &why)
        {
            const std::string value = LineValue(line);
            int rect = 0;
            int item = 0;
            const bool indexed = LineIndex(line, rect, item);
            const auto bad = [&](const char *rule)
            {
                why = std::string(rule) + ": \"" + line + "\"";
                return false;
            };
            if (line.find("shapes[].enable") != std::string::npos)
            {
                return value == "true" ? true : bad("a shape is disabled");
            }
            if (line.find("shapes[].id") != std::string::npos)
            {
                return indexed && value == std::to_string(item + 1) ? true : bad("a shape id is not slot + 1");
            }
            if (line.find("#shapes") != std::string::npos)
            {
                return value == std::to_string(std::max(rectCount, 1)) ? true : bad("shape count is not one per rect");
            }
            if (line.find("neon.rects[].shapeId") != std::string::npos)
            {
                return indexed && (value == "0" || value == std::to_string(rect + 1)) ? true : bad("a rect names another rect's shape");
            }
            if (line.find("clipFollowsShape") != std::string::npos)
            {
                return value == "false" ? true : bad("the clip follows a shape");
            }
            return value == "0" ? true : bad("a layer follows a shape");
        }

        /// Rewrites one config line of a pre-E1 dump to the E1 paths: the rect
        /// geometry and the one-sided cut moved from "neon.rects[]" to
        /// "shapes[]", and the rect index of their [rect,item,stop] token
        /// became the shape's item index (every scene gave rect i shape i).
        /// Any other line is returned unchanged.
        std::string LegacyRewrite(const std::string &line)
        {
            const bool removal = !line.empty() && line[0] == '-';
            const size_t start = removal ? 1 : 0;
            static const char *const MOVED[] = {"neon.rects[].geometry.", "neon.rects[].glowSide"};
            for (const char *prefix : MOVED)
            {
                const size_t len = std::strlen(prefix);
                if (line.compare(start, len, prefix) != 0)
                {
                    continue;
                }
                const size_t open = line.find('[', start + len);
                const size_t close = line.find(']', open == std::string::npos ? 0 : open);
                if (open == std::string::npos || close == std::string::npos)
                {
                    return line;
                }
                int rect = 0;
                int item = 0;
                int stop = 0;
                if (std::sscanf(line.c_str() + open, "[%d,%d,%d]", &rect, &item, &stop) != 3)
                {
                    return line;
                }
                const std::string leaf = line.substr(start + std::strlen("neon.rects[]."), open - (start + std::strlen("neon.rects[].")));
                char token[48];
                std::snprintf(token, sizeof(token), "[%d,%d,%d]", item, rect, stop);
                return std::string(removal ? "-" : "") + "shapes[]." + leaf + token + line.substr(close + 1);
            }
            return line;
        }

        bool IsLegacyNewKey(const std::string &line)
        {
            for (const char *k : LEGACY_NEW_KEYS)
            {
                if (line.find(k) != std::string::npos)
                {
                    return true;
                }
            }
            return false;
        }

        /// The --legacy-paths comparison of the config lines: A rewritten, the
        /// new keys dropped, each frame's lines compared as a SORTED SET (the
        /// rewrite changes the keys' order). Returns the first differing line
        /// text in @p what, empty when equal.
        bool LegacyConfigEqual(std::vector<std::pair<int, std::string>> ca, std::vector<std::pair<int, std::string>> cb,
                               std::string &what)
        {
            std::map<int, std::vector<std::string>> fa;
            std::map<int, std::vector<std::string>> fb;
            // The rect count of each B frame, for the shape count's check.
            std::map<int, int> rectCountB;
            for (auto &l : cb)
            {
                if (l.second.compare(0, std::strlen("#neon.rects[0,"), "#neon.rects[0,") == 0)
                {
                    rectCountB[l.first] = std::atoi(LineValue(l.second).c_str());
                }
            }
            for (auto &l : cb)
            {
                if (l.second.compare(0, std::strlen(FRAME_PREFIX), FRAME_PREFIX) != 0 && IsLegacyNewKey(l.second))
                {
                    std::string why;
                    if (!CheckNewKey(l.second, rectCountB[l.first], why))
                    {
                        what = "frame " + std::to_string(l.first) + ": a key E1 added is not at its default: " + why;
                        return false;
                    }
                }
            }
            for (auto &l : ca)
            {
                if (l.second.compare(0, std::strlen(FRAME_PREFIX), FRAME_PREFIX) != 0)
                {
                    const std::string r = LegacyRewrite(l.second);
                    if (!IsLegacyNewKey(r))
                    {
                        fa[l.first].push_back(r);
                    }
                }
            }
            for (auto &l : cb)
            {
                if (l.second.compare(0, std::strlen(FRAME_PREFIX), FRAME_PREFIX) != 0 && !IsLegacyNewKey(l.second))
                {
                    fb[l.first].push_back(l.second);
                }
            }
            fa[-1];
            fb[-1];
            for (auto &kv : fa)
            {
                std::sort(kv.second.begin(), kv.second.end());
            }
            for (auto &kv : fb)
            {
                std::sort(kv.second.begin(), kv.second.end());
            }
            if (fa.size() != fb.size())
            {
                what = "frame count differs";
                return false;
            }
            for (const auto &kv : fa)
            {
                const auto it = fb.find(kv.first);
                if (it == fb.end() || it->second != kv.second)
                {
                    std::vector<std::string> onlyA;
                    std::vector<std::string> onlyB;
                    const std::vector<std::string> empty;
                    const std::vector<std::string> &vb = it == fb.end() ? empty : it->second;
                    std::set_difference(kv.second.begin(), kv.second.end(), vb.begin(), vb.end(), std::back_inserter(onlyA));
                    std::set_difference(vb.begin(), vb.end(), kv.second.begin(), kv.second.end(), std::back_inserter(onlyB));
                    what = "frame " + std::to_string(kv.first) + ": A-only \"" + (onlyA.empty() ? "" : onlyA[0]) +
                           "\" B-only \"" + (onlyB.empty() ? "" : onlyB[0]) + "\"";
                    return false;
                }
            }
            return true;
        }

        /// Compares one case; prints what differs. Returns true when equal.
        bool DiffCase(const std::string &name, const std::string &fileA, const std::string &fileB,
                      const std::vector<std::string> &ignore, bool legacyPaths)
        {
            bool okA = false;
            bool okB = false;
            const std::vector<std::string> a = ReadLines(fileA, okA);
            const std::vector<std::string> b = ReadLines(fileB, okB);
            if (!okA || !okB)
            {
                std::printf("DIFF %s: cannot read %s\n", name.c_str(), okA ? fileB.c_str() : fileA.c_str());
                return false;
            }
            std::vector<std::pair<int, std::string>> ca;
            std::vector<std::pair<int, std::string>> cb;
            std::vector<std::string> ha;
            std::vector<std::string> hb;
            Split(a, ca, ha);
            Split(b, cb, hb);
            DropIgnored(ca, ignore);
            DropIgnored(cb, ignore);
            bool same = true;
            if (legacyPaths)
            {
                std::string what;
                if (!LegacyConfigEqual(ca, cb, what))
                {
                    same = false;
                    std::printf("DIFF %s: config (legacy paths), %s\n", name.c_str(), what.c_str());
                }
                ca.clear();
                cb.clear();
            }
            const size_t n = std::min(ca.size(), cb.size());
            for (size_t i = 0; i < n && same; ++i)
            {
                if (ca[i].second != cb[i].second)
                {
                    same = false;
                    std::printf("DIFF %s: frame %d, config: A \"%s\" vs B \"%s\"\n", name.c_str(), ca[i].first,
                                ca[i].second.c_str(), cb[i].second.c_str());
                }
            }
            if (same && ca.size() != cb.size())
            {
                same = false;
                const bool aLonger = ca.size() > cb.size();
                const auto &extra = aLonger ? ca[n] : cb[n];
                std::printf("DIFF %s: frame %d, config: %s has extra line \"%s\"\n", name.c_str(), extra.first,
                            aLonger ? "A" : "B", extra.second.c_str());
            }
            for (size_t i = 0; i < std::min(ha.size(), hb.size()); ++i)
            {
                if (ha[i] != hb[i])
                {
                    same = false;
                    std::printf("DIFF %s: frame %zu, frame hash: A %s vs B %s\n", name.c_str(), i, ha[i].c_str(), hb[i].c_str());
                    break;
                }
            }
            if (ha.size() != hb.size())
            {
                same = false;
                std::printf("DIFF %s: frame hash count A %zu vs B %zu\n", name.c_str(), ha.size(), hb.size());
            }
            return same;
        }

        int GeneratePresets(int argc, char **argv)
        {
            if (argc < 4)
            {
                std::fprintf(stderr, "usage: neon-scale-check presets generate DIR [--only SUBSTRING]\n");
                return 2;
            }
            const std::string dir = argv[3];
            std::string only;
            for (int i = 4; i + 1 < argc; ++i)
            {
                if (std::strcmp(argv[i], "--only") == 0)
                {
                    only = argv[i + 1];
                }
            }
            mkdir(dir.c_str(), 0755);
            GLSession gl;
            const auto start = std::chrono::steady_clock::now();
            int cases = 0;
            for (const PresetCaseEntry &entry : GetPresetCases())
            {
                if (!only.empty() && std::string(entry.name).find(only) == std::string::npos)
                {
                    continue;
                }
                RunCase(entry, dir + "/" + entry.name + ".txt");
                ++cases;
            }
            const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            std::printf("presets: %d cases x %d frames written to %s in %.1f s\n", cases, PRESET_FRAMES, dir.c_str(), seconds);
            return 0;
        }

        int DiffPresets(int argc, char **argv)
        {
            // Options may come anywhere after "diff". They used to be read only
            // after the two directories, so "--ignore .id A B" took "--ignore"
            // and ".id" as the directories, listed no case in either and
            // printed PASS: a gate that compared nothing. Any option is now
            // recognised wherever it sits, an unknown one is refused, and a
            // side with no case fails.
            const char *usage = "usage: neon-scale-check presets diff DIR_A DIR_B [--legacy-paths] [--ignore SUBSTRING]...\n";
            std::vector<std::string> dirs;
            std::vector<std::string> ignore;
            bool legacyPaths = false;
            for (int i = 3; i < argc; ++i)
            {
                if (std::strcmp(argv[i], "--legacy-paths") == 0)
                {
                    legacyPaths = true;
                }
                else if (std::strcmp(argv[i], "--ignore") == 0)
                {
                    if (i + 1 >= argc)
                    {
                        std::fprintf(stderr, "presets diff: --ignore needs a SUBSTRING\n%s", usage);
                        return 2;
                    }
                    ignore.push_back(argv[++i]);
                }
                else if (std::strncmp(argv[i], "--", 2) == 0)
                {
                    std::fprintf(stderr, "presets diff: unknown option %s\n%s", argv[i], usage);
                    return 2;
                }
                else
                {
                    dirs.push_back(argv[i]);
                }
            }
            if (dirs.size() != 2)
            {
                std::fprintf(stderr, "%s", usage);
                return 2;
            }
            const std::string &dirA = dirs[0];
            const std::string &dirB = dirs[1];
            const std::vector<std::string> na = ListTxt(dirA);
            const std::vector<std::string> nb = ListTxt(dirB);
            if (na.empty() || nb.empty())
            {
                std::printf("presets diff: no case in %s - FAIL\n", na.empty() ? dirA.c_str() : dirB.c_str());
                return 1;
            }
            int differing = 0;
            for (const std::string &n : na)
            {
                if (!std::binary_search(nb.begin(), nb.end(), n))
                {
                    std::printf("DIFF %s: only in A\n", n.c_str());
                    ++differing;
                    continue;
                }
                if (!DiffCase(n.substr(0, n.size() - 4), dirA + "/" + n, dirB + "/" + n, ignore, legacyPaths))
                {
                    ++differing;
                }
            }
            for (const std::string &n : nb)
            {
                if (!std::binary_search(na.begin(), na.end(), n))
                {
                    std::printf("DIFF %s: only in B\n", n.c_str());
                    ++differing;
                }
            }
            std::printf("presets diff: %zu case(s) in A, %zu in B, %d differ - %s\n", na.size(), nb.size(), differing,
                        differing == 0 ? "PASS" : "FAIL");
            return differing == 0 ? 0 : 1;
        }
    }

    /// `neon-scale-check presets generate DIR` and `presets diff A B`: the
    /// gate B5 of docs/design/architecture-redesign-plan.md holds the
    /// animation rebuild to - every preset, and every way the library composes
    /// animations, renders the same frames as before.
    ///
    /// `generate` runs each case of presets-cases.cpp (a start config, a set
    /// of animations, 120 frames at a fixed or irregular dt) and writes one
    /// text file per case, DIR/<case>.txt. Per frame it records
    ///   - the ACTIVE config: every leaf of every element, walked from the
    ///     field table, as exact float bits in hex (plus the decimal for a
    ///     reader), and every collection's size - written in full for frame
    ///     0 and as a delta from the previous frame after that;
    ///   - an FNV-1a 64 hash of the frame read back through CaptureUtil at
    ///     480 x 270, neon scale 0.5, with the flare and the spotlight
    ///     layers on.
    /// The config dump is the primary signal (exact, independent of the GPU);
    /// the hash is the secondary one and only compares between runs on the
    /// same GPU and driver.
    ///
    /// `diff` compares two such directories and returns non-zero on any
    /// difference, naming the case, the frame and the first differing field
    /// path, or "frame hash". `generate` needs a GL context (the hashes);
    /// `diff` does not.
    int PresetsCheck(int argc, char **argv)
    {
        if (argc >= 3 && std::strcmp(argv[2], "generate") == 0)
        {
            return GeneratePresets(argc, argv);
        }
        if (argc >= 3 && std::strcmp(argv[2], "diff") == 0)
        {
            return DiffPresets(argc, argv);
        }
        std::fprintf(stderr, "usage: neon-scale-check presets generate DIR [--only SUBSTRING]\n"
                             "       neon-scale-check presets diff DIR_A DIR_B [--legacy-paths] [--ignore SUBSTRING]...\n");
        return 2;
    }
}
