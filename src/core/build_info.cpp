// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/core/build_info.cpp
// Purpose:       Collects the build-time facts (version, compiler, build
//                type) and the run-time thread count into a Build_info.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "build_info.hpp"

#include <sstream>
#include <thread>

#include "objectica/version.hpp"

#ifndef OBJ_BUILD_TYPE
#define OBJ_BUILD_TYPE ""
#endif

namespace objectica {

namespace {

// The compiler's name and version, as "GNU 13.3.0"; "unknown" for any
// other than GCC and Clang.
std::string
compiler_name()
{
    std::ostringstream out;
#if defined(__clang__)
    out << "Clang " << __clang_major__ << '.' << __clang_minor__ << '.'
        << __clang_patchlevel__;
#elif defined(__GNUC__)
    out << "GNU " << __GNUC__ << '.' << __GNUC_MINOR__ << '.'
        << __GNUC_PATCHLEVEL__;
#else
    out << "unknown";
#endif
    return out.str();
}

}  // namespace

// Gathers the facts of this build and the machine's thread count now.
Build_info
build_info()
{
    Build_info info;
    info.version = OBJECTICA_VERSION;
    info.compiler = compiler_name();
    info.build_type = OBJ_BUILD_TYPE;
    info.gpu_backend = false;
    info.hardware_threads = std::thread::hardware_concurrency();
    return info;
}

// The fields as lines of text, a label and a value on each.
std::string
format_build_info(const Build_info &info)
{
    std::ostringstream out;
    out << "version           " << info.version << '\n'
        << "compiler          " << info.compiler << '\n'
        << "build type        "
        << (info.build_type.empty() ? "not recorded" : info.build_type)
        << '\n'
        << "gpu back end      "
        << (info.gpu_backend ? "built" : "not built") << '\n'
        << "hardware threads  ";
    if (info.hardware_threads == 0) {
        out << "unknown";
    } else {
        out << info.hardware_threads;
    }
    out << '\n';
    return out.str();
}

}  // namespace objectica
