// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/core/run_program.cpp
// Purpose:       Running another program and waiting for it, with what it
//                prints sent to a file.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "run_program.hpp"

#include <cerrno>
#include <cstring>
#include <stdexcept>

#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

namespace objectica {

// Starts the program with fork and execv, and waits for it.
int
run_program(const std::vector<std::string> &arguments,
    const std::string &output_path)
{
    if (arguments.empty() || arguments.front().empty()) {
        throw std::runtime_error("run_program: no program named");
    }
    int out = -1;
    if (!output_path.empty()) {
        out = open(output_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (out < 0) {
            throw std::runtime_error("cannot write " + output_path + ": " +
                std::strerror(errno));
        }
    }
    // Everything the child needs is made before the fork: between fork and
    // execv a process started from one with several threads may call only
    // the few functions that are safe there.
    std::vector<char *> argv;
    argv.reserve(arguments.size() + 1);
    for (const std::string &a : arguments) {
        argv.push_back(const_cast<char *>(a.c_str()));
    }
    argv.push_back(nullptr);

    const pid_t child = fork();
    if (child < 0) {
        const std::string why = std::strerror(errno);
        if (out >= 0) {
            close(out);
        }
        throw std::runtime_error("cannot start " + arguments.front() +
            ": " + why);
    }
    if (child == 0) {
        if (out >= 0) {
            dup2(out, STDOUT_FILENO);
            dup2(out, STDERR_FILENO);
            close(out);
        }
        execv(argv[0], argv.data());
        // Reached only when the program could not be started.
        _exit(127);
    }
    if (out >= 0) {
        close(out);
    }
    int status = 0;
    while (waitpid(child, &status, 0) < 0) {
        if (errno != EINTR) {
            throw std::runtime_error("cannot wait for " + arguments.front() +
                ": " + std::strerror(errno));
        }
    }
    if (WIFEXITED(status)) {
        return WEXITSTATUS(status);
    }
    if (WIFSIGNALED(status)) {
        return 128 + WTERMSIG(status);
    }
    return 255;
}

// Reads the link /proc/self/exe.
std::string
own_program_path()
{
    char buffer[4096];
    const ssize_t length =
        readlink("/proc/self/exe", buffer, sizeof buffer - 1);
    if (length <= 0) {
        throw std::runtime_error("cannot find this program's own path");
    }
    return std::string(buffer, static_cast<std::size_t>(length));
}

}  // namespace objectica
