// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/core/build_info.hpp
// Purpose:       What this build is: version, compiler, build type, and which
//                optional back ends were compiled in. Recorded with every
//                measurement so a result can be traced to the code that
//                produced it.
// Created:       2026-12-10
// Last Modified: 2026-12-10
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <string>

namespace objectica {

struct Build_info {
    std::string version;        // "0.1.0"
    std::string compiler;       // "GNU 13.3.0"
    std::string build_type;     // "RelWithDebInfo"; empty if not recorded
    bool gpu_backend;           // false until the CUDA back end exists
    unsigned hardware_threads;  // as the OS reports now; 0 if unknown
};

// Never fails. hardware_threads is read at call time, the rest at build time.
Build_info build_info();

// One "name value" line per field, for `objectica info` and for logs.
std::string format_build_info(const Build_info &info);

}  // namespace objectica
