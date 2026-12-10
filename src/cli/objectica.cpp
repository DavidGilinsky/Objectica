// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/cli/objectica.cpp
// Purpose:       The objectica command-line program. Each pipeline stage will
//                be a subcommand in the table below; for now it reports what
//                the build is.
// Created:       2026-12-10
// Last Modified: 2026-12-10
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <cstdlib>
#include <cstring>
#include <iostream>

#include "build_info.hpp"
#include "objectica/version.hpp"

namespace {

// A subcommand receives the arguments after its own name.
typedef int (*Command_fn)(int argc, char **argv);

struct Command {
    const char *name;
    const char *summary;
    Command_fn run;
};

int
cmd_info(int argc, char **argv)
{
    (void)argv;
    if (argc != 0) {
        std::cerr << "objectica info: takes no arguments\n";
        return EXIT_FAILURE;
    }
    std::cout << objectica::format_build_info(objectica::build_info());
    return EXIT_SUCCESS;
}

// One row per subcommand. Pipeline stages are added here as they are built.
const Command k_commands[] = {
    {"info", "show version, compiler, and what this build can use", cmd_info},
};

void
print_help(std::ostream &out)
{
    out << "objectica " << OBJECTICA_VERSION
        << " - solar system object detection and measurement\n\n"
        << "Usage: objectica [--version | --help] <command> [args]\n\n"
        << "Commands:\n";
    for (const Command &c : k_commands) {
        out << "  " << c.name << "    " << c.summary << '\n';
    }
}

}  // namespace

int
main(int argc, char **argv)
{
    if (argc < 2) {
        print_help(std::cerr);
        return EXIT_FAILURE;
    }
    const char *arg = argv[1];
    if (std::strcmp(arg, "--version") == 0) {
        std::cout << "objectica " << OBJECTICA_VERSION << '\n';
        return EXIT_SUCCESS;
    }
    if (std::strcmp(arg, "--help") == 0 || std::strcmp(arg, "-h") == 0) {
        print_help(std::cout);
        return EXIT_SUCCESS;
    }
    for (const Command &c : k_commands) {
        if (std::strcmp(arg, c.name) == 0) {
            return c.run(argc - 2, argv + 2);
        }
    }
    std::cerr << "objectica: unknown command '" << arg << "'\n\n";
    print_help(std::cerr);
    return EXIT_FAILURE;
}
