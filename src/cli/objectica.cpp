// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/cli/objectica.cpp
// Purpose:       The objectica command-line program. Each pipeline stage is a
//                subcommand in the table below.
// Created:       2026-12-10
// Last Modified: 2026-12-10
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <iostream>
#include <string>

#include "bayer.hpp"
#include "build_info.hpp"
#include "dialect.hpp"
#include "fits_file.hpp"
#include "objectica/version.hpp"
#include "utc_time.hpp"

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

// Where the dialect table is, in order of preference: the command line, the
// OBJECTICA_DIALECTS environment variable, the installed copy, and last the
// copy in the source tree this program was built from.
std::string
find_dialect_table(const std::string &from_option)
{
    if (!from_option.empty()) {
        return from_option;
    }
    const char *env = std::getenv("OBJECTICA_DIALECTS");
    if (env != nullptr && *env != '\0') {
        return env;
    }
    const char *candidates[] = {OBJ_INSTALL_DATA_DIR "/dialects.json",
                                OBJ_SOURCE_CONFIG_DIR "/dialects.json"};
    for (const char *path : candidates) {
        std::FILE *f = std::fopen(path, "r");
        if (f != nullptr) {
            std::fclose(f);
            return path;
        }
    }
    return candidates[0];
}

void
print_row(const char *label, const std::string &value,
    const objectica::Frame_meta &meta, const char *field)
{
    std::printf("%-18s%s", label, value.c_str());
    const auto it = meta.sources.find(field);
    if (it != meta.sources.end()) {
        std::printf("  [%s]", it->second.c_str());
    }
    std::printf("\n");
}

std::string
number_text(double v, int decimals)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    return buf;
}

void
print_number(const char *label, const std::optional<double> &v, int decimals,
    const objectica::Frame_meta &meta, const char *field)
{
    print_row(label, v ? number_text(*v, decimals) : "-", meta, field);
}

void
print_text(const char *label, const std::optional<std::string> &v,
    const objectica::Frame_meta &meta, const char *field)
{
    print_row(label, v ? *v : "-", meta, field);
}

// What one frame's header says, with the keyword each fact came from in
// brackets. Site coordinates are printed because the file is the user's own.
int
cmd_frame(int argc, char **argv)
{
    std::string dialects_option;
    std::string path;
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--dialects" && i + 1 < argc) {
            dialects_option = argv[++i];
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "objectica frame: unknown option '" << arg << "'\n";
            return EXIT_FAILURE;
        } else if (path.empty()) {
            path = arg;
        } else {
            std::cerr << "objectica frame: takes one file\n";
            return EXIT_FAILURE;
        }
    }
    if (path.empty()) {
        std::cerr << "Usage: objectica frame [--dialects <table>] <file>\n";
        return EXIT_FAILURE;
    }

    using namespace objectica;
    const Dialect_table table =
        load_dialect_table(find_dialect_table(dialects_option));
    const Fits_frame frame = read_fits(path, false);
    const Frame_meta meta = resolve_frame_meta(frame.header, table);

    std::printf("%-18s%s\n", "file", path.c_str());
    std::printf("%-18s%ld x %ld\n", "size", frame.image.width,
        frame.image.height);
    std::printf("%-18s%s\n", "dialect", meta.dialect.c_str());
    print_row("frame type", frame_type_name(meta.frame_type), meta,
        "frame_type");
    print_text("instrument", meta.instrument, meta, "instrument");
    print_text("telescope", meta.telescope, meta, "telescope");
    print_text("object", meta.object, meta, "object");
    print_text("filter", meta.filter, meta, "filter");
    print_number("exposure s", meta.exposure_s, 3, meta, "exposure_s");
    print_number("gain", meta.gain, 0, meta, "gain");
    print_number("offset", meta.offset, 0, meta, "offset");
    print_number("sensor temp C", meta.ccd_temp_c, 1, meta, "ccd_temp_c");
    print_number("focal length mm", meta.focal_length_mm, 1, meta,
        "focal_length_mm");
    print_number("pixel size um", meta.pixel_size_um, 2, meta,
        "pixel_size_um");
    print_number("binning", meta.binning, 0, meta, "binning");
    const auto scale = pixel_scale_arcsec(meta);
    std::printf("%-18s%s\n", "scale arcsec/px",
        scale ? number_text(*scale, 3).c_str() : "-");
    print_number("ra deg", meta.ra_deg, 5, meta, "ra");
    print_number("dec deg", meta.dec_deg, 5, meta, "dec");
    std::printf("%-18s%s\n", "has wcs", meta.has_wcs ? "yes" : "no");
    print_number("site lat deg", meta.site_lat_deg, 5, meta, "site_lat");
    print_number("site long deg E", meta.site_long_deg, 5, meta,
        "site_long");
    print_number("site elev m", meta.site_elev_m, 1, meta, "site_elev_m");

    if (meta.bayer_pattern) {
        const auto layout = make_cfa_layout(*meta.bayer_pattern,
            meta.bayer_x_offset, meta.bayer_y_offset, meta.bottom_up,
            frame.image.height);
        print_row("color mosaic",
            layout ? cfa_text(*layout) + " as stored" : "unreadable", meta,
            "bayer_pattern");
    } else {
        std::printf("%-18s%s\n", "color mosaic", "none");
    }

    // The 2 candidate mid-exposure times, side by side. Which one is right
    // for a given capture program is an open question in the requirements;
    // this only reports what the header offers.
    print_row("start",
        meta.date_obs ? format_utc(*meta.date_obs, 6) : "-", meta,
        "date_obs");
    if (meta.date_obs && meta.exposure_s) {
        const Utc_time mid =
            add_seconds(*meta.date_obs, *meta.exposure_s / 2.0);
        std::printf("%-18s%s\n", "start + exp/2",
            format_utc(mid, 6).c_str());
        if (meta.date_avg) {
            print_row("program midpoint", format_utc(*meta.date_avg, 6),
                meta, "date_avg");
            std::printf("%-18s%+.3f s\n", "midpoint - (s+e/2)",
                seconds_between(mid, *meta.date_avg));
        }
    }
    for (const std::string &w : meta.warnings) {
        std::printf("%-18s%s\n", "warning", w.c_str());
    }
    return EXIT_SUCCESS;
}

// One row per subcommand. Pipeline stages are added here as they are built.
const Command k_commands[] = {
    {"info", "show version, compiler, and what this build can use",
        cmd_info},
    {"frame", "show what one frame's header says, and where each fact came "
        "from", cmd_frame},
};

void
print_help(std::ostream &out)
{
    out << "objectica " << OBJECTICA_VERSION
        << " - solar system object detection and measurement\n\n"
        << "Usage: objectica [--version | --help] <command> [args]\n\n"
        << "Commands:\n";
    for (const Command &c : k_commands) {
        std::string name = c.name;
        name.resize(8, ' ');
        out << "  " << name << c.summary << '\n';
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
            try {
                return c.run(argc - 2, argv + 2);
            } catch (const std::exception &e) {
                std::cerr << "objectica " << arg << ": " << e.what() << '\n';
                return EXIT_FAILURE;
            }
        }
    }
    std::cerr << "objectica: unknown command '" << arg << "'\n\n";
    print_help(std::cerr);
    return EXIT_FAILURE;
}
