// Prints the field table, one "path TYPE" line per descriptor, for
// tools/check-config-fields.py (the completeness ctest). No GL.
#include "core/config-fields.h"

#include <cstdio>

using namespace EdgeLighting;

namespace
{
    const char *TypeName(FieldType type)
    {
        switch (type)
        {
        case FieldType::BOOL:
        {
            return "BOOL";
        }
        case FieldType::INT:
        {
            return "INT";
        }
        case FieldType::UINT:
        {
            return "UINT";
        }
        case FieldType::FLOAT:
        {
            return "FLOAT";
        }
        case FieldType::VEC2:
        {
            return "VEC2";
        }
        case FieldType::VEC3:
        {
            return "VEC3";
        }
        case FieldType::VEC4:
        {
            return "VEC4";
        }
        case FieldType::ENUM:
        {
            return "ENUM";
        }
        }
        return "?";
    }
} // namespace

int main()
{
    size_t count = 0;
    const FieldDescriptor *fields = GetFieldDescriptors(count);
    for (size_t i = 0; i < count; ++i)
    {
        std::printf("%s %s\n", fields[i].path, TypeName(fields[i].type));
    }
    return 0;
}
