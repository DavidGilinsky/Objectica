// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/run_program_test.cpp
// Purpose:       Tests of running another program: its exit status, its
//                output in a file, and arguments passed untouched.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// usage: run_program_test <work folder>

#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>

#include "run_program.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

// The whole text of a file.
std::string
slurp(const std::string &path)
{
    std::ifstream in(path);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

}  // namespace

// Runs /bin/sh in several ways and checks the status and the output file;
// the argument is a folder to write in.
int
main(int argc, char **argv)
{
    const std::string work = argc > 1 ? argv[1] : ".";
    const std::string out = work + "/run_program_test.out";

    test::check_eq(run_program({"/bin/sh", "-c", "exit 0"}, ""), 0,
        "status 0");
    test::check_eq(run_program({"/bin/sh", "-c", "exit 3"}, ""), 3,
        "the program's own status");
    test::check_eq(run_program(
        {"/bin/sh", "-c", "echo to out; echo to err 1>&2; exit 5"}, out), 5,
        "status with output captured");
    test::check_eq(slurp(out), std::string("to out\nto err\n"),
        "both streams go to the file");
    // No shell reads the arguments: quotes, blanks, '$' and ';' arrive as
    // they are.
    const std::string odd = "a b; echo no $HOME 'q' \"d\" *";
    test::check_eq(run_program({"/bin/sh", "-c", "printf %s \"$1\"", "sh",
        odd}, out), 0, "an odd argument: status");
    test::check_eq(slurp(out), odd, "an odd argument arrives untouched");
    test::check_eq(run_program({"/bin/sh", "-c", "echo second"}, out), 0,
        "a second run");
    test::check_eq(slurp(out), std::string("second\n"),
        "the file is replaced, not added to");
    test::check_eq(run_program({"/bin/sh", "-c", "kill -TERM $$"}, ""),
        128 + 15, "128 plus the signal that ended it");
    test::check_eq(run_program({work + "/no_such_program"}, out), 127,
        "a program that cannot be started gives 127");

    bool threw = false;
    try {
        run_program({}, "");
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "no program named is an error");
    threw = false;
    try {
        run_program({"/bin/sh", "-c", "exit 0"},
            work + "/no_such_folder/out.txt");
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "an output file that cannot be made is an error");

    const std::string self = own_program_path();
    test::check(self.find("run_program_test") != std::string::npos,
        "this program's own path names it");
    std::remove(out.c_str());
    return test::test_result();
}
