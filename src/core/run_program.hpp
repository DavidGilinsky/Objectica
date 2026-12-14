// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/core/run_program.hpp
// Purpose:       Running another program and waiting for it, with what it
//                prints sent to a file.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// The program is started directly, not through a shell, so an argument is
// passed as it is whatever characters it holds. Linux only (fork, execv).
#pragma once

#include <string>
#include <vector>

namespace objectica {

// Runs `arguments[0]` (a path; no search of PATH) with the rest as its
// arguments, sends its standard output and standard error to `output_path`
// (replacing the file; an empty path leaves them where they are), and
// waits. Returns its exit status, or 128 plus the signal that ended it.
// Throws std::runtime_error when the program cannot be started at all or
// the output file cannot be made.
int run_program(const std::vector<std::string> &arguments,
    const std::string &output_path);

// The path of the program that is running, from /proc/self/exe. Throws
// std::runtime_error when it cannot be read.
std::string own_program_path();

}  // namespace objectica
