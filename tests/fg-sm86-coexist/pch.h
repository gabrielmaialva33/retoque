#pragma once

#include <algorithm>
#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <optional>
#include <queue>
#include <string>
#include <vector>

namespace fs = std::filesystem;

inline fs::path File(const fs::path& path)
{
    fs::create_directories(path.parent_path());
    std::ofstream(path).put('x');
    return path;
}

inline int failures = 0;
inline void Check(bool ok, const char* label)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", label);
        ++failures;
    }
}
