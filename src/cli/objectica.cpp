// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/cli/objectica.cpp
// Purpose:       The objectica command-line program. Each pipeline stage is a
//                subcommand in the table below.
// Created:       2026-12-10
// Last Modified: 2026-12-19
// Version:       0.9.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <iostream>
#include <limits>
#include <memory>
#include <chrono>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "background.hpp"
#include "bad_pixels.hpp"
#include "bayer.hpp"
#include "build_info.hpp"
#include "calibrate.hpp"
#include "catalog_cache.hpp"
#include "detection.hpp"
#include "dialect.hpp"
#include "find.hpp"
#include "fits_file.hpp"
#include "gaia_catalog.hpp"
#include "solve.hpp"
#include "wcs_cards.hpp"
#include "zero_point.hpp"
#include "frame_quality.hpp"
#include "grappa_catalog.hpp"
#include "sky_sources.hpp"
#include "master.hpp"
#include "measure.hpp"
#include "objectica/version.hpp"
#include "night_windows.hpp"
#include "nina_sequence.hpp"
#include "observatory.hpp"
#include "designation.hpp"
#include "orbit_file.hpp"
#include "data_sets.hpp"
#include "mpc_api.hpp"
#include "screening.hpp"
#include "known_objects.hpp"
#include "known_trail.hpp"
#include "precise.hpp"
#include "planner.hpp"
#include "ades.hpp"
#include "ades_check.hpp"
#include "report.hpp"
#include "sha256.hpp"
#include "submit.hpp"
#include "eop_file.hpp"
#include "parallel.hpp"
#include "psf_field.hpp"
#include "selection.hpp"
#include "sequence.hpp"
#include "utc_time.hpp"
#include "wbpp_log.hpp"
#include "run_program.hpp"
#ifdef OBJ_WITH_DB
#include "db_settings.hpp"
#include "migrations.hpp"
#include "accounts.hpp"
#include "review_store.hpp"
#include "night_store.hpp"
#include "review_server.hpp"
#ifdef OBJ_WITH_TLS
#include "tls.hpp"
#endif
#endif

namespace {

// A subcommand receives the arguments after its own name.
typedef int (*Command_fn)(int argc, char **argv);

struct Command {
    const char *name;
    const char *summary;
    Command_fn run;
};

// Prints what this build is: version, compiler, build type, what computes
// precise positions, and the thread limit in force. Takes no arguments.
int
cmd_info(int argc, char **argv)
{
    (void)argv;
    if (argc != 0) {
        std::cerr << "objectica info: takes no arguments\n";
        return EXIT_FAILURE;
    }
    std::cout << objectica::format_build_info(objectica::build_info());
    // What computes the precise positions of known objects.
    const std::string precise = objectica::assist_versions();
    std::cout << "precise positions "
              << (precise.empty() ? "not in this build (no ASSIST)" : precise)
              << "\n";
#ifdef OBJ_WITH_DB
    std::cout << "database layer    MariaDB Connector/C\n";
#else
    std::cout << "database layer    not in this build\n";
#endif
    // How many threads a command run this way would start.
    std::cout << "threads in use    " << objectica::thread_limit() << "\n";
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

// Whether the file can be opened for reading.
bool
readable(const std::string &path)
{
    std::FILE *f = std::fopen(path.c_str(), "r");
    if (f == nullptr) {
        return false;
    }
    std::fclose(f);
    return true;
}

// Where the observer's own file is: the command line, the
// OBJECTICA_OBSERVATORY environment variable, the user's configuration
// directory, then /etc. Empty when there is none, which is not an error:
// the frame command then reports the header alone.
std::string
find_observatory(const std::string &from_option)
{
    if (!from_option.empty()) {
        return from_option;
    }
    const char *env = std::getenv("OBJECTICA_OBSERVATORY");
    if (env != nullptr && *env != '\0') {
        return env;
    }
    std::vector<std::string> candidates;
    const char *xdg = std::getenv("XDG_CONFIG_HOME");
    const char *home = std::getenv("HOME");
    if (xdg != nullptr && *xdg != '\0') {
        candidates.push_back(std::string(xdg) + "/objectica/observatory.json");
    } else if (home != nullptr && *home != '\0') {
        candidates.push_back(std::string(home) +
            "/.config/objectica/observatory.json");
    }
    candidates.push_back("/etc/objectica/observatory.json");
    for (const std::string &path : candidates) {
        if (readable(path)) {
            return path;
        }
    }
    return "";
}

// Prints 1 line: the label, the value and, in brackets, where the frame's
// metadata says `field` came from, when it says.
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

// A number in fixed notation with that many decimals.
std::string
number_text(double v, int decimals)
{
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    return buf;
}

// A row for a number that may be absent, which prints as "-".
void
print_number(const char *label, const std::optional<double> &v, int decimals,
    const objectica::Frame_meta &meta, const char *field)
{
    print_row(label, v ? number_text(*v, decimals) : "-", meta, field);
}

// A row for text that may be absent, which prints as "-".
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
    std::string observatory_option;
    std::string path;
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--dialects" && i + 1 < argc) {
            dialects_option = argv[++i];
        } else if (arg == "--observatory" && i + 1 < argc) {
            observatory_option = argv[++i];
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
        std::cerr << "Usage: objectica frame [--dialects <table>] "
                     "[--observatory <file>] <file>\n";
        return EXIT_FAILURE;
    }

    using namespace objectica;
    const Dialect_table table =
        load_dialect_table(find_dialect_table(dialects_option));
    const Fits_frame frame = read_frame(path, false);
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
    print_number("e- per unit", meta.electrons_per_adu, 4, meta,
        "electrons_per_adu");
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

    // A plate solution the header holds, whoever wrote it.
    if (const auto held = wcs_from_header(frame.header)) {
        double ra = 0.0;
        double dec = 0.0;
        pixel_to_sky(*held, 0.5 * (frame.image.width - 1),
            0.5 * (frame.image.height - 1), ra, dec);
        std::printf("%-18sra %.6f  dec %+.6f at the middle\n",
            "plate solution", ra, dec);
        std::printf("%-18s%.5f arcsec per pixel, turned %.3f deg, %s\n", "",
            wcs_scale_arcsec(held->linear), wcs_rotation_deg(held->linear),
            held->order >= 2 ?
            ("distortion to order " + std::to_string(held->order)).c_str() :
            "no distortion");
        const auto fitted = frame.header.number("OBJNFIT");
        const auto catalog = frame.header.text("OBJREFCA");
        const auto rms_ra = frame.header.number("OBJRMSRA");
        const auto rms_dec = frame.header.number("OBJRMSDE");
        if (fitted && catalog && rms_ra && rms_dec) {
            std::printf("%-18sby objectica: %.0f %s stars, scatter %.3f "
                "arcsec in RA and %.3f in Dec\n", "", *fitted,
                catalog->c_str(), *rms_ra, *rms_dec);
        }
        const auto zp = frame.header.number("OBJZP");
        const auto zp_color = frame.header.number("OBJZPCOL");
        const auto limit = frame.header.number("OBJLIMAG");
        if (zp && zp_color) {
            std::printf("%-18s%s = %.3f - 2.5 log10(flux) at BP-RP %.2f",
                "brightness scale",
                frame.header.text("OBJZPBND").value_or("?").c_str(), *zp,
                *zp_color);
            if (limit) {
                std::printf("; limiting magnitude %.2f", *limit);
            }
            std::printf("\n");
        }
    }

    // What the observer's own file adds: which rig, which site, and the
    // mid-exposure time by that rig's stated rule.
    const std::string obs_path = find_observatory(observatory_option);
    if (obs_path.empty()) {
        std::printf("%-18s%s\n", "observatory",
            "not configured; see config/observatory.example.json");
        return EXIT_SUCCESS;
    }
    const Observatory obs = load_observatory(obs_path);
    std::printf("%-18s%s\n", "observatory", obs_path.c_str());
    const Rig_identity identity = identify_rig(obs, meta, frame.image.width,
        frame.image.height, read_archive_path(obs.archive, path));
    const Rig *rig = identity.settings;
    std::printf("%-18s%s  [%s]\n", "rig", identity.name.empty() ?
        "no rig named" : identity.name.c_str(),
        rig_source_name(identity.source));
    for (const std::string &w : identity.warnings) {
        std::printf("%-18s%s\n", "rig warning", w.c_str());
    }

    const Site_result site = resolve_site(meta, obs, rig);
    std::printf("%-18s%s\n", "site",
        site.site != nullptr ? site.site->name.c_str() : "unknown");
    for (const std::string &n : site.notes) {
        std::printf("%-18s%s\n", "site note", n.c_str());
    }
    for (const std::string &w : site.warnings) {
        std::printf("%-18s%s\n", "site warning", w.c_str());
    }

    const Frame_timing timing = resolve_timing(meta, rig);
    std::printf("%-18s%s\n", "mid-exposure",
        timing.mid_exposure ? format_utc(*timing.mid_exposure, 6).c_str() :
        "-");
    std::printf("%-18s%s\n", "time rule", timing.rule.c_str());
    if (rig != nullptr) {
        std::printf("%-18s%s\n", "clock",
            clock_kind_name(rig->time.clock));
    }
    std::printf("%-18s%s\n", "timing",
        timing.suspect ? "SUSPECT" : "ok");
    for (const std::string &r : timing.reasons) {
        std::printf("%-18s%s\n", "timing reason", r.c_str());
    }
    return EXIT_SUCCESS;
}

// Whether the name ends in .fits, .fit or .fts, in either case.
bool
is_fits_name(const std::filesystem::path &p)
{
    std::string ext = p.extension().string();
    for (char &c : ext) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return ext == ".fits" || ext == ".fit" || ext == ".fts";
}

// A number in the shortest form printf's %g gives, with no trailing zeros.
std::string
trimmed_number(double v)
{
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    return buf;
}

// The path, or the word "none" when it is empty.
std::string
or_none(const std::string &path)
{
    return path.empty() ? "none" : path;
}

// The FITS files named directly or found under the folders given, sorted.
std::vector<std::string>
gather_fits(const std::vector<std::string> &inputs)
{
    namespace fs = std::filesystem;
    std::vector<std::string> files;
    for (const std::string &input : inputs) {
        std::error_code ec;
        if (fs::is_directory(input, ec)) {
            for (fs::recursive_directory_iterator it(input,
                fs::directory_options::skip_permission_denied, ec), end;
                it != end; it.increment(ec)) {
                if (ec) {
                    break;
                }
                if (it->is_regular_file(ec) && is_fits_name(it->path())) {
                    files.push_back(it->path().string());
                }
            }
        } else {
            files.push_back(input);
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

// Where the calibration store is: the command line, the
// OBJECTICA_CALIBRATION environment variable, then the user's configuration
// directory. The file need not exist yet.
std::string
find_store(const std::string &from_option)
{
    if (!from_option.empty()) {
        return from_option;
    }
    const char *env = std::getenv("OBJECTICA_CALIBRATION");
    if (env != nullptr && *env != '\0') {
        return env;
    }
    const char *xdg = std::getenv("XDG_CONFIG_HOME");
    const char *home = std::getenv("HOME");
    if (xdg != nullptr && *xdg != '\0') {
        return std::string(xdg) + "/objectica/calibration.json";
    }
    if (home != nullptr && *home != '\0') {
        return std::string(home) + "/.config/objectica/calibration.json";
    }
    return "calibration.json";
}

// The time now in UTC, as 2026-11-03T06:00:00, to the second.
std::string
now_utc()
{
    const std::time_t t = std::time(nullptr);
    std::tm parts;
    gmtime_r(&t, &parts);
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%S", &parts);
    return buf;
}

// The sequences among the light frames named or found under `inputs`.
// Headers only, read on every core when the FITS library allows it.
std::vector<objectica::Sequence>
load_sequences(const std::vector<std::string> &inputs,
    const objectica::Dialect_table &table, const objectica::Observatory &obs,
    int &skipped, std::vector<std::string> &errors)
{
    using namespace objectica;
    const std::vector<std::string> files = gather_fits(inputs);
    std::vector<Sequence_frame> frames(files.size());
    std::vector<char> failed(files.size(), 0);
    std::mutex errors_lock;
    const unsigned threads = fits_reading_is_thread_safe() ? 0 : 1;
    parallel_ranges(static_cast<long>(files.size()), threads,
        [&](long begin, long end) {
            for (long i = begin; i < end; ++i) {
                const std::size_t n = static_cast<std::size_t>(i);
                try {
                    const Fits_frame frame = read_frame(files[n], false);
                    frames[n] = describe_frame(files[n], frame.header,
                        frame.image.width, frame.image.height, table, obs);
                } catch (const std::exception &e) {
                    failed[n] = 1;
                    std::lock_guard<std::mutex> hold(errors_lock);
                    errors.push_back(e.what());
                }
            }
        });
    std::vector<Sequence_frame> readable;
    for (std::size_t i = 0; i < frames.size(); ++i) {
        if (!failed[i]) {
            readable.push_back(std::move(frames[i]));
        }
    }
    return build_sequences(std::move(readable), skipped);
}

// A sequence's key on 1 line: rig, night, field, filter and exposure in
// seconds.
std::string
sequence_label(const objectica::Sequence_key &k)
{
    char buf[200];
    std::snprintf(buf, sizeof buf, "%s %s %s %s %gs", k.rig.c_str(),
        k.night.c_str(), k.field.c_str(), k.filter.c_str(), k.exposure_s);
    return buf;
}

// The word for a kind of master: dark, flat or bias, and "?" for any
// other frame type.
const char *
master_kind_name(objectica::Frame_type kind)
{
    using objectica::Frame_type;
    return kind == Frame_type::MasterDark ? "dark" :
        kind == Frame_type::MasterFlat ? "flat" :
        kind == Frame_type::MasterBias ? "bias" : "?";
}

// A number in its shortest form, or "-" when there is none.
std::string
optional_text(const std::optional<double> &v)
{
    char buf[32];
    if (!v) {
        return "-";
    }
    std::snprintf(buf, sizeof buf, "%g", *v);
    return buf;
}

// Registers, lists and removes the master frames Objectica may use.
int
cmd_masters(int argc, char **argv)
{
    std::string store_option, dialects_option, action;
    std::vector<std::string> paths;
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--store" && i + 1 < argc) {
            store_option = argv[++i];
        } else if (arg == "--dialects" && i + 1 < argc) {
            dialects_option = argv[++i];
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "objectica masters: unknown option '" << arg
                      << "'\n";
            return EXIT_FAILURE;
        } else if (action.empty()) {
            action = arg;
        } else {
            paths.push_back(arg);
        }
    }
    const bool ok = (action == "list" && paths.empty()) ||
        ((action == "add" || action == "remove") && !paths.empty());
    if (!ok) {
        std::cerr << "Usage: objectica masters add <master file>...\n"
                     "       objectica masters list\n"
                     "       objectica masters remove <master file>...\n"
                     "  Options: --store <file>, --dialects <table>\n"
                     "  Registers the master frames Objectica may suggest "
                     "and apply.\n";
        return EXIT_FAILURE;
    }

    using namespace objectica;
    const std::string store_path = find_store(store_option);
    Calibration_store store = load_calibration_store(store_path);
    if (action == "add") {
        const Dialect_table table =
            load_dialect_table(find_dialect_table(dialects_option));
        for (const std::string &raw : paths) {
            // Stored absolute, so the record means the same from anywhere.
            const std::string path =
                std::filesystem::absolute(raw).lexically_normal().string();
            const Fits_frame frame = read_frame(path, false);
            const Master_record record = describe_master(path, frame.header,
                frame.image.width, frame.image.height, table);
            if (record.kind != Frame_type::MasterDark &&
                record.kind != Frame_type::MasterFlat &&
                record.kind != Frame_type::MasterBias) {
                std::cerr << "objectica masters: " << path << " is a "
                          << frame_type_name(record.kind)
                          << " frame, not a master; not registered\n";
                return EXIT_FAILURE;
            }
            store.add_master(record);
            std::printf("registered %s master %s\n",
                master_kind_name(record.kind), path.c_str());
        }
        save_calibration_store(store_path, store);
    } else if (action == "remove") {
        for (const std::string &raw : paths) {
            const std::string path =
                std::filesystem::absolute(raw).lexically_normal().string();
            if (!store.remove_master(path)) {
                std::cerr << "objectica masters: " << path
                          << " is not registered\n";
                return EXIT_FAILURE;
            }
            std::printf("removed %s\n", path.c_str());
        }
        save_calibration_store(store_path, store);
    } else {
        std::printf("%-5s %-11s %7s %5s %6s %6s %-10s %-10s %s\n", "kind",
            "size", "exp s", "gain", "offset", "temp C", "filter", "taken",
            "path");
        for (const Master_record &m : store.masters) {
            char size[32];
            std::snprintf(size, sizeof size, "%ldx%ld", m.width, m.height);
            std::printf("%-5s %-11s %7s %5s %6s %6s %-10s %-10s %s\n",
                master_kind_name(m.kind), size,
                optional_text(m.exposure_s).c_str(),
                optional_text(m.gain).c_str(),
                optional_text(m.offset).c_str(),
                optional_text(m.temp_c).c_str(),
                m.filter.value_or("-").c_str(),
                m.taken ? format_utc(*m.taken, 0).substr(0, 10).c_str() :
                "-", m.path.c_str());
        }
        std::printf("\n%zu masters in %s\n", store.masters.size(),
            store_path.c_str());
    }
    return EXIT_SUCCESS;
}

// Whether a rig default is one of the words match, none and unset, or an
// absolute path.
bool
valid_default(const std::string &v)
{
    return v == "match" || v == "none" || v == "unset" ||
        (!v.empty() && v[0] == '/');
}

// Shows or sets what a rig does when a sequence has no selection.
int
cmd_defaults(int argc, char **argv)
{
    std::string store_option, rig, dark, flat, bias, unselected;
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        const bool has_value = i + 1 < argc;
        if (arg == "--store" && has_value) {
            store_option = argv[++i];
        } else if (arg == "--dark" && has_value) {
            dark = argv[++i];
        } else if (arg == "--flat" && has_value) {
            flat = argv[++i];
        } else if (arg == "--bias" && has_value) {
            bias = argv[++i];
        } else if (arg == "--unselected" && has_value) {
            unselected = argv[++i];
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "objectica defaults: unknown option '" << arg
                      << "'\n";
            return EXIT_FAILURE;
        } else if (rig.empty()) {
            rig = arg;
        } else {
            std::cerr << "objectica defaults: takes one rig\n";
            return EXIT_FAILURE;
        }
    }
    const bool setting = !dark.empty() || !flat.empty() || !bias.empty() ||
        !unselected.empty();
    const bool values_ok = (dark.empty() || valid_default(dark)) &&
        (flat.empty() || valid_default(flat)) &&
        (bias.empty() || valid_default(bias)) &&
        (unselected.empty() || unselected == "hold" ||
        unselected == "uncalibrated");
    if ((setting && rig.empty()) || !values_ok) {
        std::cerr
            << "Usage: objectica defaults\n"
               "       objectica defaults <rig> [--dark <v>] [--flat <v>] "
               "[--bias <v>]\n"
               "                [--unselected hold|uncalibrated]\n"
               "  What a rig uses for a sequence you have not chosen "
               "calibration for.\n"
               "  <v> is: match   the best registered master that fits\n"
               "          none    no master of this kind\n"
               "          /path   that master\n"
               "          unset   no default\n"
               "  --unselected says what happens when no master applies: "
               "hold the\n"
               "  sequence for a person [the default], or process it "
               "uncalibrated.\n";
        return EXIT_FAILURE;
    }

    using namespace objectica;
    const std::string store_path = find_store(store_option);
    Calibration_store store = load_calibration_store(store_path);
    if (setting) {
        Rig_default &d = store.rig_defaults[rig];
        auto assign = [](std::string &field, const std::string &value) {
            if (!value.empty()) {
                field = value == "unset" ? "" : value;
            }
        };
        assign(d.dark, dark);
        assign(d.flat, flat);
        assign(d.bias, bias);
        if (!unselected.empty()) {
            d.process_uncalibrated = unselected == "uncalibrated";
        }
        save_calibration_store(store_path, store);
    }
    std::printf("%-22s %-14s %-14s %-14s %s\n", "rig", "dark", "flat",
        "bias", "when nothing applies");
    for (const auto &entry : store.rig_defaults) {
        if (!rig.empty() && entry.first != rig) {
            continue;
        }
        const Rig_default &d = entry.second;
        auto shown = [](const std::string &v) {
            return v.empty() ? std::string("unset") : v;
        };
        std::printf("%-22s %-14s %-14s %-14s %s\n", entry.first.c_str(),
            shown(d.dark).c_str(), shown(d.flat).c_str(),
            shown(d.bias).c_str(), d.process_uncalibrated ?
            "process uncalibrated" : "hold for a person");
    }
    if (store.rig_defaults.empty()) {
        std::printf("(no rig has defaults; every unselected sequence is "
            "held for a person)\n");
    }
    return EXIT_SUCCESS;
}

// Chooses the calibration frames for the sequences found among some frames.
int
cmd_select(int argc, char **argv)
{
    std::string store_option, dialects_option, observatory_option, note;
    std::string dark, flat, bias;
    std::vector<std::string> inputs;
    bool accept = false;
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        const bool has_value = i + 1 < argc;
        if (arg == "--store" && has_value) {
            store_option = argv[++i];
        } else if (arg == "--dialects" && has_value) {
            dialects_option = argv[++i];
        } else if (arg == "--observatory" && has_value) {
            observatory_option = argv[++i];
        } else if (arg == "--dark" && has_value) {
            dark = argv[++i];
        } else if (arg == "--flat" && has_value) {
            flat = argv[++i];
        } else if (arg == "--bias" && has_value) {
            bias = argv[++i];
        } else if (arg == "--note" && has_value) {
            note = argv[++i];
        } else if (arg == "--accept") {
            accept = true;
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "objectica select: unknown option '" << arg
                      << "'\n";
            return EXIT_FAILURE;
        } else {
            inputs.push_back(arg);
        }
    }
    const bool any = !dark.empty() || !flat.empty() || !bias.empty();
    if (inputs.empty() || (!any && !accept)) {
        std::cerr
            << "Usage: objectica select [--dark <m>|none] [--flat <m>|none] "
               "[--bias <m>|none]\n"
               "           [--accept] [--note <text>] <folder or light "
               "frame>...\n"
               "  Chooses the calibration frames for every sequence found "
               "among the frames\n"
               "  given, and stores the choice.\n"
               "  --accept   for each kind not given, take the best "
               "registered master\n"
               "             that fits, as 'objectica sequences --suggest' "
               "shows it\n"
               "  A kind neither given nor accepted is stored as none.\n"
               "  Options: --store <file>, --observatory <file>, "
               "--dialects <table>\n";
        return EXIT_FAILURE;
    }

    using namespace objectica;
    const Dialect_table table =
        load_dialect_table(find_dialect_table(dialects_option));
    const std::string obs_path = find_observatory(observatory_option);
    const Observatory obs =
        obs_path.empty() ? Observatory() : load_observatory(obs_path);
    const std::string store_path = find_store(store_option);
    Calibration_store store = load_calibration_store(store_path);

    int skipped = 0;
    std::vector<std::string> errors;
    const std::vector<Sequence> sequences =
        load_sequences(inputs, table, obs, skipped, errors);
    if (sequences.empty()) {
        std::cerr << "objectica select: no light frames found\n";
        return EXIT_FAILURE;
    }

    // A named master must be a file that exists; a typo stored as a choice
    // would only surface later, at calibration.
    struct Kind_choice {
        const char *name;
        Frame_type kind;
        const std::string *given;
    };
    const Kind_choice kinds[3] = {
        {"dark", Frame_type::MasterDark, &dark},
        {"flat", Frame_type::MasterFlat, &flat},
        {"bias", Frame_type::MasterBias, &bias}};
    std::string fixed[3];
    for (int k = 0; k < 3; ++k) {
        const std::string &given = *kinds[k].given;
        if (given.empty() || given == "none") {
            continue;
        }
        fixed[k] =
            std::filesystem::absolute(given).lexically_normal().string();
        if (!readable(fixed[k])) {
            std::cerr << "objectica select: cannot read " << fixed[k]
                      << "\n";
            return EXIT_FAILURE;
        }
    }

    for (const Sequence &seq : sequences) {
        Selection sel;
        sel.key = seq.key;
        sel.chosen_at = now_utc();
        sel.note = note;
        bool from_suggestion = false;
        std::string *targets[3] = {&sel.dark, &sel.flat, &sel.bias};
        std::printf("%s (%zu frames)\n", sequence_label(seq.key).c_str(),
            seq.frames.size());
        for (int k = 0; k < 3; ++k) {
            const std::string &given = *kinds[k].given;
            std::string how;
            if (!fixed[k].empty()) {
                *targets[k] = fixed[k];
                how = "as given";
            } else if (given == "none") {
                how = "none, as given";
            } else if (accept) {
                const std::vector<Suggestion> found =
                    suggest(kinds[k].kind, seq, store);
                if (!found.empty()) {
                    *targets[k] = found.front().master->path;
                    from_suggestion = true;
                    how = "accepted suggestion";
                    for (const std::string &r : found.front().reasons) {
                        how += "; " + r;
                    }
                } else {
                    how = "none: no registered master fits";
                }
            } else {
                how = "none";
            }
            std::printf("  %-5s %s\n        %s\n", kinds[k].name,
                targets[k]->empty() ? "-" : targets[k]->c_str(),
                how.c_str());
        }
        sel.chosen_by = from_suggestion ?
            (any ? "observer, with accepted suggestions" :
            "accepted suggestion") : "observer";
        store.set_selection(sel);
    }
    save_calibration_store(store_path, store);
    std::printf("\nstored for %zu sequence%s in %s\n", sequences.size(),
        sequences.size() == 1 ? "" : "s", store_path.c_str());
    return EXIT_SUCCESS;
}

// Builds a master dark, flat or bias from raw calibration frames.
int
cmd_master(int argc, char **argv)
{
    std::string dialects_option, output, type_option, subtract_path;
    std::vector<std::string> inputs;
    bool no_subtract = false;
    double sigma = 3.0;
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        const bool has_value = i + 1 < argc;
        if (arg == "--dialects" && has_value) {
            dialects_option = argv[++i];
        } else if ((arg == "-o" || arg == "--output") && has_value) {
            output = argv[++i];
        } else if (arg == "--type" && has_value) {
            type_option = argv[++i];
        } else if (arg == "--subtract" && has_value) {
            subtract_path = argv[++i];
        } else if (arg == "--no-subtract") {
            no_subtract = true;
        } else if (arg == "--sigma" && has_value) {
            sigma = std::atof(argv[++i]);
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "objectica master: unknown option '" << arg
                      << "'\n";
            return EXIT_FAILURE;
        } else {
            inputs.push_back(arg);
        }
    }
    if (inputs.empty() || output.empty() || !(sigma > 0.0)) {
        std::cerr
            << "Usage: objectica master -o <master.fits> [--type "
               "dark|flat|bias]\n"
               "           [--subtract <master> | --no-subtract] "
               "[--sigma <k>]\n"
               "           [--dialects <table>] <folder or file>...\n"
               "  Combines raw calibration frames of one kind and one set "
               "of camera\n"
               "  settings into a master frame.\n"
               "  --type         the kind expected; without it the frames "
               "must simply agree\n"
               "  --subtract     for flats: a master dark of the flats' "
               "exposure, or a\n"
               "                 master bias, taken off each flat first\n"
               "  --no-subtract  for flats: combine them as they are\n"
               "  --sigma        how far from the middle a value may be "
               "before it is\n"
               "                 left out, in robust standard deviations "
               "[3]\n";
        return EXIT_FAILURE;
    }

    using namespace objectica;
    const Dialect_table table =
        load_dialect_table(find_dialect_table(dialects_option));
    const std::vector<std::string> files = gather_fits(inputs);
    if (files.empty()) {
        std::cerr << "objectica master: no FITS files found\n";
        return EXIT_FAILURE;
    }

    // Open every frame; each stays open so its rows can be read in strips.
    const bool parallel_io = fits_reading_is_thread_safe();
    std::vector<std::unique_ptr<Fits_rows>> open(files.size());
    parallel_ranges(static_cast<long>(files.size()), parallel_io ? 0 : 1,
        [&](long begin, long end) {
            for (long i = begin; i < end; ++i) {
                const std::size_t n = static_cast<std::size_t>(i);
                open[n] = std::make_unique<Fits_rows>(files[n]);
            }
        });
    std::vector<Frame_meta> metas;
    std::vector<std::pair<long, long>> sizes;
    std::vector<Row_source *> sources;
    for (const auto &f : open) {
        metas.push_back(resolve_frame_meta(f->header(), table));
        sizes.emplace_back(f->width(), f->height());
        sources.push_back(f.get());
    }

    Frame_type type = metas.front().frame_type;
    if (!type_option.empty()) {
        if (type_option == "dark") {
            type = Frame_type::Dark;
        } else if (type_option == "flat") {
            type = Frame_type::Flat;
        } else if (type_option == "bias") {
            type = Frame_type::Bias;
        } else {
            std::cerr << "objectica master: --type must be dark, flat or "
                         "bias\n";
            return EXIT_FAILURE;
        }
    }
    if (type != Frame_type::Dark && type != Frame_type::Flat &&
        type != Frame_type::Bias) {
        std::cerr << "objectica master: " << files.front() << " is a "
                  << frame_type_name(type)
                  << " frame; masters are built from dark, flat or bias "
                     "frames\n";
        return EXIT_FAILURE;
    }
    const Input_check check = check_master_inputs(metas, sizes, type);
    std::printf("%-18s%zu %s frames, %ld x %ld\n", "combining",
        files.size(), frame_type_name(type), sizes.front().first,
        sizes.front().second);
    for (const std::string &w : check.warnings) {
        std::printf("%-18s%s\n", "warning", w.c_str());
    }
    if (!check.errors.empty()) {
        for (const std::string &e : check.errors) {
            std::fprintf(stderr, "objectica master: %s\n", e.c_str());
        }
        return EXIT_FAILURE;
    }

    Master_options options;
    options.reject_sigma = sigma;
    Fits_frame subtract;
    if (type == Frame_type::Flat) {
        // A flat still carrying its bias level under-corrects vignetting,
        // so what to take off is asked for, not assumed.
        if (subtract_path.empty() && !no_subtract) {
            std::cerr << "objectica master: for flats give --subtract "
                         "<master dark of the flats' exposure, or master "
                         "bias>,\n  or --no-subtract to combine them as "
                         "they are\n";
            return EXIT_FAILURE;
        }
        if (!subtract_path.empty()) {
            subtract = read_frame(subtract_path, true);
            options.subtract = &subtract.image;
            options.subtract_adu_scale = subtract.adu_scale;
        }
        options.normalize = true;
        if (metas.front().bayer_pattern) {
            const auto layout = make_cfa_layout(*metas.front().bayer_pattern,
                metas.front().bayer_x_offset, metas.front().bayer_y_offset,
                metas.front().bottom_up, sizes.front().second);
            if (layout) {
                options.flat_group = cfa_groups(layout->cell);
            }
        }
    } else if (!subtract_path.empty() || no_subtract) {
        std::cerr << "objectica master: --subtract and --no-subtract apply "
                     "to flats only\n";
        return EXIT_FAILURE;
    }

    const Master_result result = build_master(sources, options, parallel_io);

    const char *label = type == Frame_type::Dark ? "Master Dark" :
        type == Frame_type::Flat ? "Master Flat" : "Master Bias";
    std::vector<Card> extra;
    Card kind;
    kind.key = "IMAGETYP";
    kind.value = label;
    kind.is_string = true;
    kind.comment = "built by objectica " OBJECTICA_VERSION;
    extra.push_back(kind);
    Card ncombine;
    ncombine.key = "NCOMBINE";
    ncombine.value = std::to_string(result.frames);
    ncombine.comment = "frames combined";
    extra.push_back(ncombine);
    if (check.has_temp) {
        Card temp;
        temp.key = "CCD-TEMP";
        temp.value = number_text(check.mean_temp_c, 2);
        temp.comment = "mean sensor temperature of the frames, C";
        extra.push_back(temp);
    }
    const double values = static_cast<double>(result.frames) *
        static_cast<double>(sizes.front().first) *
        static_cast<double>(sizes.front().second);
    char line[200];
    std::vector<std::string> history;
    std::snprintf(line, sizeof line, "objectica master %s: %d %s frames, "
        "values beyond %.2f robust sigma left out", OBJECTICA_VERSION,
        result.frames, frame_type_name(type), sigma);
    history.push_back(line);
    std::snprintf(line, sizeof line, "left out %ld of %.0f values (%.4f%%)",
        result.rejected_values, values,
        100.0 * static_cast<double>(result.rejected_values) / values);
    history.push_back(line);
    if (type == Frame_type::Flat) {
        history.push_back("subtracted first: " + or_none(subtract_path));
        history.push_back("each flat scaled to a mean of 1 per color");
    }
    history.push_back("first frame: " +
        std::filesystem::path(files.front()).filename().string());
    history.push_back("last frame: " +
        std::filesystem::path(files.back()).filename().string());
    write_fits_float(output, result.image, open.front()->header(), extra,
        history);

    std::printf("%-18s%s\n", "written", output.c_str());
    std::printf("%-18s%ld of %.0f (%.4f%%)\n", "values left out",
        result.rejected_values, values,
        100.0 * static_cast<double>(result.rejected_values) / values);
    return EXIT_SUCCESS;
}

// Lists the sequences found among the light frames under the given folders
// and files: which frames belong together, and so what calibration frames
// will have to be chosen for.
int
cmd_sequences(int argc, char **argv)
{
    std::string dialects_option, observatory_option, store_option;
    std::vector<std::string> inputs;
    bool show_warnings = false;
    bool show_suggestions = false;
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--dialects" && i + 1 < argc) {
            dialects_option = argv[++i];
        } else if (arg == "--observatory" && i + 1 < argc) {
            observatory_option = argv[++i];
        } else if (arg == "--store" && i + 1 < argc) {
            store_option = argv[++i];
        } else if (arg == "--suggest") {
            show_suggestions = true;
        } else if (arg == "--warnings") {
            show_warnings = true;
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "objectica sequences: unknown option '" << arg
                      << "'\n";
            return EXIT_FAILURE;
        } else {
            inputs.push_back(arg);
        }
    }
    if (inputs.empty()) {
        std::cerr << "Usage: objectica sequences [--suggest] [--warnings]\n"
                     "           [--store <file>] [--observatory <file>] "
                     "[--dialects <table>]\n"
                     "           <folder or file>...\n"
                     "  --suggest   show the registered masters that fit "
                     "each sequence, and why\n";
        return EXIT_FAILURE;
    }

    using namespace objectica;
    const Dialect_table table =
        load_dialect_table(find_dialect_table(dialects_option));
    const std::string obs_path = find_observatory(observatory_option);
    const Observatory obs =
        obs_path.empty() ? Observatory() : load_observatory(obs_path);

    const std::string store_path = find_store(store_option);
    const Calibration_store store = load_calibration_store(store_path);
    int skipped = 0;
    std::vector<std::string> errors;
    const std::vector<Sequence> sequences =
        load_sequences(inputs, table, obs, skipped, errors);

    std::printf("%-20s %-10s %-16s %-10s %7s %5s %6s  %-19s %6s %7s  %-12s "
        "%s\n", "rig", "night", "field", "filter", "exp s", "gain",
        "frames", "first mid-exposure", "hours", "suspect", "rig from",
        "calibration");
    long total_frames = 0;
    int total_suspect = 0;
    int held = 0;
    for (const Sequence &seq : sequences) {
        double seconds = 0.0;
        for (const Sequence_frame &f : seq.frames) {
            seconds += f.meta.exposure_s.value_or(0.0);
        }
        const Sequence_frame &first = seq.frames.front();
        const std::string start = first.timing.mid_exposure ?
            format_utc(*first.timing.mid_exposure, 0) : "-";
        const std::string gain = seq.key.gain < 0.0 ? "-" :
            trimmed_number(seq.key.gain);
        const Resolved_calibration cal = resolve_calibration(seq, store);
        if (cal.status == Resolved_calibration::Status::Held) {
            ++held;
        }
        std::printf("%-20s %-10s %-16s %-10s %7s %5s %6zu  %-19s %6.2f %7d"
            "  %-12s %s\n", seq.key.rig.c_str(), seq.key.night.c_str(),
            seq.key.field.c_str(), seq.key.filter.c_str(),
            trimmed_number(seq.key.exposure_s).c_str(), gain.c_str(),
            seq.frames.size(), start.c_str(), seconds / 3600.0,
            seq.timing_suspect + seq.without_time,
            rig_source_name(first.rig.source),
            calibration_status_name(cal.status));
        if (show_suggestions) {
            const Frame_type kinds[3] = {Frame_type::MasterDark,
                Frame_type::MasterFlat, Frame_type::MasterBias};
            for (Frame_type kind : kinds) {
                const std::vector<Suggestion> found =
                    suggest(kind, seq, store);
                if (found.empty()) {
                    std::printf("    %-5s no registered master fits\n",
                        master_kind_name(kind));
                    continue;
                }
                std::printf("    %-5s %s", master_kind_name(kind),
                    found.front().master->path.c_str());
                if (found.size() > 1) {
                    std::printf("  (best of %zu)", found.size());
                }
                std::printf("\n");
                for (const std::string &r : found.front().reasons) {
                    std::printf("          %s\n", r.c_str());
                }
            }
        }
        if (show_warnings) {
            std::size_t shown = 0;
            for (const auto &w : seq.warnings) {
                if (shown++ == 5) {
                    std::printf("    ... and %zu more kinds of warning\n",
                        seq.warnings.size() - 5);
                    break;
                }
                std::printf("    %d frame%s: %s\n", w.second,
                    w.second == 1 ? "" : "s", w.first.c_str());
            }
        }
        total_frames += static_cast<long>(seq.frames.size());
        total_suspect += seq.timing_suspect + seq.without_time;
    }
    std::printf("\n%zu sequences, %ld light frames, %d with suspect or "
        "missing timing; %d frames of other kinds left out; %zu files "
        "unreadable\n", sequences.size(), total_frames, total_suspect,
        skipped, errors.size());
    std::printf("%d sequence%s held for a person: no calibration chosen and "
        "no rig default gives one\n", held, held == 1 ? "" : "s");
    for (std::size_t i = 0; i < errors.size() && i < 5; ++i) {
        std::fprintf(stderr, "unreadable: %s\n", errors[i].c_str());
    }
    if (obs_path.empty()) {
        std::printf("no observatory file: rigs, sites and time rules are "
            "not applied\n");
    }
    return EXIT_SUCCESS;
}

// Calibrates one light frame. The masters are, in order: those named on the
// command line; otherwise those stored for the frame's sequence (the
// observer's selection, or the rig's defaults). A sequence with neither is
// held, and the command stops. --from-wbpp is an aid for testing and for
// importing past choices: it takes the masters PixInsight's WBPP script used
// for the same frame.
int
cmd_calibrate(int argc, char **argv)
{
    std::string dialects_option, observatory_option, output, light_path;
    std::string dark_option, flat_option, bias_option, store_option;
    std::string mask_output;
    bool repair = true;
    double hot_adu = 100.0;
    double raw_saturation = 0.0;    // 0: from the light frame's pixel type
    std::vector<std::string> wbpp_dirs;
    bool plan_only = false;
    bool from_wbpp = false;
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        const bool has_value = i + 1 < argc;
        if (arg == "--dialects" && has_value) {
            dialects_option = argv[++i];
        } else if (arg == "--observatory" && has_value) {
            observatory_option = argv[++i];
        } else if (arg == "--wbpp" && has_value) {
            wbpp_dirs.push_back(argv[++i]);
        } else if (arg == "--store" && has_value) {
            store_option = argv[++i];
        } else if (arg == "--dark" && has_value) {
            dark_option = argv[++i];
        } else if (arg == "--flat" && has_value) {
            flat_option = argv[++i];
        } else if (arg == "--bias" && has_value) {
            bias_option = argv[++i];
        } else if ((arg == "-o" || arg == "--output") && has_value) {
            output = argv[++i];
        } else if (arg == "--plan") {
            plan_only = true;
        } else if (arg == "--no-repair") {
            repair = false;
        } else if (arg == "--hot-adu" && has_value) {
            hot_adu = std::atof(argv[++i]);
        } else if (arg == "--saturation" && has_value) {
            raw_saturation = std::atof(argv[++i]);
        } else if (arg == "--mask" && has_value) {
            mask_output = argv[++i];
        } else if (arg == "--from-wbpp") {
            from_wbpp = true;
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "objectica calibrate: unknown option '" << arg
                      << "'\n";
            return EXIT_FAILURE;
        } else if (light_path.empty()) {
            light_path = arg;
        } else {
            std::cerr << "objectica calibrate: takes one light frame\n";
            return EXIT_FAILURE;
        }
    }
    if (light_path.empty() || (!plan_only && output.empty()) ||
        !(hot_adu > 0.0)) {
        std::cerr
            << "Usage: objectica calibrate [--plan | -o <out.fits>]\n"
               "           [--dark <f>] [--flat <f>] [--bias <f>]\n"
               "           [--from-wbpp [--wbpp <dir>]...]\n"
               "           [--observatory <file>] [--dialects <table>] "
               "<light>\n"
               "  With no masters named, the ones stored for the frame's "
               "sequence are used\n"
               "  (see 'objectica select' and 'objectica defaults'). If "
               "none are stored the\n"
               "  sequence is held and nothing is written.\n"
               "  --dark, --flat, --bias   the master frames to apply, "
               "overriding what\n"
               "                           is stored\n"
               "  --from-wbpp   instead, take the masters PixInsight's WBPP "
               "script used\n"
               "                for this frame, read from its logs\n"
               "  --wbpp        a folder of WBPP work to read logs from; "
               "adds to the\n"
               "                folders named in the observatory file\n"
               "  --plan        show which masters would be used; write "
               "nothing\n"
               "  --saturation <n>  the camera's highest raw value, if not "
               "65535; the level\n"
               "                it becomes after calibration is recorded "
               "as SATURATE\n"
               "  Bad pixels (hot in the master dark, or of abnormal "
               "response in the\n"
               "  master flat) are replaced from good neighbors of their "
               "own color.\n"
               "  --hot-adu <n> how far above its surroundings a master "
               "dark pixel must\n"
               "                be, in camera units, to count as hot "
               "[100]\n"
               "  --mask <f>    also write the map of bad pixels, as an "
               "8-bit FITS file\n"
               "  --no-repair   find no bad pixels and repair none\n";
        return EXIT_FAILURE;
    }

    using namespace objectica;
    const bool named =
        !dark_option.empty() || !flat_option.empty() || !bias_option.empty();
    if (named && from_wbpp) {
        std::cerr << "objectica calibrate: give masters or --from-wbpp, "
                     "not both\n";
        return EXIT_FAILURE;
    }
    std::string dark_path = dark_option;
    std::string flat_path = flat_option;
    std::string bias_path = bias_option;
    std::string reason = "named on the command line";
    if (!named && !from_wbpp) {
        // What is stored for this frame's sequence. The header is read
        // twice in this path; it is small.
        const Dialect_table lookup_table =
            load_dialect_table(find_dialect_table(dialects_option));
        const std::string lookup_obs = find_observatory(observatory_option);
        const Observatory obs = lookup_obs.empty() ? Observatory() :
            load_observatory(lookup_obs);
        const std::string store_path = find_store(store_option);
        const Calibration_store store = load_calibration_store(store_path);
        int skipped = 0;
        std::vector<std::string> errors;
        const std::vector<Sequence> found = load_sequences({light_path},
            lookup_table, obs, skipped, errors);
        if (!errors.empty()) {
            throw std::runtime_error(errors.front());
        }
        if (found.empty()) {
            std::cerr << "objectica calibrate: " << light_path
                      << " is not a light frame\n";
            return EXIT_FAILURE;
        }
        const Sequence &seq = found.front();
        const Resolved_calibration cal = resolve_calibration(seq, store);
        std::printf("%-18s%s\n", "sequence",
            sequence_label(seq.key).c_str());
        std::printf("%-18s%s\n", "calibration",
            calibration_status_name(cal.status));
        for (const std::string &n : cal.notes) {
            std::printf("%-18s%s\n", "", n.c_str());
        }
        if (cal.status == Resolved_calibration::Status::Held) {
            // Writing an uncalibrated frame under a calibrated name would
            // be worse than stopping.
            std::cerr << "objectica calibrate: this sequence is held: no "
                         "calibration has been chosen for it.\n  Choose "
                         "with 'objectica select', set the rig's defaults "
                         "with\n  'objectica defaults', or name masters "
                         "here with --dark and --flat\n";
            return EXIT_FAILURE;
        }
        if (cal.status == Resolved_calibration::Status::Uncalibrated) {
            std::cerr << "objectica calibrate: the rig is set to process "
                         "this sequence uncalibrated;\n  there is nothing "
                         "to apply and nothing was written\n";
            return EXIT_FAILURE;
        }
        dark_path = cal.dark;
        flat_path = cal.flat;
        bias_path = cal.bias;
        reason = std::string("stored for the sequence (") + cal.chosen_by +
            ")";
    }
    if (from_wbpp) {
        const std::string obs_path = find_observatory(observatory_option);
        if (!obs_path.empty()) {
            for (const std::string &dir :
                load_observatory(obs_path).wbpp_log_dirs) {
                wbpp_dirs.push_back(dir);
            }
        }
        if (wbpp_dirs.empty()) {
            std::cerr << "objectica calibrate: --from-wbpp needs a folder: "
                         "give --wbpp <dir>,\n  or list wbpp_log_dirs in "
                         "the observatory file\n";
            return EXIT_FAILURE;
        }
        Wbpp_index index;
        std::vector<std::string> unreadable;
        int logs = 0;
        for (const std::string &dir : wbpp_dirs) {
            logs += index.add_directory(dir, unreadable);
        }
        for (const std::string &p : unreadable) {
            std::fprintf(stderr, "warning: cannot read log %s\n", p.c_str());
        }
        std::printf("%-18s%d, naming %zu light frames\n", "wbpp logs read",
            logs, index.light_count());
        const auto choice = index.find(light_path);
        if (!choice) {
            // No silent fallback to an uncalibrated frame.
            std::cerr << "objectica calibrate: no WBPP log names "
                      << light_path << ";\n  choose masters with --dark "
                         "and --flat\n";
            return EXIT_FAILURE;
        }
        dark_path = choice->master_dark;
        flat_path = choice->master_flat;
        bias_path = choice->master_bias;
        reason = "WBPP run of " + choice->run_time;
        std::printf("%-18s%s\n", "from log", choice->log_path.c_str());
        std::printf("%-18s%d%s\n", "runs naming it", choice->runs,
            choice->earlier_runs_differ ?
            "; an earlier run used different masters, the latest is used" :
            "");
    }
    std::printf("%-18s%s\n", "chosen by", reason.c_str());
    std::printf("%-18s%s\n", "master dark", or_none(dark_path).c_str());
    std::printf("%-18s%s\n", "master flat", or_none(flat_path).c_str());
    std::printf("%-18s%s\n", "master bias", or_none(bias_path).c_str());
    if (plan_only) {
        return EXIT_SUCCESS;
    }

    const Dialect_table table =
        load_dialect_table(find_dialect_table(dialects_option));
    const Fits_frame light = read_frame(light_path, true);
    const Frame_meta meta = resolve_frame_meta(light.header, table);
    if (meta.frame_type != Frame_type::Light) {
        std::fprintf(stderr, "warning: %s is a %s frame, not a light\n",
            light_path.c_str(), frame_type_name(meta.frame_type));
    }
    if (light.adu_scale != 1.0) {
        throw std::runtime_error(light_path +
            ": the light is not in camera units");
    }

    Fits_frame dark_frame, flat_frame, bias_frame;
    Master dark, flat, bias;
    if (!dark_path.empty()) {
        dark_frame = read_frame(dark_path, true);
        dark.image = &dark_frame.image;
        dark.adu_scale = dark_frame.adu_scale;
        // A dark of another exposure length subtracts the wrong dark
        // current. Stop: there is no dark scaling here.
        const auto dark_exp = dark_frame.header.number("EXPTIME");
        if (dark_exp && meta.exposure_s &&
            std::fabs(*dark_exp - *meta.exposure_s) > 0.5) {
            char msg[160];
            std::snprintf(msg, sizeof msg, "the master dark is %.2f s but "
                "the light is %.2f s", *dark_exp, *meta.exposure_s);
            throw std::runtime_error(msg);
        }
    } else if (!bias_path.empty()) {
        bias_frame = read_frame(bias_path, true);
        bias.image = &bias_frame.image;
        bias.adu_scale = bias_frame.adu_scale;
    }
    if (!flat_path.empty()) {
        flat_frame = read_frame(flat_path, true);
        flat.image = &flat_frame.image;
        flat.adu_scale = flat_frame.adu_scale;
    }

    Calibration_options options;
    bool by_color = false;
    if (meta.bayer_pattern) {
        const auto layout = make_cfa_layout(*meta.bayer_pattern,
            meta.bayer_x_offset, meta.bayer_y_offset, meta.bottom_up,
            light.image.height);
        if (!layout) {
            throw std::runtime_error(light_path + ": color mosaic pattern '" +
                *meta.bayer_pattern + "' is not usable");
        }
        options.flat_group = cfa_groups(layout->cell);
        by_color = true;
    }
    Calibration_result result =
        calibrate(light.image, bias, dark, flat, options);

    // Where saturation lies after calibration. A saturated pixel holds the
    // camera's highest value before the dark is subtracted and the flat
    // divided out, so afterwards the level differs from pixel to pixel. The
    // same arithmetic is applied to a frame filled with that highest value,
    // and the level recorded is the one 99% of its pixels reach: a pixel at
    // or above it may have been saturated.
    if (!(raw_saturation > 0.0)) {
        const auto bitpix = light.header.number("BITPIX");
        if (bitpix && *bitpix == 16.0) {
            raw_saturation = 65535.0;
        }
    }
    std::optional<double> saturation;
    if (raw_saturation > 0.0) {
        Image full;
        full.width = light.image.width;
        full.height = light.image.height;
        full.pixels.assign(light.image.pixels.size(),
            static_cast<float>(raw_saturation));
        const Calibration_result top =
            calibrate(full, bias, dark, flat, options);
        std::vector<float> sample;
        for (std::size_t i = 0; i < top.image.pixels.size(); i += 61) {
            sample.push_back(top.image.pixels[i]);
        }
        const std::size_t k = sample.size() / 100;
        std::nth_element(sample.begin(),
            sample.begin() + static_cast<long>(k), sample.end());
        saturation = sample[k];
    }

    // Bad pixels, from the same masters that were just applied. The map
    // belongs to them: it needs no separate choosing.
    Bad_pixel_map bad;
    Repair_result repaired;
    const bool can_repair =
        repair && (dark.image != nullptr || flat.image != nullptr);
    if (can_repair) {
        Bad_pixel_options bad_options;
        bad_options.hot_adu = hot_adu;
        bad_options.cfa = by_color;
        bad = find_bad_pixels(dark.image, dark.adu_scale, flat.image,
            bad_options);
        repaired = repair_bad_pixels(result.image, bad, bad_options);
    }

    std::vector<Card> extra;
    Card type;
    type.key = "OBJCALIB";
    type.value = "T";
    type.comment = "calibrated by objectica " OBJECTICA_VERSION;
    extra.push_back(type);
    std::vector<std::string> history;
    history.push_back("objectica calibrate " OBJECTICA_VERSION ": " + reason);
    history.push_back("master dark: " + or_none(dark_path));
    history.push_back("master flat: " + or_none(flat_path));
    history.push_back("master bias: " + or_none(dark_path.empty() ?
        bias_path : std::string()));
    history.push_back(by_color ?
        "flat normalized per color of the mosaic" :
        "flat normalized as a whole");
    if (can_repair) {
        char line[200];
        std::snprintf(line, sizeof line, "bad pixels: %ld hot (over %.0f "
            "ADU in the dark), %ld low and %ld high response", bad.hot,
            hot_adu, bad.low_response, bad.high_response);
        history.push_back(line);
        std::snprintf(line, sizeof line, "%ld repaired from good neighbors "
            "of their own color, %ld left as they were", repaired.repaired,
            repaired.unrepaired);
        history.push_back(line);
        Card count;
        count.key = "NBADPIX";
        count.value = std::to_string(repaired.repaired);
        count.comment = "bad pixels repaired";
        extra.push_back(count);
    } else {
        history.push_back("bad pixels: not looked for");
    }
    if (saturation) {
        Card level;
        level.key = "SATURATE";
        level.value = number_text(*saturation, 1);
        level.comment = "at or above this a pixel may be saturated";
        extra.push_back(level);
        history.push_back("saturation: raw level " +
            number_text(raw_saturation, 0) + ", after calibration the "
            "level 99% of pixels reach");
    }
    write_fits_float(output, result.image, light.header, extra, history);
    if (!mask_output.empty()) {
        if (!can_repair) {
            throw std::runtime_error(
                "--mask needs bad pixels to have been looked for");
        }
        Card source;
        source.key = "HOTADU";
        source.value = number_text(hot_adu, 1);
        source.comment = "hot pixel limit, camera units";
        write_fits_bytes(mask_output, bad.width, bad.height, bad.flags,
            {source}, {"objectica bad pixel map " OBJECTICA_VERSION,
            "1 hot, 2 low response, 4 high response, 8 not repaired",
            "from master dark: " + or_none(dark_path),
            "from master flat: " + or_none(flat_path)});
    }

    const double pixels =
        static_cast<double>(light.image.width) * light.image.height;
    std::printf("%-18s%s\n", "written", output.c_str());
    if (flat.image != nullptr) {
        std::printf("%-18s%.5f %.5f %.5f %.5f (%s)\n", "flat means",
            result.flat_means[0], result.flat_means[1], result.flat_means[2],
            result.flat_means[3], by_color ? "per color" : "whole frame");
    }
    std::printf("%-18s%ld (%.4f%%)\n", "below zero", result.negative_pixels,
        100.0 * static_cast<double>(result.negative_pixels) / pixels);
    std::printf("%-18s%ld\n", "flat too low", result.flat_floor_pixels);
    if (saturation) {
        std::printf("%-18s%.1f (raw %.0f)\n", "saturation", *saturation,
            raw_saturation);
    } else {
        std::printf("%-18s%s\n", "saturation", "not recorded: the light "
            "frame is not 16-bit; name the level with --saturation");
    }
    if (can_repair) {
        std::printf("%-18s%ld hot, %ld low response, %ld high response "
            "(%.4f%% of the frame)\n", "bad pixels", bad.hot,
            bad.low_response, bad.high_response,
            100.0 * static_cast<double>(bad.total()) / pixels);
        std::printf("%-18s%ld repaired, %ld left as they were\n", "",
            repaired.repaired, repaired.unrepaired);
        if (!mask_output.empty()) {
            std::printf("%-18s%s\n", "bad pixel map", mask_output.c_str());
        }
    } else {
        std::printf("%-18s%s\n", "bad pixels", "not looked for");
    }
    return EXIT_SUCCESS;
}

// One row per subcommand. Pipeline stages are added here as they are built.
// The level at or above which a pixel of this frame may be saturated: the
// SATURATE card when calibration recorded one, else the highest value of a
// 16-bit frame. Nothing when neither is known, and then no pixel is flagged.
std::optional<double>
saturation_of(const objectica::Fits_frame &frame)
{
    if (const auto card = frame.header.number("SATURATE")) {
        return card;
    }
    const auto bitpix = frame.header.number("BITPIX");
    if (bitpix && *bitpix == 16.0) {
        return 65535.0;
    }
    return std::nullopt;
}

// What `background` and `extract` both need of a frame: the detection
// image and the sky and noise under it.
struct Prepared_frame {
    objectica::Fits_frame frame;
    bool mosaic = false;
    std::optional<objectica::Cfa_layout> layout;
    std::vector<std::uint8_t> bad;    // empty when no map was given
    std::optional<double> electrons_per_adu;
    std::optional<double> saturation;
    objectica::Detection_image detection;
    objectica::Background background;
};

// Reads a frame and makes its detection image, sky and noise. The bad
// pixel map is optional (an empty path); a `saturation_option` above 0
// replaces the level the frame states. Throws std::runtime_error for a
// color mosaic pattern that cannot be used or a map of another size.
Prepared_frame
prepare_frame(const std::string &path, const std::string &dialects_option,
    const std::string &mask_path, double saturation_option,
    const objectica::Background_options &options)
{
    using namespace objectica;
    const Dialect_table table =
        load_dialect_table(find_dialect_table(dialects_option));
    Prepared_frame out;
    out.frame = read_frame(path, true);
    const Frame_meta meta = resolve_frame_meta(out.frame.header, table);

    std::optional<Cfa_layout> layout;
    if (meta.bayer_pattern) {
        layout = make_cfa_layout(*meta.bayer_pattern, meta.bayer_x_offset,
            meta.bayer_y_offset, meta.bottom_up, out.frame.image.height);
        if (!layout) {
            throw std::runtime_error(path + ": color mosaic pattern '" +
                *meta.bayer_pattern + "' is not usable");
        }
    }
    out.mosaic = layout.has_value();
    out.layout = layout;
    out.electrons_per_adu = meta.electrons_per_adu;

    std::vector<std::uint8_t> &bad = out.bad;
    if (!mask_path.empty()) {
        const Fits_frame mask = read_frame(mask_path, true);
        if (mask.image.width != out.frame.image.width ||
            mask.image.height != out.frame.image.height) {
            throw std::runtime_error(mask_path + ": the bad pixel map is "
                "not the size of the frame");
        }
        bad.resize(mask.image.pixels.size());
        for (std::size_t i = 0; i < bad.size(); ++i) {
            bad[i] = mask.image.pixels[i] != 0.0f ? 1 : 0;
        }
    }

    out.saturation = saturation_option > 0.0 ?
        std::optional<double>(saturation_option) :
        saturation_of(out.frame);
    const float level = out.saturation ?
        static_cast<float>(*out.saturation) :
        std::numeric_limits<float>::infinity();
    out.detection = make_detection_image(out.frame.image,
        layout ? &*layout : nullptr, bad.empty() ? nullptr : &bad, level);
    out.background = estimate_background(out.detection.image,
        &out.detection.flags, options);
    return out;
}

// Prints what prepare_frame found: sizes, the pixels used, the mesh (cells
// of `cell` pixels), sky, noise and how many pixels are saturated.
void
print_prepared(const std::string &path, const Prepared_frame &p, int cell)
{
    const objectica::Background &bg = p.background;
    const objectica::Detection_image &det = p.detection;
    const auto range = std::minmax_element(bg.sky.begin(), bg.sky.end());
    const auto noise_range =
        std::minmax_element(bg.noise.begin(), bg.noise.end());
    std::printf("%-22s%s\n", "file", path.c_str());
    std::printf("%-22s%ld x %ld\n", "frame", p.frame.image.width,
        p.frame.image.height);
    std::printf("%-22s%s\n", "pixels used",
        p.mosaic ? "the 2 green pixels of each 2 x 2 cell, averaged"
                 : "all (no color mosaic)");
    std::printf("%-22s%ld x %ld\n", "detection image", det.image.width,
        det.image.height);
    std::printf("%-22s%ld x %ld cells of %d\n", "mesh", bg.nx, bg.ny, cell);
    std::printf("%-22s%.1f (cells from %.1f to %.1f)\n", "sky, median",
        bg.median_sky, *range.first, *range.second);
    std::printf("%-22s%.2f (cells from %.2f to %.2f)\n", "noise, median",
        bg.median_noise, *noise_range.first, *noise_range.second);
    std::printf("%-22s%.2f\n", "noise, 1 frame pixel", bg.median_noise *
        std::sqrt(static_cast<double>(det.averaged)));
    if (p.saturation) {
        std::printf("%-22s%ld of %ld detection pixels, at or above %.0f\n",
            "saturated", det.saturated,
            det.image.width * det.image.height, *p.saturation);
    } else {
        std::printf("%-22s%s\n", "saturated", "unknown: the frame does "
            "not state a level; name one with --saturation");
    }
    std::printf("%-22s%ld\n", "cells filled in", bg.cells_filled);
}

// The sky level and noise of one frame, as source finding will see them.
// A check on the first step of extraction, and a way to look at a frame's
// sky before trusting anything measured on it.
int
cmd_background(int argc, char **argv)
{
    std::string dialects_option;
    std::string path;
    std::string sky_path;
    objectica::Background_options options;
    double saturation = 0.0;
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--dialects" && i + 1 < argc) {
            dialects_option = argv[++i];
        } else if (arg == "--cell" && i + 1 < argc) {
            options.cell = std::atoi(argv[++i]);
        } else if (arg == "--saturation" && i + 1 < argc) {
            saturation = std::atof(argv[++i]);
        } else if (arg == "--sky" && i + 1 < argc) {
            sky_path = argv[++i];
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "objectica background: unknown option '" << arg
                      << "'\n";
            return EXIT_FAILURE;
        } else if (path.empty()) {
            path = arg;
        } else {
            std::cerr << "objectica background: takes one file\n";
            return EXIT_FAILURE;
        }
    }
    if (path.empty()) {
        std::cerr << "Usage: objectica background [--cell <pixels>] "
                     "[--saturation <level>]\n"
                     "           [--sky <out.fits>] [--dialects <table>] "
                     "<file>\n";
        return EXIT_FAILURE;
    }

    using namespace objectica;
    const Prepared_frame p =
        prepare_frame(path, dialects_option, "", saturation, options);
    print_prepared(path, p, options.cell);
    if (!sky_path.empty()) {
        write_fits_float(sky_path, render_sky(p.background), p.frame.header,
            {}, {"Objectica: sky level of the detection image of " + path});
        std::printf("%-22s%s\n", "sky image", sky_path.c_str());
    }
    return EXIT_SUCCESS;
}

// The median of the values, or 0 when there are none.
double
median_value(std::vector<double> v)
{
    if (v.empty()) {
        return 0.0;
    }
    const std::size_t mid = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + static_cast<long>(mid), v.end());
    return v[mid];
}

// Finds and measures the sources of one frame: sky and noise, source
// finding, the frame's star profile, then a fit of every source with that
// profile. Writes the list as a FITS table when asked.
// A frame taken from pixels to measured sources: what 'extract' does, and
// what 'solve' does first when it is given a frame and not a table.
struct Extraction {
    Prepared_frame p;
    objectica::Find_options options;    // as last used to find sources
    double assumed_fwhm = 0.0;          // the star width first assumed
    objectica::Psf_field psf;
    objectica::Measure_result measured;
    double gain = 0.0;                  // electrons per unit, 0 if unknown
};

// Runs the extraction of 1 frame. `profile` is "moffat", and anything
// else means Gaussian; a `gain_option` above 0, in electrons per camera
// unit, replaces the frame's. When the stars prove more than 20% off the
// width assumed, the sources are found once more with the measured width.
// With `measure_all` false it stops after the star shape.
Extraction
run_extraction(const std::string &path, const std::string &dialects_option,
    const std::string &mask_path, double saturation, double gain_option,
    const std::string &profile,
    const objectica::Background_options &bg_options,
    objectica::Find_options options, objectica::Psf_options psf_options,
    const objectica::Measure_options &measure_options,
    bool measure_all = true)
{
    using namespace objectica;
    Extraction e;
    e.p = prepare_frame(path, dialects_option, mask_path, saturation,
        bg_options);
    const Prepared_frame &p = e.p;
    Find_result found = find_sources(p.detection, p.background, options);
    e.gain = gain_option > 0.0 ? gain_option :
        p.electrons_per_adu.value_or(0.0);
    const Frame_view view = make_frame_view(p.frame.image,
        p.layout ? &*p.layout : nullptr, p.bad.empty() ? nullptr : &p.bad,
        p.saturation ? static_cast<float>(*p.saturation) :
        std::numeric_limits<float>::infinity(), p.detection, p.background,
        e.gain);

    // The star profile, and the sources once more if the stars are not as
    // wide as assumed when they were first found.
    psf_options.family = profile == "moffat" ? Profile_family::Moffat :
        Profile_family::Gaussian;
    psf_options.fwhm_guess = options.fwhm;
    e.psf = measure_psf(view, found.sources, psf_options);
    e.assumed_fwhm = options.fwhm;
    if (std::fabs(e.psf.median_fwhm / options.fwhm - 1.0) > 0.2) {
        options.fwhm = e.psf.median_fwhm;
        psf_options.fwhm_guess = e.psf.median_fwhm;
        found = find_sources(p.detection, p.background, options);
        e.psf = measure_psf(view, found.sources, psf_options);
    }
    // A caller that wants the frame's sky and star shape only, to fit a
    // few places of its own, stops here.
    if (measure_all) {
        e.measured = measure_sources(view, found.sources, e.psf,
            measure_options);
    }
    e.options = options;
    return e;
}

// The cards a source table carries about how its sources were found.
std::vector<objectica::Card>
extraction_cards(const Extraction &e)
{
    using namespace objectica;
    std::vector<Card> cards;
    const auto number_card = [&](const char *key, double value,
        int decimals, const char *comment) {
        Card card;
        card.key = key;
        card.value = number_text(value, decimals);
        card.comment = comment;
        cards.push_back(card);
    };
    Card family;
    family.key = "OBJPSF";
    family.value = profile_family_name(e.psf.family);
    family.is_string = true;
    family.comment = "star profile family";
    cards.push_back(family);
    number_card("OBJBETA", e.psf.beta, 3, "Moffat exponent of the frame");
    number_card("OBJFWHM", e.psf.median_fwhm, 3,
        "median star width, pixels");
    number_card("OBJTHRES", e.options.threshold, 2,
        "detection threshold, times the noise");
    number_card("OBJSKY", e.p.background.median_sky, 2,
        "median sky, camera units");
    number_card("OBJNOISE", e.p.background.median_noise *
        std::sqrt(static_cast<double>(e.p.detection.averaged)), 3,
        "median noise of 1 frame pixel");
    number_card("OBJEGAIN", e.gain, 5,
        "electrons per camera unit used, 0 if unknown");
    number_card("OBJNSRC", static_cast<double>(e.measured.sources.size()),
        0, "sources in the table");
    number_card("OBJWIDTH", static_cast<double>(e.p.frame.image.width), 0,
        "frame width, pixels");
    number_card("OBJHEIGH", static_cast<double>(e.p.frame.image.height),
        0, "frame height, pixels");
    return cards;
}

// The history lines a source table carries: the frame, the bad pixel map,
// and what the flags and positions mean.
std::vector<std::string>
extraction_history(const std::string &path, const std::string &mask_path)
{
    return {"objectica extract " OBJECTICA_VERSION ": sources of " + path,
        "bad pixel map: " + or_none(mask_path),
        "flags: 1 edge, 2 saturated, 4 repaired pixels, 8 blended,",
        "16 trailed, 32 not measured, 64 shape differs,",
        "128 aperture incomplete",
        "positions in frame pixels, (0, 0) the center of the first "
        "stored pixel"};
}

// Finds and measures the sources of 1 frame and prints a summary; -o
// writes the SOURCES table and --list a text list.
int
cmd_extract(int argc, char **argv)
{
    std::string dialects_option;
    std::string path;
    std::string output;
    std::string list_path;
    std::string mask_path;
    std::string profile = "moffat";
    objectica::Background_options bg_options;
    objectica::Find_options options;
    objectica::Psf_options psf_options;
    objectica::Measure_options measure_options;
    double saturation = 0.0;
    double gain_option = 0.0;
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        const bool has_value = i + 1 < argc;
        if (arg == "--dialects" && has_value) {
            dialects_option = argv[++i];
        } else if (arg == "-o" && has_value) {
            output = argv[++i];
        } else if (arg == "--fwhm" && has_value) {
            options.fwhm = std::atof(argv[++i]);
        } else if (arg == "--threshold" && has_value) {
            options.threshold = std::atof(argv[++i]);
        } else if (arg == "--dip-sigma" && has_value) {
            options.dip_sigma = std::atof(argv[++i]);
        } else if (arg == "--dip-fraction" && has_value) {
            options.dip_fraction = std::atof(argv[++i]);
        } else if (arg == "--profile" && has_value) {
            profile = argv[++i];
        } else if (arg == "--gain" && has_value) {
            gain_option = std::atof(argv[++i]);
        } else if (arg == "--saturation" && has_value) {
            saturation = std::atof(argv[++i]);
        } else if (arg == "--mask" && has_value) {
            mask_path = argv[++i];
        } else if (arg == "--list" && has_value) {
            list_path = argv[++i];
        } else if (arg == "--no-trails") {
            measure_options.trail_elongation = 1.0e9;
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "objectica extract: unknown option '" << arg
                      << "'\n";
            return EXIT_FAILURE;
        } else if (path.empty()) {
            path = arg;
        } else {
            std::cerr << "objectica extract: takes one file\n";
            return EXIT_FAILURE;
        }
    }
    if (path.empty() || !(options.fwhm > 0.0) ||
        !(options.threshold >= options.grow_threshold) ||
        (profile != "moffat" && profile != "gaussian")) {
        std::cerr
            << "Usage: objectica extract [-o <sources.fits>] "
               "[--list <out.txt>]\n"
               "           [--mask <bad pixel map>] [--fwhm <pixels>] "
               "[--threshold <sigma>]\n"
               "           [--profile moffat|gaussian] "
               "[--gain <electrons per unit>]\n"
               "           [--saturation <level>] [--dialects <table>] "
               "<file>\n"
               "  -o            write the measured sources as a FITS "
               "table\n"
               "  --list        write them as text, one per line\n"
               "  --mask        the map 'objectica calibrate --mask' wrote: "
               "repaired pixels\n"
               "                are then left out of every fit\n"
               "  --fwhm        a first guess of the star width, frame "
               "pixels (default 5.5)\n"
               "  --threshold   how far a source must stand above the "
               "noise (default 4,\n"
               "                at least 2)\n"
               "  --dip-sigma, --dip-fraction\n"
               "                2 peaks that run together are separate "
               "sources when the\n"
               "                lower stands above the dip between them by "
               "this many times\n"
               "                the noise (default 3) and this share of its "
               "height (0.1)\n"
               "  --no-trails   do not try the trailed model on stretched "
               "sources\n"
               "  With neither -o nor --list, the frame is measured and "
               "summarized, and\n"
               "  nothing is written.\n";
        return EXIT_FAILURE;
    }

    using namespace objectica;
    const Extraction e = run_extraction(path, dialects_option, mask_path,
        saturation, gain_option, profile, bg_options, options, psf_options,
        measure_options);
    const Prepared_frame &p = e.p;
    const Psf_field &psf = e.psf;
    const Measure_result &measured = e.measured;
    const double gain = e.gain;
    const double assumed = e.assumed_fwhm;
    options = e.options;

    long edge = 0;
    long saturated = 0;
    long repaired = 0;
    long blended = 0;
    std::vector<double> bright_sigma;
    std::vector<double> faint_sigma;
    std::vector<double> chi2;
    std::vector<double> flux_ratio;
    for (const Source &s : measured.sources) {
        edge += (s.flags & k_src_edge) != 0;
        saturated += (s.flags & k_src_saturated) != 0;
        repaired += (s.flags & k_src_bad) != 0;
        blended += (s.flags & k_src_blended) != 0;
        if ((s.flags & k_src_not_measured) != 0) {
            continue;
        }
        const double sigma = std::hypot(s.sigma_x, s.sigma_y);
        chi2.push_back(s.chi2);
        if (s.peak_snr >= 50.0) {
            bright_sigma.push_back(sigma);
            if (s.flags == 0 && s.flux > 0.0) {
                flux_ratio.push_back(s.aperture_flux / s.flux);
            }
        } else if (s.peak_snr >= 5.0 && s.peak_snr < 10.0) {
            faint_sigma.push_back(sigma);
        }
    }

    print_prepared(path, p, bg_options.cell);
    if (gain > 0.0) {
        std::printf("%-22s%.4f\n", "electrons per unit", gain);
    } else {
        std::printf("%-22s%s\n", "electrons per unit", "unknown: the "
            "noise of each source's own light is left out; name it with "
            "--gain");
    }
    const Shape_description center = describe_shape(psf.family,
        psf.shape_at(0.5 * (psf.width - 1), 0.5 * (psf.height - 1)));
    std::printf("%-22s%s, width %.2f pixels at the center (median %.2f), "
        "from %d stars\n", "star profile",
        profile_family_name(psf.family).c_str(), center.fwhm,
        psf.median_fwhm, psf.used);
    if (assumed != options.fwhm) {
        std::printf("%-22s%.2f was assumed; sources were found again with "
            "%.2f\n", "", assumed, options.fwhm);
    }
    std::printf("%-22s%zu standing %.1f times above the noise or more\n",
        "sources", measured.sources.size(), options.threshold);
    std::printf("%-22s%d, and %d not\n", "measured", measured.measured,
        measured.not_measured);
    const char *label = "not measured";
    for (int r = 1; r < 6; ++r) {
        if (measured.failures[r] > 0) {
            std::printf("%-22s%d: %s\n", label, measured.failures[r],
                fit_failure_text(static_cast<Fit_failure>(r)));
            label = "";
        }
    }
    std::printf("%-22s%.3f pixel, median, for sources at 50 times the "
        "noise or more (%zu)\n", "position uncertainty",
        median_value(bright_sigma), bright_sigma.size());
    std::printf("%-22s%.3f pixel, median, for sources at 5 to 10 times "
        "(%zu)\n", "", median_value(faint_sigma), faint_sigma.size());
    std::printf("%-22s%.2f, median (1 when model and noise are right)\n",
        "chi2 per pixel", median_value(chi2));
    std::printf("%-22s%.3f, median, for clean sources at 50 or more "
        "(%zu)\n", "aperture over fitted", median_value(flux_ratio),
        flux_ratio.size());
    std::printf("%-22s%d of %d checked: own shape differs from the "
        "frame's\n", "shape", measured.shape_differs,
        measured.shape_checked);
    std::printf("%-22s%d fitted better by the trailed model\n", "trailed",
        measured.trailed);
    std::printf("%-22s%ld on the edge, %ld saturated, %ld blended",
        "flagged", edge, saturated, blended);
    if (mask_path.empty()) {
        std::printf("; repaired pixels not known (no --mask)\n");
    } else {
        std::printf(", %ld with repaired pixels\n", repaired);
    }
    // A frame in which the telescope moved during the exposure shows each
    // star twice.
    const Frame_quality quality =
        judge_frame(measured.sources, Quality_options());
    if (!quality.verdict.empty()) {
        std::printf("%-22s%s\n", "not fit to measure",
            quality.verdict.c_str());
    } else if (!measured.sources.empty() && static_cast<double>(blended) >
        0.2 * static_cast<double>(measured.sources.size())) {
        std::printf("%-22s%.0f%% of the sources are blended: the frame may "
            "be badly trailed\n", "look at this frame",
            100.0 * static_cast<double>(blended) /
            static_cast<double>(measured.sources.size()));
    }

    if (!output.empty()) {
        write_fits_table(output, p.frame.header, extraction_cards(e),
            extraction_history(path, mask_path),
            sources_to_table(measured.sources));
        std::printf("%-22s%s\n", "written", output.c_str());
    }
    if (!list_path.empty()) {
        std::FILE *out = std::fopen(list_path.c_str(), "w");
        if (out == nullptr) {
            throw std::runtime_error(list_path + ": cannot be written");
        }
        std::fprintf(out, "# objectica extract " OBJECTICA_VERSION
            ": sources of %s\n"
            "# positions in frame pixels, (0, 0) the center of the first "
            "stored pixel\n"
            "# flags: 1 edge, 2 saturated, 4 repaired pixels, 8 blended, "
            "16 trailed,\n"
            "#   32 not measured, 64 shape differs, 128 aperture "
            "incomplete\n"
            "# x y sigma_x sigma_y flux sigma_flux aperture_flux peak_snr "
            "fwhm chi2 flags\n", path.c_str());
        for (const Source &s : measured.sources) {
            std::fprintf(out, "%.4f %.4f %.4f %.4f %.1f %.1f %.1f %.2f %.3f "
                "%.3f %d\n", s.x, s.y, s.sigma_x, s.sigma_y, s.flux,
                s.sigma_flux, s.aperture_flux, s.peak_snr, s.fwhm, s.chi2,
                static_cast<int>(s.flags));
        }
        std::fclose(out);
        std::printf("%-22s%s\n", "list", list_path.c_str());
    }
    if (output.empty() && list_path.empty()) {
        std::printf("%-22s%s\n", "written", "nothing: give -o or --list");
    }
    return EXIT_SUCCESS;
}

// One family's description of the frame's star profile, printed.
// Where catalog fields are kept: the option, then the observatory file,
// then the user's cache folder.
std::string
find_catalog_cache(const std::string &from_option,
    const objectica::Catalog_config &config)
{
    if (!from_option.empty()) {
        return from_option;
    }
    if (!config.cache_dir.empty()) {
        return config.cache_dir;
    }
    const char *xdg = std::getenv("XDG_CACHE_HOME");
    const char *home = std::getenv("HOME");
    if (xdg != nullptr && *xdg != '\0') {
        return std::string(xdg) + "/objectica/catalog";
    }
    if (home != nullptr && *home != '\0') {
        return std::string(home) + "/.cache/objectica/catalog";
    }
    return "objectica-catalog";
}

// The Gaia client's settings: its own defaults, with what the observatory
// file's catalog section names in their place, and the cache folder from
// find_catalog_cache.
objectica::Gaia_settings
gaia_settings_from(const objectica::Catalog_config &config,
    const std::string &cache_option)
{
    objectica::Gaia_settings settings;
    settings.online = config.online;
    if (!config.url.empty()) {
        settings.url = config.url;
    }
    settings.cache_dir = find_catalog_cache(cache_option, config);
    settings.margin_deg = config.margin_deg.value_or(settings.margin_deg);
    settings.fetch_faintest =
        config.fetch_faintest.value_or(settings.fetch_faintest);
    settings.timeout_s = config.timeout_s.value_or(settings.timeout_s);
    return settings;
}

// Whether a command reads GRAPPA3E, and from where: the folder named on
// the command line, else the observatory file's when it names that
// catalog as its source.
bool
wants_grappa(const std::string &option,
    const objectica::Catalog_config &config)
{
    return !option.empty() || config.source == "grappa3e";
}

// The GRAPPA3E folder: the command line's, else the observatory file's.
std::string
grappa_dir_from(const std::string &option,
    const objectica::Catalog_config &config)
{
    return !option.empty() ? option : config.grappa3e_dir;
}

// A path as 1 word for the shell.
std::string
shell_quoted(const std::string &text)
{
    std::string out = "'";
    for (char c : text) {
        if (c == '\'') {
            out += "'\\''";
        } else {
            out += c;
        }
    }
    return out + "'";
}

// The first of the 7-Zip programs installed, or nothing.
std::string
find_unpacker()
{
    const char *path = std::getenv("PATH");
    if (path == nullptr) {
        return "";
    }
    const std::string all = path;
    for (const char *name : {"7z", "7zz", "7za", "7zr"}) {
        std::size_t from = 0;
        while (from <= all.size()) {
            std::size_t to = all.find(':', from);
            if (to == std::string::npos) {
                to = all.size();
            }
            const std::filesystem::path candidate =
                std::filesystem::path(all.substr(from, to - from)) / name;
            std::error_code ignored;
            if (to > from &&
                std::filesystem::is_regular_file(candidate, ignored)) {
                return candidate.string();
            }
            from = to + 1;
        }
    }
    return "";
}

// Lists the archives GRAPPA3E comes in, each with its declination range
// in degrees and whether `dir` holds it. An empty `dir` lists them with
// no state. Always succeeds.
int
grappa_bands_report(const std::string &dir)
{
    using namespace objectica;
    std::printf("%-22s%s\n", "GRAPPA3E folder",
        dir.empty() ? "not set: name it with --grappa or as "
        "\"grappa3e_dir\" in the observatory file" : dir.c_str());
    std::printf("%-22s%s\n", "published at", k_grappa_url);
    for (const Grappa_band &band : grappa_bands()) {
        std::string state = "-";
        if (!dir.empty()) {
            const Grappa_band_state held = grappa_band_state(dir, band);
            state = held.present == held.expected ? "installed" :
                held.present == 0 ? "not installed" :
                std::to_string(held.present) + " of " +
                std::to_string(held.expected) + " parts: incomplete";
        }
        std::printf("  dec %+3.0f to %+3.0f  %-32s %s\n", band.dec_low,
            band.dec_high, band.file.c_str(), state.c_str());
    }
    return EXIT_SUCCESS;
}

// Fetches the archive that covers a declination and unpacks it. Asked for
// by name on the command line, which is the person's say-so for this 1
// download; nothing is fetched otherwise.
int
grappa_fetch(const std::string &dir, double dec_deg, bool keep_archive)
{
    using namespace objectica;
    if (dir.empty()) {
        std::cerr << "objectica catalog: name the folder for GRAPPA3E "
                     "with --grappa, or as \"grappa3e_dir\" in the "
                     "observatory file\n";
        return EXIT_FAILURE;
    }
    if (!(dec_deg >= -90.0) || !(dec_deg <= 90.0)) {
        std::cerr << "objectica catalog: a declination is from -90 to 90\n";
        return EXIT_FAILURE;
    }
    Grappa_zone zone;
    zone.dec_dir = static_cast<int>(std::floor(dec_deg + 90.0));
    const Grappa_band &band = grappa_band_of(zone);
    const Grappa_band_state held = grappa_band_state(dir, band);
    std::printf("%-22s%s, declination %+.0f to %+.0f\n", "archive",
        band.file.c_str(), band.dec_low, band.dec_high);
    if (held.present == held.expected) {
        std::printf("%-22salready installed in %s\n", "", dir.c_str());
        return EXIT_SUCCESS;
    }
    std::string url = k_grappa_url;
    for (char c : band.file) {
        url += c == ' ' ? std::string("%20") : std::string(1, c);
    }
    std::filesystem::create_directories(dir);
    const std::string archive =
        (std::filesystem::path(dir) / band.file).string();
    std::string size_error;
    const long long size = remote_size(url, size_error);
    if (size < 0) {
        std::cerr << "objectica catalog: " << url << ": " << size_error
                  << "\n";
        return EXIT_FAILURE;
    }
    std::error_code ignored;
    const auto space = std::filesystem::space(dir, ignored);
    std::printf("%-22s%s\n", "from", url.c_str());
    std::printf("%-22s%.1f GB to download; it unpacks to about 1.5 times "
        "that\n", "size", static_cast<double>(size) / 1.0e9);
    if (!ignored && static_cast<double>(space.available) <
        2.7 * static_cast<double>(size)) {
        std::cerr << "objectica catalog: " << dir << " has "
                  << static_cast<long long>(space.available / 1000000000ULL)
                  << " GB free, too little for the archive and what it "
                     "unpacks to\n";
        return EXIT_FAILURE;
    }
    int last_percent = -1;
    const Download_result got = download_file(url, archive,
        [&](long long now, long long total) {
            const int percent = static_cast<int>(100.0 *
                static_cast<double>(now) / static_cast<double>(total));
            if (percent != last_percent) {
                last_percent = percent;
                std::fprintf(stderr, "\r%-22s%d%%", "downloading",
                    percent);
                std::fflush(stderr);
            }
        });
    if (last_percent >= 0) {
        std::fprintf(stderr, "\n");
    }
    if (!got.ok) {
        std::cerr << "objectica catalog: " << archive << ": " << got.error
                  << ". Run the command again to continue from what "
                     "arrived.\n";
        return EXIT_FAILURE;
    }
    std::printf("%-22s%s, %lld bytes, the size the server stated%s\n",
        "downloaded", archive.c_str(), got.bytes,
        got.resumed ? " (continued from an earlier part)" : "");

    const std::string unpacker = find_unpacker();
    if (unpacker.empty()) {
        std::printf("%-22sno 7-Zip program (7z, 7zz, 7za or 7zr) is "
            "installed. Install one\n%-22s(Debian: p7zip-full) and run "
            "this command again, or unpack the\n%-22sarchive into %s "
            "yourself.\n", "not unpacked", "", "", dir.c_str());
        return EXIT_FAILURE;
    }
    std::printf("%-22swith %s ...\n", "unpacking", unpacker.c_str());
    std::fflush(stdout);
    const std::string command = shell_quoted(unpacker) + " x -y -bd -o" +
        shell_quoted(dir) + " " + shell_quoted(archive) + " > /dev/null";
    if (std::system(command.c_str()) != 0) {
        std::cerr << "objectica catalog: " << unpacker
                  << " did not unpack " << archive << "\n";
        return EXIT_FAILURE;
    }
    const Grappa_band_state after = grappa_band_state(dir, band);
    if (after.present != after.expected) {
        std::cerr << "objectica catalog: after unpacking, " << after.present
                  << " of the archive's " << after.expected
                  << " parts are in " << dir << "; the archive is kept\n";
        return EXIT_FAILURE;
    }
    std::printf("%-22s%d directories in %s\n", "installed", after.present,
        dir.c_str());
    if (!keep_archive) {
        std::filesystem::remove(archive, ignored);
        std::printf("%-22sthe archive, now unpacked\n", "removed");
    }
    return EXIT_SUCCESS;
}

// Lists the reference stars of a frame's field or of a named field, moved
// to the date; also lists what the cache holds, and lists or fetches the
// GRAPPA3E archives.
int
cmd_catalog(int argc, char **argv)
{
    using namespace objectica;
    std::string path;
    std::string dialects_option;
    std::string observatory_option;
    std::string cache_option;
    std::string list_path;
    std::string date_option;
    std::optional<double> ra;
    std::optional<double> dec;
    std::optional<double> radius;
    double faintest = 17.0;
    bool offline = false;
    bool show_cache = false;
    bool show_bands = false;
    bool keep_archive = false;
    std::string grappa_option;
    std::optional<double> fetch_dec;
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        const bool has_value = i + 1 < argc;
        if (arg == "--dialects" && has_value) {
            dialects_option = argv[++i];
        } else if (arg == "--observatory" && has_value) {
            observatory_option = argv[++i];
        } else if (arg == "--cache" && has_value) {
            cache_option = argv[++i];
        } else if (arg == "--list" && has_value) {
            list_path = argv[++i];
        } else if (arg == "--date" && has_value) {
            date_option = argv[++i];
        } else if (arg == "--ra" && has_value) {
            ra = std::atof(argv[++i]);
        } else if (arg == "--dec" && has_value) {
            dec = std::atof(argv[++i]);
        } else if (arg == "--radius" && has_value) {
            radius = std::atof(argv[++i]);
        } else if (arg == "--faintest" && has_value) {
            faintest = std::atof(argv[++i]);
        } else if (arg == "--offline") {
            offline = true;
        } else if (arg == "--held") {
            show_cache = true;
        } else if (arg == "--grappa" && has_value) {
            grappa_option = argv[++i];
        } else if (arg == "--grappa-bands") {
            show_bands = true;
        } else if (arg == "--grappa-fetch" && has_value) {
            fetch_dec = std::atof(argv[++i]);
        } else if (arg == "--keep-archive") {
            keep_archive = true;
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "objectica catalog: unknown option '" << arg
                      << "'\n";
            return EXIT_FAILURE;
        } else {
            path = arg;
        }
    }
    const bool by_position = ra && dec && radius;
    if (!show_cache && !show_bands && !fetch_dec &&
        (path.empty() != by_position ||
            (radius && !(*radius > 0.0)) || !(faintest > 0.0))) {
        std::cerr <<
            "Usage: objectica catalog [options] <frame>\n"
            "       objectica catalog [options] --ra <deg> --dec <deg> "
            "--radius <deg>\n"
            "       objectica catalog --held [--cache <folder>]\n"
            "       objectica catalog --grappa-bands [--grappa <folder>]\n"
            "       objectica catalog --grappa-fetch <dec> "
            "[--grappa <folder>]\n"
            "Lists the Gaia reference stars of a field, moved by their "
            "proper motion\nto the date. With a frame, the field and the "
            "date are the frame's.\n"
            "  --faintest <mag>     faintest G magnitude (17)\n"
            "  --date <utc>         date for the positions, as "
            "2026-11-03T06:00:00\n"
            "  --list <file>        write the stars as text\n"
            "  --offline            use the cache only\n"
            "  --held               list the fields the cache holds\n"
            "  --cache <folder>     the cache, instead of the configured "
            "one\n"
            "  --grappa <folder>    take the stars from GRAPPA3E, a copy "
            "of Gaia EDR3 on\n"
            "                       disk under that folder, with no "
            "network\n"
            "  --grappa-bands       list the 10 archives GRAPPA3E comes "
            "in and which\n"
            "                       are installed\n"
            "  --grappa-fetch <dec> download and unpack the archive that "
            "covers that\n"
            "                       declination (4 to 6 GB; needs a 7-Zip "
            "program);\n"
            "                       --keep-archive keeps the download\n"
            "  --observatory <file> --dialects <table>\n"
            "A field the cache lacks is asked of a catalog service only "
            "when the\nobservatory file's \"catalog\" section sets "
            "\"online\" to true. Setting its\n\"source\" to "
            "\"grappa3e\" and \"grappa3e_dir\" to the folder makes "
            "GRAPPA3E the\ncatalog every command uses.\n";
        return EXIT_FAILURE;
    }

    Observatory obs;
    const std::string obs_path = find_observatory(observatory_option);
    if (!obs_path.empty()) {
        obs = load_observatory(obs_path);
    }
    Gaia_settings settings = gaia_settings_from(obs.catalog, cache_option);
    if (offline) {
        settings.online = false;
    }
    const bool use_grappa = wants_grappa(grappa_option, obs.catalog);
    const std::string grappa_dir =
        grappa_dir_from(grappa_option, obs.catalog);
    if (show_bands) {
        return grappa_bands_report(grappa_dir);
    }
    if (fetch_dec) {
        return grappa_fetch(grappa_dir, *fetch_dec, keep_archive);
    }

    if (show_cache) {
        const std::vector<Cache_entry> held = list_cache(settings.cache_dir);
        std::printf("%-22s%s\n", "cache", settings.cache_dir.c_str());
        std::printf("%-22s%zu\n", "fields held", held.size());
        for (const Cache_entry &e : held) {
            std::printf("  %-6s ra %9.5f  dec %+9.5f  radius %.3f  to G "
                "%.1f  fetched %s\n", e.catalog.c_str(), e.ra_deg,
                e.dec_deg, e.radius_deg, e.faintest, e.fetched.c_str());
        }
        return EXIT_SUCCESS;
    }

    Cone request;
    request.faintest = faintest;
    std::optional<Utc_time> when;
    if (!date_option.empty()) {
        when = parse_utc(date_option);
        if (!when) {
            std::cerr << "objectica catalog: '" << date_option
                      << "' is not a date and time\n";
            return EXIT_FAILURE;
        }
    }
    if (by_position) {
        request.ra_deg = *ra;
        request.dec_deg = *dec;
        request.radius_deg = *radius;
    } else {
        const Dialect_table table =
            load_dialect_table(find_dialect_table(dialects_option));
        const Fits_frame frame = read_frame(path, false);
        const Frame_meta meta = resolve_frame_meta(frame.header, table);
        const auto scale = pixel_scale_arcsec(meta);
        if (!meta.ra_deg || !meta.dec_deg || !scale) {
            throw std::runtime_error(path + ": the header lacks a pointing "
                "or the focal length and pixel size, so the field is not "
                "known; name it with --ra, --dec and --radius");
        }
        request.ra_deg = *meta.ra_deg;
        request.dec_deg = *meta.dec_deg;
        // Half the diagonal, and a tenth more for a pointing that is off.
        request.radius_deg = 1.1 * 0.5 * std::hypot(
            static_cast<double>(frame.image.width),
            static_cast<double>(frame.image.height)) * *scale / 3600.0;
        if (!when) {
            const Path_facts facts = read_archive_path(obs.archive,
                std::filesystem::absolute(path).lexically_normal().string());
            const Rig_identity rig = identify_rig(obs, meta,
                frame.image.width, frame.image.height, facts);
            when = resolve_timing(meta, rig.settings).mid_exposure;
        }
    }
    if (!when) {
        throw std::runtime_error("no date for the positions: the frame "
            "gives none; name one with --date");
    }
    // 2440587.5 is the Julian date of 1970-01-01T00:00:00.
    request.epoch_year = julian_year(2440587.5 +
        static_cast<double>(when->ns) / 86400.0e9);

    Curl_http http;
    std::unique_ptr<Reference_catalog> chosen;
    if (use_grappa) {
        chosen = std::make_unique<Grappa_catalog>(
            Grappa_settings{grappa_dir});
    } else {
        chosen = std::make_unique<Gaia_catalog>(settings, &http);
    }
    Reference_catalog &catalog = *chosen;
    const Cone_result found = catalog.cone(request);

    std::size_t no_motion = 0;
    std::size_t no_color = 0;
    std::size_t duplicated = 0;
    std::size_t poor_fit = 0;
    std::vector<double> sigmas;
    for (const Reference_star &s : found.stars) {
        no_motion += (s.flags & k_ref_no_proper_motion) != 0;
        no_color += (s.flags & k_ref_no_color) != 0;
        duplicated += (s.flags & k_ref_duplicated) != 0;
        poor_fit += (s.flags & k_ref_poor_fit) != 0;
        if ((s.flags & k_ref_no_proper_motion) == 0) {
            sigmas.push_back(std::hypot(s.sigma_ra_mas, s.sigma_dec_mas));
        }
    }
    std::printf("%-22s%s\n", "catalog", catalog.mpc_name().c_str());
    std::printf("%-22sra %.5f  dec %+.5f  radius %.4f deg\n", "field",
        request.ra_deg, request.dec_deg, request.radius_deg);
    std::printf("%-22s%s (epoch %.4f)\n", "positions at",
        format_utc(*when, 0).c_str(), request.epoch_year);
    std::printf("%-22s%s%s\n", "from", use_grappa ? "disk, " :
        found.from_cache ? "cache, " : "service, ", found.origin.c_str());
    std::printf("%-22s%zu to G %.2f\n", "stars", found.stars.size(),
        faintest);
    std::printf("%-22s%zu\n", "no proper motion", no_motion);
    std::printf("%-22s%zu\n", "no color", no_color);
    std::printf("%-22s%zu\n", "marked duplicated", duplicated);
    std::printf("%-22s%zu\n", "poor fit (RUWE)", poor_fit);
    if (!sigmas.empty()) {
        std::printf("%-22s%.2f mas, median of those with a proper "
            "motion\n", "position uncertainty", median_value(sigmas));
    }
    if (!list_path.empty()) {
        std::FILE *out = std::fopen(list_path.c_str(), "w");
        if (out == nullptr) {
            throw std::runtime_error(list_path + ": cannot be written");
        }
        std::fprintf(out, "# objectica catalog " OBJECTICA_VERSION ": %s, "
            "positions at epoch %.5f\n"
            "# flags: 1 no proper motion, 2 no color, 4 duplicated, "
            "8 poor fit, 16 no magnitude\n"
            "# source_id ra_deg dec_deg sigma_ra_mas sigma_dec_mas "
            "pm_ra pm_dec g bp rp flags\n", catalog.mpc_name().c_str(),
            request.epoch_year);
        for (const Reference_star &s : found.stars) {
            std::fprintf(out, "%lld %.9f %.9f %.3f %.3f %.3f %.3f %.4f "
                "%.4f %.4f %d\n", static_cast<long long>(s.source_id),
                s.ra_deg, s.dec_deg, s.sigma_ra_mas, s.sigma_dec_mas,
                s.pm_ra_mas_yr, s.pm_dec_mas_yr, s.g_mag, s.bp_mag,
                s.rp_mag, static_cast<int>(s.flags));
        }
        std::fclose(out);
        std::printf("%-22s%s\n", "list", list_path.c_str());
    }
    return EXIT_SUCCESS;
}

// Matches the sources of a frame or of a source table to reference stars,
// fits the plate solution and the brightness scale, prints them, and
// writes them when asked.
int
cmd_solve(int argc, char **argv)
{
    using namespace objectica;
    std::string path;
    std::string dialects_option;
    std::string observatory_option;
    std::string cache_option;
    std::string residuals_path;
    std::string date_option;
    std::optional<double> ra;
    std::optional<double> dec;
    std::optional<double> scale_option;
    std::optional<double> faintest_option;
    double search = 0.25;
    bool offline = false;
    bool write_table = false;
    bool any_quality = false;
    std::string grappa_option;
    std::string frame_path;
    std::string mask_path;
    std::string output;
    double gain_option = 0.0;
    Solve_hint hint;
    Solve_options options;
    Zero_point_options zero_options;
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        const bool has_value = i + 1 < argc;
        if (arg == "--dialects" && has_value) {
            dialects_option = argv[++i];
        } else if (arg == "--observatory" && has_value) {
            observatory_option = argv[++i];
        } else if (arg == "--cache" && has_value) {
            cache_option = argv[++i];
        } else if (arg == "--residuals" && has_value) {
            residuals_path = argv[++i];
        } else if (arg == "--date" && has_value) {
            date_option = argv[++i];
        } else if (arg == "--ra" && has_value) {
            ra = std::atof(argv[++i]);
        } else if (arg == "--dec" && has_value) {
            dec = std::atof(argv[++i]);
        } else if (arg == "--scale" && has_value) {
            scale_option = std::atof(argv[++i]);
        } else if (arg == "--scale-tolerance" && has_value) {
            hint.scale_tolerance = std::atof(argv[++i]) / 100.0;
        } else if (arg == "--search" && has_value) {
            search = std::atof(argv[++i]);
        } else if (arg == "--faintest" && has_value) {
            faintest_option = std::atof(argv[++i]);
        } else if (arg == "--order" && has_value) {
            options.distortion_order = std::atoi(argv[++i]);
        } else if (arg == "--max-scatter" && has_value) {
            options.max_unexplained_pixels = std::atof(argv[++i]);
        } else if (arg == "--frame" && has_value) {
            frame_path = argv[++i];
        } else if (arg == "--write") {
            write_table = true;
        } else if (arg == "--fixed-order") {
            options.order_by_evidence = false;
        } else if (arg == "--color" && has_value) {
            zero_options.color_pivot = std::atof(argv[++i]);
        } else if (arg == "--mask" && has_value) {
            mask_path = argv[++i];
        } else if (arg == "-o" && has_value) {
            output = argv[++i];
        } else if (arg == "--gain" && has_value) {
            gain_option = std::atof(argv[++i]);
        } else if (arg == "--any-quality") {
            any_quality = true;
        } else if (arg == "--grappa" && has_value) {
            grappa_option = argv[++i];
        } else if (arg == "--offline") {
            offline = true;
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "objectica solve: unknown option '" << arg << "'\n";
            return EXIT_FAILURE;
        } else if (path.empty()) {
            path = arg;
        } else {
            std::cerr << "objectica solve: takes one file\n";
            return EXIT_FAILURE;
        }
    }
    if (path.empty() || ra.has_value() != dec.has_value() ||
        (scale_option && !(*scale_option > 0.0)) ||
        !(hint.scale_tolerance > 0.0) || !(hint.scale_tolerance < 0.5) ||
        !(search >= 0.0) || (faintest_option && !(*faintest_option > 0.0)) ||
        options.distortion_order < 1 ||
        options.distortion_order > k_sip_max_order ||
        !(options.max_unexplained_pixels > 0.0)) {
        std::cerr <<
            "Usage: objectica solve [options] <frame.fits | sources.fits>\n"
            "Matches a frame's sources to Gaia DR3 reference stars, fits "
            "the plate\nsolution (a tangent-plane projection with "
            "polynomial distortion) and from\nthe same stars the "
            "brightness scale, and checks the uncertainties claimed\n"
            "against those stars. Given a frame, its sources are found and "
            "measured\nfirst, as 'objectica extract' does with its "
            "defaults; given the table\n'extract -o' wrote, that step is "
            "skipped. The guess of where the frame\npoints and its pixel "
            "scale come from the frame's header.\n"
            "  --mask <map>             with a frame: its bad pixel map, "
            "as for extract\n"
            "  --gain <e- per unit>     with a frame: as for extract\n"
            "  -o <sources.fits>        with a frame: write its sources, "
            "with their sky\n"
            "                           positions and magnitudes, as a "
            "table\n"
            "  --any-quality            solve a frame whose stars are "
            "doubled\n"
            "  --ra <deg> --dec <deg>   the field center, instead of the "
            "header's\n"
            "  --scale <arcsec>         the pixel scale, instead of the "
            "header's\n"
            "  --scale-tolerance <%>    how far off the scale may be (3)\n"
            "  --search <deg>           how far off the center may be "
            "(0.25)\n"
            "  --faintest <mag>         faintest G magnitude used (the "
            "depth the cache\n"
            "                           fetches to, 19 unless configured)\n"
            "  --date <utc>             date for the star positions, "
            "instead of the frame's\n"
            "  --order <n>              highest order of the distortion "
            "polynomial, 2 to 5,\n"
            "                           or 1 for none (3). No more is "
            "fitted than the\n"
            "                           stars show and can hold\n"
            "  --fixed-order            fit that order whether the stars "
            "show it or not,\n"
            "                           so long as they can hold it\n"
            "  --max-scatter <pixels>   refuse a solution whose stars "
            "scatter by more\n"
            "                           than this beyond their own "
            "uncertainties (0.25)\n"
            "  --color <BP-RP>          the color the zero point is stated "
            "at (0.82,\n"
            "                           near the Sun's, for asteroids)\n"
            "  --write                  record the solution in the file "
            "given: a frame's\n"
            "                           header gets the standard keywords "
            "other software\n"
            "                           reads; a table is written again "
            "with them and\n"
            "                           with sky positions and magnitudes\n"
            "  --frame <frame.fits>     with a table: record the solution "
            "in that\n"
            "                           frame's header too\n"
            "  --residuals <file>       write every matched star and its "
            "residual as text\n"
            "  --offline                use the catalog cache only\n"
            "  --grappa <folder>        take the stars from GRAPPA3E on "
            "disk under that\n"
            "                           folder, with no network\n"
            "  --cache <folder> --observatory <file> --dialects <table>\n"
            "A solution that is refused is written nowhere.\n";
        return EXIT_FAILURE;
    }

    // A source table, or a frame to make one from.
    Header header;
    std::vector<Source> sources;
    std::vector<Card> table_cards;
    std::vector<std::string> table_history;
    bool from_frame = false;
    int frame_width = 0;
    int frame_height = 0;
    try {
        sources =
            sources_from_table(read_fits_table(path, "SOURCES", header));
    } catch (const std::runtime_error &) {
        from_frame = true;
    }
    if (from_frame) {
        if (!frame_path.empty()) {
            std::cerr << "objectica solve: --frame goes with a source "
                         "table; use --write to record the solution in "
                         "the frame given\n";
            return EXIT_FAILURE;
        }
        const Extraction e = run_extraction(path, dialects_option,
            mask_path, 0.0, gain_option, "moffat", Background_options(),
            Find_options(), Psf_options(), Measure_options());
        sources = e.measured.sources;
        header = e.p.frame.header;
        table_cards = extraction_cards(e);
        table_history = extraction_history(path, mask_path);
        frame_width = static_cast<int>(e.p.frame.image.width);
        frame_height = static_cast<int>(e.p.frame.image.height);
        std::printf("%-22s%zu sources found and measured in the frame; "
            "star width %.2f pixels\n", "extracted", sources.size(),
            e.psf.median_fwhm);
        if (e.psf.unusable_share > 0.0) {
            std::printf("%-22sover %.0f%% of the frame the star shape is "
                "not described, and a round star\n%-22sof that width "
                "stands in: positions there are less sure than they "
                "claim\n", "", 100.0 * e.psf.unusable_share, "");
        }
    } else {
        if (!output.empty() || !mask_path.empty() || gain_option != 0.0) {
            std::cerr << "objectica solve: -o, --mask and --gain go with "
                         "a frame; this is a source table\n";
            return EXIT_FAILURE;
        }
        const auto width = header.number("OBJWIDTH");
        const auto height = header.number("OBJHEIGH");
        if (!width || !height || !(*width > 0.0) || !(*height > 0.0)) {
            throw std::runtime_error(path + ": the table does not state "
                "the frame's size (OBJWIDTH, OBJHEIGH); write it again "
                "with this version of 'objectica extract -o'");
        }
        frame_width = static_cast<int>(*width);
        frame_height = static_cast<int>(*height);
    }

    // A frame whose stars are doubled gives every position twice, and
    // neither is where the star was at the time the frame states.
    const Frame_quality quality = judge_frame(sources, Quality_options());
    if (quality.doubled && !any_quality) {
        std::printf("%-22s%zu, of a frame %d by %d pixels\n", "sources",
            sources.size(), frame_width, frame_height);
        std::printf("%-22s%s; --any-quality solves it all the same\n",
            "not solved", quality.verdict.c_str());
        return EXIT_FAILURE;
    }

    const Dialect_table table =
        load_dialect_table(find_dialect_table(dialects_option));
    const Frame_meta meta = resolve_frame_meta(header, table);
    Observatory obs;
    const std::string obs_path = find_observatory(observatory_option);
    if (!obs_path.empty()) {
        obs = load_observatory(obs_path);
    }

    if (ra) {
        hint.ra_deg = *ra;
        hint.dec_deg = *dec;
        hint.source = "the command line";
    } else if (meta.ra_deg && meta.dec_deg) {
        hint.ra_deg = *meta.ra_deg;
        hint.dec_deg = *meta.dec_deg;
        hint.source = "the header";
    } else {
        throw std::runtime_error(path + ": the header gives no pointing; "
            "name the field center with --ra and --dec");
    }
    const auto header_scale = pixel_scale_arcsec(meta);
    if (scale_option) {
        hint.scale_arcsec = *scale_option;
    } else if (header_scale) {
        hint.scale_arcsec = *header_scale;
    } else {
        throw std::runtime_error(path + ": the header lacks the focal "
            "length or the pixel size; name the pixel scale with --scale");
    }

    std::optional<Utc_time> when;
    if (!date_option.empty()) {
        when = parse_utc(date_option);
        if (!when) {
            std::cerr << "objectica solve: '" << date_option
                      << "' is not a date and time\n";
            return EXIT_FAILURE;
        }
    } else {
        const Path_facts facts = read_archive_path(obs.archive,
            std::filesystem::absolute(path).lexically_normal().string());
        const Rig_identity rig = identify_rig(obs, meta, frame_width,
            frame_height, facts);
        when = resolve_timing(meta, rig.settings).mid_exposure;
    }
    if (!when) {
        throw std::runtime_error("no date for the star positions: the "
            "frame gives none; name one with --date");
    }

    Gaia_settings settings = gaia_settings_from(obs.catalog, cache_option);
    if (offline) {
        settings.online = false;
    }
    Cone request;
    request.ra_deg = hint.ra_deg;
    request.dec_deg = hint.dec_deg;
    // Half the diagonal, and how far off the guess may be.
    request.radius_deg = 0.5 * std::hypot(frame_width, frame_height) *
        hint.scale_arcsec * (1.0 + hint.scale_tolerance) / 3600.0 + search;
    request.faintest = faintest_option.value_or(settings.fetch_faintest);
    // 2440587.5 is the Julian date of 1970-01-01T00:00:00.
    request.epoch_year = julian_year(2440587.5 +
        static_cast<double>(when->ns) / 86400.0e9);
    Curl_http http;
    const bool use_grappa = wants_grappa(grappa_option, obs.catalog);
    std::unique_ptr<Reference_catalog> chosen;
    if (use_grappa) {
        chosen = std::make_unique<Grappa_catalog>(Grappa_settings{
            grappa_dir_from(grappa_option, obs.catalog)});
    } else {
        chosen = std::make_unique<Gaia_catalog>(settings, &http);
    }
    Reference_catalog &catalog = *chosen;
    const Cone_result found = catalog.cone(request);

    const Plate_solution solution = solve_plate(sources, found.stars,
        frame_width, frame_height, hint, options);

    std::printf("%-22s%zu, of a frame %d by %d pixels\n", "sources",
        sources.size(), frame_width, frame_height);
    std::printf("%-22sra %.5f  dec %+.5f, from %s\n", "guess", hint.ra_deg,
        hint.dec_deg, hint.source.c_str());
    std::printf("%-22s%.4f arcsec per pixel, within %.0f%%\n", "",
        hint.scale_arcsec, 100.0 * hint.scale_tolerance);
    std::printf("%-22s%s, %zu stars to G %.2f within %.4f deg\n", "catalog",
        catalog.mpc_name().c_str(), found.stars.size(), request.faintest,
        request.radius_deg);
    std::printf("%-22s%s (epoch %.4f)\n", "positions at",
        format_utc(*when, 0).c_str(), request.epoch_year);
    std::printf("%-22s%s%s\n", "from", use_grappa ? "disk, " :
        found.from_cache ? "cache, " : "service, ", found.origin.c_str());
    std::printf("%-22s%d sources and %d stars; %ld pairs alike in shape\n",
        "triangles", solution.sources_in_triangles,
        solution.stars_in_triangles, solution.triangle_pairs);
    if (!solution.solved) {
        std::printf("%-22s%s\n", "not solved", solution.reason.c_str());
        return EXIT_FAILURE;
    }
    std::printf("%-22s%d pairs agree on the transformation taken, %d on "
        "the next best\n", "", solution.votes, solution.votes_next);
    if (solution.order_used >= 2) {
        std::printf("%-22swith distortion to order %d, which moves a pixel "
            "by up to %.2f pixels\n", "solved", solution.order_used,
            solution.distortion_pixels);
    } else {
        std::printf("%-22slinear fit, no distortion\n", "solved");
    }
    if (solution.order_used != solution.order_asked) {
        std::printf("%-22sorder %d was asked for: %s\n", "",
            solution.order_asked, solution.order_reason.c_str());
    }
    std::printf("%-22sra %.6f  dec %+.6f, %.1f arcsec from the guess\n",
        "frame middle", solution.wcs.linear.crval_ra,
        solution.wcs.linear.crval_dec,
        solution.hint_offset_arcsec);
    std::printf("%-22s%.5f arcsec per pixel, %+.2f%% from the guess\n",
        "scale", solution.scale_arcsec,
        100.0 * (solution.scale_arcsec / hint.scale_arcsec - 1.0));
    std::printf("%-22s%.3f deg: the y axis, from north through east\n",
        "rotation", solution.rotation_deg);
    std::printf("%-22s%s\n", "mirrored", solution.mirrored ? "yes" :
        "no: east is counterclockwise from north, as on the sky");
    std::printf("%-22s%d sources on a catalog star; chance alone would "
        "put %.1f there\n", "matched", solution.stars_matched,
        solution.chance_matches);
    std::printf("%-22s%d clean stars, in %d rounds\n", "fitted",
        solution.stars_used, solution.rounds);
    std::printf("%-22s%.3f arcsec in RA, %.3f in Dec (rms of the stars "
        "fitted)\n", "scatter", solution.rms_ra, solution.rms_dec);
    std::printf("%-22s%.3f arcsec (%.3f pixel) beyond the stars' own "
        "uncertainties\n", "unexplained", solution.unexplained_arcsec,
        solution.unexplained_arcsec / solution.scale_arcsec);
    std::printf("%-22s%d of the %d brightest sources are on a catalog "
        "star\n", "bright sources", solution.bright_matched,
        solution.bright_tried);
    {
        double worst = 0.0;
        for (int corner = 0; corner < 4; ++corner) {
            worst = std::max(worst, solution_sigma_arcsec(solution,
                (corner & 1) != 0 ? frame_width - 1.0 : 0.0,
                (corner & 2) != 0 ? frame_height - 1.0 : 0.0));
        }
        std::printf("%-22s%.4f arcsec at the middle, %.4f at the worst "
            "corner (1 sigma,\n%-22seach coordinate; the fit alone)\n",
            "solution uncertain by", solution_sigma_arcsec(solution,
            0.5 * (frame_width - 1), 0.5 * (frame_height - 1)), worst, "");
    }

    // The brightness scale, from the same matched stars.
    const Zero_point zero = fit_zero_point(sources, found.stars,
        solution.residuals, zero_options);
    if (zero.fitted) {
        std::printf("%-22s%s = %.3f - 2.5 log10(flux), +/- %.3f, at BP-RP "
            "%.2f\n", "zero point", zero.band.c_str(), zero.zero_point,
            zero.sigma_zero_point, zero.color_pivot);
        if (zero.color_fitted) {
            std::printf("%-22s%+.3f +/- %.3f magnitude for each magnitude "
                "of BP-RP beyond that\n", "color term", zero.color_term,
                zero.sigma_color_term);
        } else {
            std::printf("%-22snot fitted: %s\n", "color term",
                zero.color_reason.c_str());
        }
        std::printf("%-22s%d of %d clean stars with colors, G %.1f to "
            "%.1f, BP-RP %.2f to %.2f\n", "", zero.stars_used,
            zero.stars_candidate, zero.brightest_used, zero.faintest_used,
            zero.color_low, zero.color_high);
        std::printf("%-22s%.3f magnitude rms; %.3f beyond the stars' own "
            "flux uncertainties\n", "", zero.rms_mag, zero.unexplained_mag);
        if (std::isfinite(zero.limiting_mag)) {
            std::printf("%-22sG %.2f: a star at BP-RP %.2f whose flux is "
                "%.0f times its uncertainty\n", "limiting magnitude",
                zero.limiting_mag, zero.color_pivot, zero.limit_snr);
        } else {
            std::printf("%-22snot known: the frame has too few faint "
                "sources to judge by\n", "limiting magnitude");
        }
    } else {
        std::printf("%-22snot fitted: %s\n", "zero point",
            zero.reason.c_str());
    }

    // The uncertainties claimed, against what the reference stars show.
    const Frame_errors errors = check_frame_errors(sources, found.stars,
        solution, zero, Error_model_options());
    const auto print_check = [](const char *label, const char *what,
        const char *unit, int decimals, const Error_model &m, int stars) {
        if (!m.checked) {
            std::printf("%-22s%s not checked: %s\n", label, what,
                m.reason.c_str());
            return;
        }
        std::printf("%-22s%s: the stars are off by %.2f times what was "
            "claimed (%d stars)\n", label, what, m.ratio_before, stars);
        if (m.scale > 1.0 || m.floor > 0.0) {
            std::printf("%-22sclaims are multiplied by %.2f and %.*f %s is "
                "added in quadrature;\n%-22sthen %.2f times\n", "",
                m.scale, decimals, m.floor, unit, "", m.ratio_after);
        } else {
            std::printf("%-22sclaims are left as they are\n", "");
        }
        if (m.fitted_scale < 0.95) {
            std::printf("%-22sthe factor found was %.2f; claims are never "
                "made smaller\n", "", m.fitted_scale);
        }
    };
    print_check("uncertainty check", "positions", "arcsec", 3,
        errors.position, errors.position.count / 2);
    print_check("", "brightness", "magnitude", 3, errors.brightness,
        errors.brightness.count);

    if (!residuals_path.empty()) {
        std::FILE *out = std::fopen(residuals_path.c_str(), "w");
        if (out == nullptr) {
            throw std::runtime_error(residuals_path + ": cannot be written");
        }
        std::fprintf(out, "# objectica solve " OBJECTICA_VERSION
            ": matched stars of %s\n"
            "# residuals are measured less catalog, arcseconds on the "
            "sky; used is 1 for\n# stars the fit used\n"
            "# d_mag is the catalog's G less the magnitude the brightness "
            "scale gives the\n# source, nan for a star that was no "
            "candidate for it; mag_used is 1 for stars\n# the scale was "
            "fitted to\n"
            "# x y source_id g d_ra d_dec sigma_x sigma_y source_flags "
            "star_flags used flux sigma_flux bp_rp d_mag mag_used\n",
            path.c_str());
        std::vector<int> scale_of(sources.size(), -1);
        for (std::size_t i = 0; i < zero.stars.size(); ++i) {
            scale_of[static_cast<std::size_t>(zero.stars[i].source)] =
                static_cast<int>(i);
        }
        for (const Star_residual &r : solution.residuals) {
            const Source &s = sources[static_cast<std::size_t>(r.source)];
            const Reference_star &star =
                found.stars[static_cast<std::size_t>(r.star)];
            const int at = scale_of[static_cast<std::size_t>(r.source)];
            const Star_magnitude *m = zero.fitted && at >= 0 ?
                &zero.stars[static_cast<std::size_t>(at)] : nullptr;
            std::fprintf(out, "%.4f %.4f %lld %.4f %.4f %.4f %.4f %.4f %d "
                "%d %d %.3f %.3f %.4f %.4f %d\n", s.x, s.y,
                static_cast<long long>(star.source_id), star.g_mag,
                r.d_ra_arcsec, r.d_dec_arcsec, s.sigma_x, s.sigma_y,
                static_cast<int>(s.flags), static_cast<int>(star.flags),
                r.used ? 1 : 0, s.flux, s.sigma_flux,
                star.bp_mag - star.rp_mag,
                m != nullptr ? m->d_mag : std::nan(""),
                m != nullptr && m->used ? 1 : 0);
        }
        std::fclose(out);
        std::printf("%-22s%s\n", "residuals", residuals_path.c_str());
    }

    if (!frame_path.empty()) {
        // The frame named must be the one the sources came from.
        const Fits_frame frame = read_frame(frame_path, false);
        if (frame.image.width != frame_width ||
            frame.image.height != frame_height) {
            throw std::runtime_error(frame_path + ": is " +
                std::to_string(frame.image.width) + " by " +
                std::to_string(frame.image.height) + " pixels, and "
                "the sources are of a frame " +
                std::to_string(frame_width) + " by " +
                std::to_string(frame_height) + "; nothing written");
        }
        const auto taken = frame.header.text("DATE-OBS");
        const auto source_taken = header.text("DATE-OBS");
        if (source_taken && (!taken || *taken != *source_taken)) {
            throw std::runtime_error(frame_path + ": " +
                (taken ? "was taken at " + *taken :
                std::string("does not say when it was taken")) +
                ", and the sources are of a frame taken at " +
                *source_taken + "; nothing written");
        }
    }
    // Where the sources go as a table: over the table given, or to the
    // file named when a frame was given.
    const std::string table_target = from_frame ? output :
        (write_table ? path : std::string());
    const std::string frame_target = from_frame ?
        (write_table ? path : std::string()) : frame_path;
    if (!table_target.empty() || !frame_target.empty()) {
        std::vector<Card> cards = solution_cards(solution,
            catalog.mpc_name(), request.epoch_year);
        for (const Card &card : zero_point_cards(zero)) {
            cards.push_back(card);
        }
        for (const Card &card : frame_error_cards(errors)) {
            cards.push_back(card);
        }
        // An older solution goes with its brightness scale and its check.
        const auto is_old = [](const std::string &key) {
            return is_solution_key(key) || is_zero_point_key(key) ||
                is_frame_error_key(key);
        };
        char line[160];
        std::snprintf(line, sizeof line, "objectica solve "
            OBJECTICA_VERSION ": plate solution from %d %s stars, "
            "distortion order %d", solution.stars_used,
            catalog.mpc_name().c_str(), solution.order_used);
        if (!table_target.empty()) {
            // The table again, with each source's place on the sky and
            // its magnitude beside what was measured on the frame.
            Header kept;
            for (const Card &card : header.cards()) {
                if (!is_old(card.key)) {
                    kept.add(card);
                }
            }
            std::vector<Card> all = table_cards;
            all.insert(all.end(), cards.begin(), cards.end());
            std::vector<std::string> history = table_history;
            history.push_back(line);
            history.push_back("RA, DEC: ICRS at the frame's date; "
                "SIGMA_RA, SIGMA_DEC: total, arcsec on the sky");
            history.push_back("MAG: at the color OBJZPCOL, as a sunlit "
                "body; a star of another color is");
            history.push_back("off by OBJCTERM for each magnitude of "
                "BP-RP from it");
            Fits_table sky_table = sources_to_table(sources);
            add_sky_columns(sky_table, sky_sources(sources, found.stars,
                solution, zero, errors));
            write_fits_table(table_target, kept, all, history, sky_table);
            std::printf("%-22s%s\n", "written to", table_target.c_str());
        }
        if (!frame_target.empty()) {
            update_fits_header(frame_target, is_old, cards, {line});
            std::printf("%-22s%s\n", "written to", frame_target.c_str());
        }
    }
    return EXIT_SUCCESS;
}

// Prints a frame's star profile: the stars used and why others failed,
// width, elongation, and the shape at the center and the 4 corners.
void
print_psf(const objectica::Psf_field &f)
{
    using namespace objectica;
    std::printf("\n%s profile\n", profile_family_name(f.family).c_str());
    std::printf("  %-20s%d bright and clean, %d tried, %d fitted, %d kept\n",
        "stars", f.eligible, f.tried, f.fitted, f.used);
    // Why the stars that could not be fitted could not.
    int reasons[6] = {0, 0, 0, 0, 0, 0};
    for (const Psf_star &s : f.stars) {
        ++reasons[static_cast<int>(s.fit.failure)];
    }
    const char *label = "not fitted";
    for (int r = 1; r < 6; ++r) {
        if (reasons[r] > 0) {
            std::printf("  %-20s%d: %s\n", label, reasons[r],
                fit_failure_text(static_cast<Fit_failure>(r)));
            label = "";
        }
    }
    if (f.family == Profile_family::Moffat) {
        std::printf("  %-20s%.2f\n", "exponent (beta)", f.beta);
    }
    std::printf("  %-20s%.2f pixels, median; stars scatter %.2f about the "
        "description\n", "width", f.median_fwhm, f.fwhm_scatter);
    if (f.unusable_share > 0.0) {
        std::printf("  %-20sover %.0f%% of the frame the description gives "
            "no shape; a round star of\n  %-20sthe median width stands in "
            "there\n", "warning", 100.0 * f.unusable_share, "");
    }
    std::printf("  %-20s%.3f, median\n", "elongation", f.median_elongation);
    std::printf("  %-20s%.2f, median (1 when model and noise are right)\n",
        "chi2 per pixel", f.median_reduced_chi2);
    std::printf("  %-20sdegree %d in position\n", "description", f.order);
    std::printf("  %-20s%.2f pixels\n", "fits started from", f.fwhm_start);
    const double w = static_cast<double>(f.width - 1);
    const double h = static_cast<double>(f.height - 1);
    const struct {
        const char *name;
        double x;
        double y;
    } places[5] = {{"center", 0.5 * w, 0.5 * h}, {"first corner", 0.0, 0.0},
        {"end of first row", w, 0.0}, {"start of last row", 0.0, h},
        {"last corner", w, h}};
    for (const auto &place : places) {
        const Shape_description d = describe_shape(f.family,
            f.shape_at(place.x, place.y));
        std::printf("  %-20swidth %.2f, elongation %.3f, at %.0f degrees\n",
            place.name, d.fwhm, d.elongation, d.angle_deg);
    }
}

// The frame's star profile: how wide and how round its stars are, and how
// that changes across the field. With `--profile both` the 2 families are
// compared on the same stars.
int
cmd_psf(int argc, char **argv)
{
    std::string dialects_option;
    std::string path;
    std::string mask_path;
    std::string profile = "moffat";
    objectica::Background_options bg_options;
    objectica::Find_options find_options;
    objectica::Psf_options options;
    double saturation = 0.0;
    double gain_option = 0.0;
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        const bool has_value = i + 1 < argc;
        if (arg == "--dialects" && has_value) {
            dialects_option = argv[++i];
        } else if (arg == "--profile" && has_value) {
            profile = argv[++i];
        } else if (arg == "--fwhm" && has_value) {
            options.fwhm_guess = std::atof(argv[++i]);
        } else if (arg == "--snr" && has_value) {
            options.min_snr = std::atof(argv[++i]);
        } else if (arg == "--order" && has_value) {
            options.order = std::atoi(argv[++i]);
        } else if (arg == "--gain" && has_value) {
            gain_option = std::atof(argv[++i]);
        } else if (arg == "--saturation" && has_value) {
            saturation = std::atof(argv[++i]);
        } else if (arg == "--mask" && has_value) {
            mask_path = argv[++i];
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "objectica psf: unknown option '" << arg << "'\n";
            return EXIT_FAILURE;
        } else if (path.empty()) {
            path = arg;
        } else {
            std::cerr << "objectica psf: takes one file\n";
            return EXIT_FAILURE;
        }
    }
    const bool both = profile == "both";
    if (path.empty() || !(options.fwhm_guess > 0.0) ||
        options.order < 0 || options.order > 3 ||
        (profile != "moffat" && profile != "gaussian" && !both)) {
        std::cerr
            << "Usage: objectica psf [--profile moffat|gaussian|both] "
               "[--fwhm <pixels>]\n"
               "           [--snr <n>] [--order 0..3] [--mask <bad pixel "
               "map>]\n"
               "           [--gain <electrons per unit>] "
               "[--saturation <level>]\n"
               "           [--dialects <table>] <file>\n"
               "  --profile   the star profile family; 'both' fits each and "
               "compares them\n"
               "  --fwhm      a first guess of the star width, frame pixels "
               "(default 5.5)\n"
               "  --snr       how far above the noise a star must stand to "
               "be used (50)\n"
               "  --order     degree of the description in position "
               "(default 2)\n"
               "  --gain      electrons per camera unit, if the header "
               "does not say\n";
        return EXIT_FAILURE;
    }

    using namespace objectica;
    const Prepared_frame p = prepare_frame(path, dialects_option, mask_path,
        saturation, bg_options);
    find_options.fwhm = options.fwhm_guess;
    Find_result found =
        find_sources(p.detection, p.background, find_options);
    const double gain = gain_option > 0.0 ? gain_option :
        p.electrons_per_adu.value_or(0.0);
    const Frame_view view = make_frame_view(p.frame.image,
        p.layout ? &*p.layout : nullptr, p.bad.empty() ? nullptr : &p.bad,
        p.saturation ? static_cast<float>(*p.saturation) :
        std::numeric_limits<float>::infinity(), p.detection, p.background,
        gain);

    print_prepared(path, p, bg_options.cell);
    std::printf("%-22s%zu\n", "sources found", found.sources.size());
    if (gain > 0.0) {
        std::printf("%-22s%.4f\n", "electrons per unit", gain);
    } else {
        std::printf("%-22s%s\n", "electrons per unit", "unknown: the "
            "noise of each star's own light is left out; name it with "
            "--gain");
    }

    std::vector<Profile_family> families;
    if (both || profile == "moffat") {
        families.push_back(Profile_family::Moffat);
    }
    if (both || profile == "gaussian") {
        families.push_back(Profile_family::Gaussian);
    }

    // Sources were found with a smoothing matched to the guessed width. If
    // the stars are more than 20% off it, they are found once more with
    // the measured width, and every family then works from that one list.
    options.family = families.front();
    std::vector<Psf_field> fields;
    fields.push_back(measure_psf(view, found.sources, options));
    if (std::fabs(fields[0].median_fwhm / find_options.fwhm - 1.0) > 0.2) {
        std::printf("%-22s%.2f pixels, not the %.2f assumed: sources found "
            "again\n", "star width", fields[0].median_fwhm,
            find_options.fwhm);
        find_options.fwhm = fields[0].median_fwhm;
        options.fwhm_guess = fields[0].median_fwhm;
        found = find_sources(p.detection, p.background, find_options);
        std::printf("%-22s%zu\n", "sources found", found.sources.size());
        fields[0] = measure_psf(view, found.sources, options);
    }
    for (std::size_t i = 1; i < families.size(); ++i) {
        options.family = families[i];
        fields.push_back(measure_psf(view, found.sources, options));
    }
    for (const Psf_field &field : fields) {
        print_psf(field);
    }

    if (fields.size() == 2) {
        // The same stars under both families: how far apart the 2 put each
        // star, against how well either claims to know it.
        std::vector<double> apart;
        std::vector<double> claimed;
        double sum_x = 0.0;
        double sum_y = 0.0;
        // Both families pick their stars from the same list by the same
        // rule, so star i of one is star i of the other.
        const std::size_t n =
            std::min(fields[0].stars.size(), fields[1].stars.size());
        for (std::size_t i = 0; i < n; ++i) {
            const Psf_star &m = fields[0].stars[i];
            const Psf_star &g = fields[1].stars[i];
            if (!m.used || !g.used || m.x != g.x || m.y != g.y) {
                continue;
            }
            apart.push_back(std::hypot(m.fit.x - g.fit.x,
                m.fit.y - g.fit.y));
            claimed.push_back(std::hypot(m.fit.sigma_x, m.fit.sigma_y));
            sum_x += m.fit.x - g.fit.x;
            sum_y += m.fit.y - g.fit.y;
        }
        if (!apart.empty()) {
            const std::size_t mid = apart.size() / 2;
            std::nth_element(apart.begin(),
                apart.begin() + static_cast<long>(mid), apart.end());
            std::nth_element(claimed.begin(),
                claimed.begin() + static_cast<long>(mid), claimed.end());
            std::printf("\nMoffat against Gaussian, %zu stars kept by "
                "both\n", apart.size());
            std::printf("  %-20s%.4f pixels, median\n",
                "positions differ by", apart[mid]);
            std::printf("  %-20s%+.4f in x, %+.4f in y\n",
                "mean difference", sum_x / static_cast<double>(apart.size()),
                sum_y / static_cast<double>(apart.size()));
            std::printf("  %-20s%.4f pixels, median\n",
                "claimed uncertainty", claimed[mid]);
        }
    }
    return EXIT_SUCCESS;
}

// The readable designation with the number in parentheses, as the MPC
// writes it: "(433)" or "2014 HK714".
std::string
readable_designation(const objectica::Orbit_record &record)
{
    const std::string text =
        objectica::unpack_designation(record.packed).value_or(record.packed);
    return record.is_numbered() ? "(" + text + ")" : text;
}

// Reads the MPC's orbit file and prints what it holds; --find shows 1
// object's orbit, --copy reads through a binary copy of the file, --dump
// writes every record as text.
int
cmd_orbits(int argc, char **argv)
{
    using namespace objectica;
    std::string path;
    std::string copy_path;
    std::string dump_path;
    std::vector<std::string> wanted;
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--copy" && i + 1 < argc) {
            copy_path = argv[++i];
        } else if (arg == "--find" && i + 1 < argc) {
            wanted.push_back(argv[++i]);
        } else if (arg == "--dump" && i + 1 < argc) {
            dump_path = argv[++i];
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "objectica orbits: unknown option '" << arg
                      << "'\n";
            return EXIT_FAILURE;
        } else if (path.empty()) {
            path = arg;
        } else {
            std::cerr << "objectica orbits: takes one file\n";
            return EXIT_FAILURE;
        }
    }
    if (path.empty()) {
        std::cerr << "Usage: objectica orbits [--copy <binary copy>] "
                     "[--find <designation>]...\n"
                     "           [--dump <out.txt>] <MPCORB.DAT or .gz>\n";
        return EXIT_FAILURE;
    }

    const auto started = std::chrono::steady_clock::now();
    const Orbit_catalog catalog = copy_path.empty() ?
        read_orbit_file(path) : load_orbit_catalog(path, copy_path);
    const double seconds = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - started).count();

    long numbered = 0;
    long near_earth = 0;
    long numbered_near_earth = 0;
    std::map<double, long> epochs;
    for (const Orbit_record &r : catalog.records) {
        numbered += r.is_numbered() ? 1 : 0;
        near_earth += r.is_near_earth() ? 1 : 0;
        numbered_near_earth += r.is_numbered() && r.is_near_earth() ? 1 : 0;
        ++epochs[r.epoch_jd_tt];
    }
    std::pair<double, long> common(0.0, 0);
    for (const auto &e : epochs) {
        if (e.second > common.second) {
            common = e;
        }
    }
    std::printf("%-22s%s\n", "orbit file", path.c_str());
    std::printf("%-22s%zu (%ld numbered)\n", "orbits",
        catalog.records.size(), numbered);
    std::printf("%-22s%ld (%ld numbered)\n", "near-Earth", near_earth,
        numbered_near_earth);
    std::printf("%-22sJD %.1f TT for %ld; %zu other epoch(s)\n",
        "commonest epoch", common.first, common.second, epochs.size() - 1);
    std::printf("%-22s%ld\n", "lines not understood", catalog.lines_skipped);
    for (const std::string &problem : catalog.problems) {
        std::printf("    %s\n", problem.c_str());
    }
    std::printf("%-22s%s\n", "file's own header",
        catalog.header.empty() ? "none" : "kept");
    std::printf("%-22s%.2f s%s\n", "read in", seconds,
        catalog.from_binary_copy ? " (from the binary copy)" : "");

    const double degrees = 180.0 / 3.14159265358979323846;
    int missing = 0;
    for (const std::string &text : wanted) {
        const std::optional<std::string> packed = pack_designation(text);
        const Orbit_record *r =
            packed ? find_orbit(catalog, *packed) : nullptr;
        if (r == nullptr) {
            std::printf("\n%s: %s\n", text.c_str(), packed ?
                "not in this file" : "not a designation Objectica knows");
            ++missing;
            continue;
        }
        std::printf("\n%s  [%s]%s\n", readable_designation(*r).c_str(),
            r->packed, r->is_near_earth() ? "  near-Earth" : "");
        std::printf("  %-20sJD %.1f TT\n", "epoch", r->epoch_jd_tt);
        std::printf("  %-20s%.7f au\n", "semimajor axis",
            r->semimajor_axis_au);
        std::printf("  %-20s%.7f\n", "eccentricity", r->eccentricity);
        std::printf("  %-20s%.5f deg\n", "inclination",
            r->inclination * degrees);
        std::printf("  %-20s%.5f deg\n", "ascending node",
            r->ascending_node * degrees);
        std::printf("  %-20s%.5f deg\n", "arg. of perihelion",
            r->arg_perihelion * degrees);
        std::printf("  %-20s%.5f deg\n", "mean anomaly",
            r->mean_anomaly * degrees);
        std::printf("  %-20s%.8f deg/day\n", "mean motion",
            r->mean_motion * degrees);
        std::printf("  %-20sH %.2f, G %.2f\n", "brightness", r->h, r->g);
        std::printf("  %-20s%d over %d opposition(s), last %d\n",
            "observations", r->observations, r->oppositions,
            r->last_observation);
        std::printf("  %-20s%c, flags %04X\n", "uncertainty U",
            r->uncertainty, r->flags);
    }

    if (!dump_path.empty()) {
        std::FILE *out = std::fopen(dump_path.c_str(), "w");
        if (out == nullptr) {
            std::cerr << "objectica orbits: cannot write " << dump_path
                      << "\n";
            return EXIT_FAILURE;
        }
        for (const Orbit_record &r : catalog.records) {
            std::fprintf(out, "%s %.1f %.5f %.5f %.5f %.5f %.7f %.8f %.7f "
                "%.2f %.2f %d %d %d %04X %c\n", r.packed, r.epoch_jd_tt,
                r.mean_anomaly * degrees, r.arg_perihelion * degrees,
                r.ascending_node * degrees, r.inclination * degrees,
                r.eccentricity, r.mean_motion * degrees,
                r.semimajor_axis_au, r.h, r.g, r.observations,
                r.oppositions, r.last_observation, r.flags,
                r.uncertainty == ' ' ? '_' : r.uncertainty);
        }
        std::fclose(out);
        std::printf("\n%-22s%s\n", "every record written", dump_path.c_str());
    }
    return missing == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

// Where the orbit file is: the option, then $OBJECTICA_ORBITS, then the
// data folder's copy if 'objectica data fetch orbits' put one there. Empty
// when there is none. `from_data` says the last of these was taken.
std::string
find_orbit_file(const std::string &from_option, const std::string &data_dir,
    bool &from_data)
{
    from_data = false;
    if (!from_option.empty()) {
        return from_option;
    }
    const char *env = std::getenv("OBJECTICA_ORBITS");
    if (env != nullptr && *env != '\0') {
        return env;
    }
    const std::string held = objectica::data_path(data_dir, "MPCORB.DAT.gz");
    if (readable(held)) {
        from_data = true;
        return held;
    }
    return "";
}

// A byte count as KB under 1 MB and as MB above, in powers of 1000 with 1
// decimal; "-" for a negative count.
std::string
megabytes(long long bytes)
{
    char text[32];
    if (bytes < 0) {
        return "-";
    }
    if (bytes < 1000000) {
        std::snprintf(text, sizeof text, "%.1f KB", bytes / 1000.0);
    } else {
        std::snprintf(text, sizeof text, "%.1f MB", bytes / 1000000.0);
    }
    return text;
}

// The word printed for a data file's state.
const char *
file_state_name(objectica::File_state state)
{
    switch (state) {
    case objectica::File_state::Missing:
        return "missing";
    case objectica::File_state::Partial:
        return "unfinished";
    case objectica::File_state::Installed:
        return "installed";
    case objectica::File_state::Changed:
        return "CHANGED";
    case objectica::File_state::Unrecorded:
        return "unrecorded";
    }
    return "";
}

// The contact address for JPL: $OBJECTICA_JPL_CONTACT, then the
// observatory file's. It is never printed.
std::string
jpl_contact_from(const objectica::Observatory &obs)
{
    const char *env = std::getenv("OBJECTICA_JPL_CONTACT");
    if (env != nullptr && *env != '\0') {
        return env;
    }
    return obs.data.jpl_contact;
}

// Where the MPC's lists of valid ADES values are: the command line, the
// installed copy, then the copy in the source tree.
std::string
find_ades_values(const std::string &from_option)
{
    if (!from_option.empty()) {
        return from_option;
    }
    const char *candidates[] = {OBJ_INSTALL_DATA_DIR "/ades_values.json",
                                OBJ_SOURCE_CONFIG_DIR "/ades_values.json"};
    for (const char *path : candidates) {
        if (readable(path)) {
            return path;
        }
    }
    return candidates[0];
}

// The whole file as bytes. Throws std::runtime_error when it cannot be
// opened.
std::string
read_whole_file(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error(path + ": cannot be read");
    }
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

// The MPC's lists of valid values: the shipped ones, with the lists
// fetched from the MPC's API in their place where the data folder holds
// them.
objectica::Ades_values
values_with_fetched_lists(const std::string &values_option,
    const std::string &dir)
{
    using namespace objectica;
    Ades_values values = load_ades_values(find_ades_values(values_option));
    std::string texts[3];
    const char *k_names[] = {"mag-band.json", "catalog-codes.json",
        "obscodes.json"};
    std::string newest;
    for (int k = 0; k < 3; ++k) {
        const std::string path = data_path(dir, k_names[k]);
        if (readable(path)) {
            texts[k] = read_whole_file(path);
            const File_status status =
                file_status(dir, {k_names[k], "", "", ""});
            newest = std::max(newest, status.fetched.substr(0,
                std::min<std::size_t>(10, status.fetched.size())));
        }
    }
    if (!texts[0].empty() || !texts[1].empty() || !texts[2].empty()) {
        take_mpc_lists(values, texts[0], texts[1], texts[2]);
        if (!newest.empty()) {
            values.generated = newest + " (fetched from its API)";
        }
    }
    return values;
}

// Both layers of checking, printed. Returns how many errors there were.
// An empty schema path means layer 1 is not run.
long
print_ades_checks(const objectica::Ades_file &file,
    const std::string &xml_text, const std::string &schema_path,
    const objectica::Ades_values &values,
    const std::vector<objectica::Ades_finding> &extra)
{
    using namespace objectica;
    long errors = 0;
    if (schema_path.empty()) {
        std::printf("%-22snot checked\n", "the MPC's schema");
    } else {
        const std::vector<std::string> refused =
            check_ades_schema(xml_text, schema_path);
        std::printf("%-22s%s\n", "the MPC's schema", refused.empty() ?
            "passed" : "REFUSED");
        for (const std::string &line : refused) {
            std::printf("  error    %s\n", line.c_str());
        }
        errors += static_cast<long>(refused.size());
    }
    std::vector<Ades_finding> findings = check_ades_rules(file, values);
    findings.insert(findings.end(), extra.begin(), extra.end());
    long warnings = 0;
    long broken = 0;
    for (const Ades_finding &f : findings) {
        broken += f.error ? 1 : 0;
        warnings += f.error ? 0 : 1;
    }
    errors += broken;
    std::printf("%-22s%s, against the MPC's lists of %s\n",
        "the MPC's other rules", broken > 0 ? "BROKEN" :
        warnings > 0 ? "passed with warnings" : "passed",
        values.generated.c_str());
    for (const Ades_finding &f : findings) {
        std::printf("  %-8s %s\n", f.error ? "error" : "warning",
            f.text.c_str());
    }
    return errors;
}

// Writes the positions of KNOWN tables as an ADES report, <name>.xml and
// <name>.psv, when both layers of checking pass (or with --draft), or
// checks an existing ADES file with --check. Nothing is sent.
int
cmd_report(int argc, char **argv)
{
    using namespace objectica;
    std::vector<std::string> paths;
    std::string output;
    std::string check_path;
    std::string schema_option;
    std::string values_option;
    std::string observatory_option;
    bool no_schema = false;
    bool application = false;
    bool draft = false;
    Report_options options;
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        const bool has_value = i + 1 < argc;
        if (arg == "-h" || arg == "--help") {
            std::cout <<
                "Usage: objectica report <known.fits>... -o <name>\n"
                "       objectica report --check <file.xml | file.psv>\n\n"
                "Write the positions that 'objectica known --measure -o' "
                "recorded as a\nreport for the Minor Planet Center in ADES "
                "form, <name>.xml and <name>.psv,\nand check it twice: "
                "against the MPC's schema and against the MPC's rules\n"
                "that the schema cannot express. Nothing is written unless "
                "both pass, and\nnothing is ever sent. --check does the "
                "same checking on a file that exists.\n\n"
                "  --application     the report is for an observatory code "
                "application;\n"
                "                    its extra rules are checked too\n"
                "  --per-night <n>   at most this many positions an object "
                "a night\n"
                "                    (5; 0 for all)\n"
                "  --suspect-times   include positions whose frame times "
                "are marked suspect\n"
                "  --star-fits       include positions of trailed images "
                "that were fitted\n"
                "                    as stars (measured without 'known "
                "--frames'); their\n"
                "                    uncertainty along the motion is "
                "understated\n"
                "  --schema <xsd>    the MPC's schema, when not in the data "
                "folder\n"
                "                    ('objectica data fetch ades' puts it "
                "there)\n"
                "  --no-schema       check the rules only; the result is "
                "not called valid\n"
                "  --draft           write the files even when a check "
                "fails\n"
                "  --values <json>   the MPC's lists of valid values\n"
                "  --observatory <file>\n";
            return EXIT_SUCCESS;
        }
        if (arg == "-o" && has_value) {
            output = argv[++i];
        } else if (arg == "--check" && has_value) {
            check_path = argv[++i];
        } else if (arg == "--schema" && has_value) {
            schema_option = argv[++i];
        } else if (arg == "--values" && has_value) {
            values_option = argv[++i];
        } else if (arg == "--observatory" && has_value) {
            observatory_option = argv[++i];
        } else if (arg == "--per-night" && has_value) {
            unsigned count = 0;
            const std::string text = argv[++i];
            if (text != "0" && !parse_thread_count(text, count)) {
                std::cerr << "objectica report: --per-night takes a whole "
                             "number, 0 for no limit\n";
                return EXIT_FAILURE;
            }
            options.most_per_night = static_cast<int>(count);
        } else if (arg == "--no-schema") {
            no_schema = true;
        } else if (arg == "--application") {
            application = true;
        } else if (arg == "--draft") {
            draft = true;
        } else if (arg == "--suspect-times") {
            options.suspect_times = true;
        } else if (arg == "--star-fits") {
            options.star_fits = true;
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "objectica report: unknown option '" << arg
                      << "'\n";
            return EXIT_FAILURE;
        } else {
            paths.push_back(arg);
        }
    }
    if (check_path.empty() == (paths.empty() || output.empty()) ||
        (!check_path.empty() && !paths.empty())) {
        std::cerr << "objectica report: give KNOWN tables and -o <name>, "
                     "or --check <file>; see 'objectica report --help'\n";
        return EXIT_FAILURE;
    }
    if (options.most_per_night > 0 &&
        options.most_per_night < options.least_per_night) {
        std::cerr << "objectica report: --per-night under "
                  << options.least_per_night << " would leave every object "
                     "with too few positions\n";
        return EXIT_FAILURE;
    }

    Observatory obs;
    const std::string obs_path = find_observatory(observatory_option);
    if (!obs_path.empty()) {
        obs = load_observatory(obs_path);
    }
    const Ades_values values = values_with_fetched_lists(values_option,
        find_data_dir("", obs.data.dir));
    std::string schema_path;
    if (!no_schema) {
        schema_path = !schema_option.empty() ? schema_option :
            data_path(find_data_dir("", obs.data.dir), "submit.xsd");
        if (!readable(schema_path)) {
            std::cerr << "objectica report: the MPC's schema is not at "
                      << schema_path << "\nfetch it with 'objectica data "
                         "fetch ades', name it with --schema, or check the "
                         "rules alone with --no-schema\n";
            return EXIT_FAILURE;
        }
    }

    if (!check_path.empty()) {
        const std::string text = read_whole_file(check_path);
        const bool is_xml = text.find("<ades") != std::string::npos;
        Ades_file file;
        try {
            file = is_xml ? read_ades_xml(text) : read_ades_psv(text);
        } catch (const std::runtime_error &e) {
            std::cerr << "objectica report: " << check_path << ": "
                      << e.what() << "\n";
            return EXIT_FAILURE;
        }
        long records = 0;
        for (const Ades_block &block : file.blocks) {
            records += static_cast<long>(block.records.size());
        }
        std::printf("%-22s%s (%s, version %s)\n", "file",
            check_path.c_str(), is_xml ? "XML" : "PSV, checked as the XML "
            "it stands for", file.version.c_str());
        std::printf("%-22s%ld in %zu %s\n", "observations", records,
            file.blocks.size(), file.blocks.size() == 1 ? "block" :
            "blocks");
        const long errors = print_ades_checks(file, is_xml ? text :
            write_ades_xml(file), schema_path, values, {});
        std::printf("%-22s%s\n", "result", errors > 0 ? "NOT VALID" :
            no_schema ? "the rules hold; the schema was not checked" :
            "valid");
        return errors > 0 ? EXIT_FAILURE : EXIT_SUCCESS;
    }

    std::vector<Report_position> positions;
    for (const std::string &path : paths) {
        Header header;
        const Fits_table table = read_fits_table(path, "KNOWN", header);
        const std::vector<Report_position> some =
            positions_from_known(table, path);
        positions.insert(positions.end(), some.begin(), some.end());
    }
    const std::size_t offered = positions.size();
    const Report_selection chosen =
        select_positions(std::move(positions), options);
    std::printf("%-22s%zu found and kept in %zu %s, on %ld %s\n",
        "positions offered", offered, paths.size(), paths.size() == 1 ?
        "table" : "tables", chosen.nights, chosen.nights == 1 ? "night" :
        "nights");
    for (const std::string &note : chosen.notes) {
        std::printf("  %s\n", note.c_str());
    }
    if (chosen.kept.empty()) {
        std::cerr << "objectica report: no position is left to report\n";
        return EXIT_FAILURE;
    }
    const Ades_file file = build_ades(chosen.kept, obs, options,
        application, "Objectica " OBJECTICA_VERSION);
    const std::string xml = write_ades_xml(file);
    const std::string psv = write_ades_psv(file);

    // What goes in, object by object.
    std::printf("\n%-13s %-6s %-5s %-23s %-23s %s\n", "object", "night",
        "count", "first (UTC)", "last (UTC)", "magnitudes");
    std::size_t from = 0;
    long objects = 0;
    while (from < chosen.kept.size()) {
        std::size_t to = from;
        long magnitudes = 0;
        while (to < chosen.kept.size() &&
            chosen.kept[to].packed == chosen.kept[from].packed &&
            chosen.kept[to].night == chosen.kept[from].night) {
            magnitudes += std::isfinite(chosen.kept[to].mag) ? 1 : 0;
            ++to;
        }
        objects += from == 0 ||
            chosen.kept[from].packed != chosen.kept[from - 1].packed;
        std::printf("%-13s %-6d %-5zu %-23s %-23s %ld\n",
            unpack_designation(chosen.kept[from].packed)
            .value_or(chosen.kept[from].packed).c_str(),
            chosen.kept[from].night + 1, to - from,
            format_utc(chosen.kept[from].when, 2).c_str(),
            format_utc(chosen.kept[to - 1].when, 2).c_str(), magnitudes);
        from = to;
    }
    std::printf("\n%-22s%zu of %ld %s, as observatory code %s\n",
        "positions reported", chosen.kept.size(), objects, objects == 1 ?
        "object" : "objects", file.blocks.front().group("observatory")
        ->child("mpcCode")->c_str());
    std::vector<Ades_finding> extra;
    if (application) {
        std::vector<Application_object> progress;
        extra = check_application(file, chosen.kept, &progress);
        std::printf("%-22schecked as an observatory code application\n",
            "kind");
        // Where each object stands, which is what the next night is
        // planned from.
        long qualify = 0;
        long need = 0;
        for (const Application_object &o : progress) {
            qualify += o.qualifies ? 1 : 0;
            need += o.needs_a_night ? 1 : 0;
        }
        std::printf("%-22s%ld of the 10 objects needed qualify; %ld more "
            "have 1 good night and need a second\n", "application",
            qualify, need);
        std::printf("\n%-13s %-5s %-5s %-10s %s\n", "object", "NEA", "V",
            "positions", "stands");
        for (const Application_object &o : progress) {
            std::string counts;
            for (const long n : o.positions) {
                counts += (counts.empty() ? "" : "+") + std::to_string(n);
            }
            char v[16] = "?";
            if (std::isfinite(o.predicted_v)) {
                std::snprintf(v, sizeof v, "%.1f", o.predicted_v);
            }
            std::printf("%-13s %-5s %-5s %-10s %s\n",
                unpack_designation(o.packed).value_or(o.packed).c_str(),
                o.near_earth ? "yes" : "no", v, counts.c_str(),
                o.qualifies ? "qualifies" : o.needs_a_night ?
                "needs a second night" : "does not qualify; see below");
        }
        std::printf("positions: how many are reported on each night the "
            "object has any\n");
        if (need > 0) {
            // What the next night is planned from.
            std::string names;
            for (const Application_object &o : progress) {
                if (o.needs_a_night) {
                    names += (names.empty() ? "" : ",") +
                        unpack_designation(o.packed).value_or(o.packed);
                }
            }
            std::printf("for their second night: objectica targets --date "
                "<night> --only %s\n", names.c_str());
        }
        std::printf("\n");
    }
    // The PSV is checked as the MPC checks it: read back and turned into
    // XML.
    const Ades_file from_psv = read_ades_psv(psv);
    if (write_ades_xml(from_psv) != xml) {
        std::cerr << "objectica report: the PSV does not read back as the "
                     "same report as the XML; this is a fault in "
                     "Objectica\n";
        return EXIT_FAILURE;
    }
    long errors = print_ades_checks(file, xml, schema_path, values, {});
    if (application) {
        // The application's own rules, apart from the MPC's rules for
        // any report.
        long broken = 0;
        for (const Ades_finding &f : extra) {
            broken += f.error ? 1 : 0;
        }
        std::printf("%-22s%s\n", "application rules", broken > 0 ?
            "BROKEN" : extra.empty() ? "passed" : "passed with warnings");
        for (const Ades_finding &f : extra) {
            std::printf("  %-8s %s\n", f.error ? "error" : "warning",
                f.text.c_str());
        }
        errors += broken;
    }
    const bool valid = errors == 0 && !no_schema;
    std::printf("%-22s%s\n", "result", errors > 0 ? "NOT VALID" :
        no_schema ? "the rules hold; the schema was not checked" : "valid");
    if (errors > 0 && !draft) {
        std::printf("%-22snothing; --draft writes the files as they "
            "stand\n", "written");
        return EXIT_FAILURE;
    }
    const std::string stem = output + (valid ? "" : ".draft");
    for (const auto &item : {std::make_pair(stem + ".xml", &xml),
        std::make_pair(stem + ".psv", &psv)}) {
        std::ofstream out(item.first, std::ios::binary);
        out << *item.second;
        if (!out) {
            std::cerr << "objectica report: cannot write " << item.first
                      << "\n";
            return EXIT_FAILURE;
        }
    }
    std::printf("%-22s%s.xml and %s.psv%s\n", "written", stem.c_str(),
        stem.c_str(), valid ? "" : errors > 0 ? " (drafts; NOT VALID)" :
        " (drafts; the schema was not checked)");
    std::printf("%-22snothing; 'objectica submit' posts a report to the MPC's "
        "test endpoint\n", "sent");
    return errors > 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}

// The objects a site can observe on a night: numbered near-Earth asteroids
// of a wanted brightness that stand high enough for long enough in the
// dark hours. The first use is choosing targets for an observatory code
// application.
int
cmd_targets(int argc, char **argv)
{
    using namespace objectica;
    std::string date;
    std::string site_name;
    std::string orbits_option;
    std::string observatory_option;
    std::string output;
    double sun_limit = -12.0;
    double moon_limit = 30.0;       // degrees kept from the Moon while up
    double seeing = 3.0;            // arcseconds, for the exposure
    double trail_widths = 1.0;
    bool screen_only = false;
    Plan_options options;
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        const bool has_value = i + 1 < argc;
        if (arg == "-h" || arg == "--help") {
            std::cout <<
                "Usage: objectica targets --date <YYYY-MM-DD> [options]\n\n"
                "Lists the numbered near-Earth asteroids a site can observe "
                "on the night that\nbegins on that date: those of V 16 to "
                "18 that stand 30 degrees or more above\nthe horizon for "
                "an hour or more while the Sun is 12 degrees or more "
                "below it.\nWith JPL's files installed, places are refined "
                "by integrating each orbit,\nand an object within 30 "
                "degrees of the Moon while the Moon is up is left out.\n"
                "The horizon's obstructions and how crowded a field is "
                "are not considered.\nexp is the longest exposure in "
                "which the object trails no more than 1 star\nwidth.\n\n"
                "  --site <name>       a site of the observatory file, "
                "when it has several\n"
                "  --faintest <V>      faintest predicted V (18)\n"
                "  --brightest <V>     brightest (16, the limit of a code "
                "application)\n"
                "  --altitude <deg>    least altitude (30)\n"
                "  --hours <h>         least time above it in the dark "
                "(1)\n"
                "  --sun <deg>         the Sun's altitude below which it "
                "is dark (-12)\n"
                "  --moon <deg>        least angle from the Moon while it "
                "is up (30; 0 for\n"
                "                      none)\n"
                "  --seeing <arcsec>   the stars' width, for the exposure "
                "(3)\n"
                "  --trail <widths>    the trail allowed, in star widths "
                "(1)\n"
                "  --only <list>       only these objects, as 433,1036; the "
                "other limits\n"
                "                      still apply\n"
                "  --all-orbits        not only near-Earth asteroids\n"
                "  --unnumbered        not only numbered objects\n"
                "  --screen            screening places only; integrate "
                "nothing\n"
                "  --orbits <file>     the MPC's orbit file, when not in "
                "the data folder\n"
                "  -o <file>           write the list as tab-separated "
                "text\n"
                "  --observatory <file>\n";
            return EXIT_SUCCESS;
        }
        if (arg == "--date" && has_value) {
            date = argv[++i];
        } else if (arg == "--site" && has_value) {
            site_name = argv[++i];
        } else if (arg == "--faintest" && has_value) {
            options.faintest_v = std::atof(argv[++i]);
        } else if (arg == "--brightest" && has_value) {
            options.brightest_v = std::atof(argv[++i]);
        } else if (arg == "--altitude" && has_value) {
            options.least_altitude_deg = std::atof(argv[++i]);
        } else if (arg == "--hours" && has_value) {
            options.least_hours = std::atof(argv[++i]);
        } else if (arg == "--sun" && has_value) {
            sun_limit = std::atof(argv[++i]);
        } else if (arg == "--moon" && has_value) {
            moon_limit = std::atof(argv[++i]);
        } else if (arg == "--seeing" && has_value) {
            seeing = std::atof(argv[++i]);
        } else if (arg == "--trail" && has_value) {
            trail_widths = std::atof(argv[++i]);
        } else if (arg == "--only" && has_value) {
            // Designations between commas, in any form the MPC writes.
            std::istringstream names(argv[++i]);
            std::string name;
            while (std::getline(names, name, ',')) {
                const auto packed = pack_designation(name);
                if (!packed) {
                    std::cerr << "objectica targets: '" << name << "' is "
                                 "not a designation of a minor planet\n";
                    return EXIT_FAILURE;
                }
                options.only.push_back(*packed);
            }
        } else if (arg == "--all-orbits") {
            options.near_earth_only = false;
        } else if (arg == "--unnumbered") {
            options.numbered_only = false;
        } else if (arg == "--screen") {
            screen_only = true;
        } else if (arg == "--orbits" && has_value) {
            orbits_option = argv[++i];
        } else if (arg == "--observatory" && has_value) {
            observatory_option = argv[++i];
        } else if (arg == "-o" && has_value) {
            output = argv[++i];
        } else {
            std::cerr << "objectica targets: unknown argument '" << arg
                      << "'; see 'objectica targets --help'\n";
            return EXIT_FAILURE;
        }
    }
    int year = 0;
    int month = 0;
    int day = 0;
    if (date.size() != 10 || std::sscanf(date.c_str(), "%4d-%2d-%2d", &year,
        &month, &day) != 3 || !parse_utc(date + "T12:00:00")) {
        std::cerr << "objectica targets: give the night as --date "
                     "YYYY-MM-DD, the date its evening falls on\n";
        return EXIT_FAILURE;
    }
    if (!(options.faintest_v > options.brightest_v) ||
        !(options.least_altitude_deg >= 0.0) ||
        !(options.least_altitude_deg < 90.0) ||
        !(options.least_hours >= 0.0) || !(sun_limit < 0.0) ||
        !(sun_limit > -60.0) || !(moon_limit >= 0.0) ||
        !(moon_limit < 180.0) || !(seeing > 0.0) || !(trail_widths > 0.0)) {
        std::cerr << "objectica targets: the faintest magnitude must be "
                     "above the brightest, the altitude from 0 to under "
                     "90, the hours not negative, the Sun's limit below "
                     "0, the Moon's angle from 0 to under 180, and the "
                     "seeing and the trail above 0\n";
        return EXIT_FAILURE;
    }
    Observatory obs;
    const std::string obs_path = find_observatory(observatory_option);
    if (!obs_path.empty()) {
        obs = load_observatory(obs_path);
    }
    const Site *where = nullptr;
    if (!site_name.empty()) {
        where = find_site(obs, site_name);
    } else if (obs.sites.size() == 1) {
        where = &obs.sites.front();
    }
    if (where == nullptr) {
        std::cerr << "objectica targets: "
                  << (site_name.empty() ? "the observatory file has " +
                      std::to_string(obs.sites.size()) + " sites; name 1 "
                      "with --site" : "no site '" + site_name + "' in the "
                      "observatory file") << "\n";
        return EXIT_FAILURE;
    }
    Geodetic site;
    site.east_longitude = where->longitude_deg * k_pi / 180.0;
    site.latitude = where->latitude_deg * k_pi / 180.0;
    site.height_m = where->elevation_m;

    const std::string data_dir = find_data_dir("", obs.data.dir);
    bool orbits_from_data = false;
    const std::string orbit_path =
        find_orbit_file(orbits_option, data_dir, orbits_from_data);
    if (orbit_path.empty()) {
        std::cerr << "objectica targets: no orbit file; fetch it with "
                     "'objectica data fetch orbits' or name it with "
                     "--orbits\n";
        return EXIT_FAILURE;
    }
    const Leap_table leap = best_leap_table(data_dir);
    const Utc_time noon = local_noon(site, year, month, day);
    const Dark_hours dark = dark_hours(site, noon, sun_limit, leap);
    std::printf("%-22s%s, at site %s\n", "night of", date.c_str(),
        where->name.c_str());
    if (!dark.any) {
        std::printf("%-22snone: the Sun does not get %.0f degrees below "
            "the horizon\n", "dark hours", -sun_limit);
        return EXIT_SUCCESS;
    }
    std::printf("%-22s%s to %s UTC, %.1f hours with the Sun %.0f degrees "
        "or more down\n", "dark hours", format_utc(dark.start, 0).c_str(),
        format_utc(dark.end, 0).c_str(), dark.hours, -sun_limit);

    const Orbit_catalog catalog = orbits_from_data ?
        load_orbit_catalog(orbit_path, orbit_path + ".objorb") :
        read_orbit_file(orbit_path);
    long pool = 0;
    for (const Orbit_record &r : catalog.records) {
        pool += (!options.near_earth_only || r.is_near_earth()) &&
            (!options.numbered_only || r.is_numbered()) ? 1 : 0;
    }
    const std::vector<Target> targets =
        plan_targets(catalog, site, dark, options, leap);
    if (!options.only.empty()) {
        std::printf("%-22s%zu named with --only\n", "considered",
            options.only.size());
    }
    std::printf("%-22s%ld %s%s in the orbit file; %zu of V %.1f to %.1f "
        "stand %.0f degrees up for %.1f h or more\n", "objects", pool,
        options.numbered_only ? "numbered " : "",
        options.near_earth_only ? "near-Earth asteroids" : "minor planets",
        targets.size(), options.brightest_v, options.faintest_v,
        options.least_altitude_deg, options.least_hours);

    // The places refined by integration, where that is possible.
    struct Refined {
        Sky_prediction at;
        double rate = std::nan("");
        double pa = std::nan("");
        bool done = false;
        // The Moon when the object stands highest: its angle from the
        // object and its altitude. Not-a-number without JPL's files.
        double moon_angle = std::nan("");
        double moon_altitude = std::nan("");
        bool by_the_moon = false;   // left out for it
    };
    std::vector<Refined> refined(targets.size());
    bool have_moon = false;
    long by_the_moon = 0;
    std::string places = "screening places (two-body motion): good to "
        "arcminutes, and to no better than a degree for an object passing "
        "close";
    const std::string planets = data_path(data_dir, "de440.bsp");
    const std::string asteroids = data_path(data_dir, "sb441-n16.bsp");
    if (!screen_only && assist_built_in() &&
        std::filesystem::exists(planets) &&
        std::filesystem::exists(asteroids)) {
        const std::unique_ptr<Ephemeris> jpl =
            open_assist_ephemeris(planets, asteroids);
        const Earth_orientation rotation;
        long done = 0;
        // The Moon over the dark hours, by the half hour.
        {
            double up_hours = 0.0;
            const Moon_at middle = moon_from(*jpl, site,
                add_seconds(dark.start, 1800.0 * dark.hours), leap);
            for (double h = 0.25; h < dark.hours; h += 0.5) {
                up_hours += moon_from(*jpl, site, add_seconds(dark.start,
                    3600.0 * h), leap).altitude_deg > 0.0 ? 0.5 : 0.0;
            }
            std::printf("%-22s%.0f%% lit, above the horizon for %.1f of "
                "the %.1f dark hours\n", "Moon", 100.0 * middle.lit,
                std::min(up_hours, dark.hours), dark.hours);
        }
        have_moon = true;
        for (std::size_t i = 0; i < targets.size(); ++i) {
            const Orbit_record &record = catalog.records[
                static_cast<std::size_t>(targets[i].index)];
            try {
                const Precise_observer now = precise_observer(*jpl,
                    targets[i].best, &site, leap, rotation);
                const Precise_observer then = precise_observer(*jpl,
                    add_seconds(targets[i].best, 600.0), &site, leap,
                    rotation);
                const Orbit_start start =
                    orbit_start(*jpl, elements_of(record));
                Orbit_start arrived;
                refined[i].at = predict_precise(*jpl, start, now, record.h,
                    record.g, &arrived);
                const Sky_prediction next = predict_precise(*jpl, arrived,
                    then, record.h, record.g);
                sky_motion(refined[i].at, next, 10.0, refined[i].rate,
                    refined[i].pa);
                refined[i].done = true;
                ++done;
            } catch (const std::exception &) {
                // An orbit the integration cannot follow keeps its
                // screening place.
            }
            const Sky_prediction &place = refined[i].done ? refined[i].at :
                targets[i].at;
            const Moon_at moon =
                moon_from(*jpl, site, targets[i].best, leap);
            refined[i].moon_angle = sky_separation_deg(place.ra_deg,
                place.dec_deg, moon.ra_deg, moon.dec_deg);
            refined[i].moon_altitude = moon.altitude_deg;
            refined[i].by_the_moon = moon.altitude_deg > 0.0 &&
                refined[i].moon_angle < moon_limit;
            by_the_moon += refined[i].by_the_moon ? 1 : 0;
        }
        places = std::to_string(done) + " of " +
            std::to_string(targets.size()) + " places from integrated "
            "orbits (" + jpl->description() + "); the rest are screening "
            "places";
    } else if (!screen_only) {
        places += "; with JPL's files installed ('objectica data fetch "
            "jpl') they are refined";
    }
    std::printf("%-22s%s\n", "places", places.c_str());
    if (!have_moon) {
        std::printf("%-22snot considered: its place comes from JPL's "
            "files\n", "Moon");
    } else if (by_the_moon > 0) {
        std::printf("%-22s%ld of the %zu left out: within %.0f degrees of "
            "the Moon while it is up\n", "", by_the_moon, targets.size(),
            moon_limit);
    }
    if (static_cast<long>(targets.size()) == by_the_moon) {
        return EXIT_SUCCESS;
    }
    std::FILE *file = nullptr;
    if (!output.empty()) {
        file = std::fopen(output.c_str(), "w");
        if (file == nullptr) {
            std::cerr << "objectica targets: cannot write " << output
                      << "\n";
            return EXIT_FAILURE;
        }
        std::fprintf(file, "packed\tname\tV\tbest_utc\taltitude_deg\t"
            "hours_up\tra_deg\tdec_deg\trate_arcsec_per_min\tpa_deg\t"
            "delta_au\tU\texposure_s\tmoon_angle_deg\tmoon_altitude_deg\t"
            "place\n");
    }
    std::printf("\n%-10s %5s  %-19s %4s %5s %10s %10s %7s %4s %5s %5s %7s "
        "%1s\n", "object", "V", "best (UTC)", "alt", "hours", "RA", "Dec",
        "\"/min", "PA", "exp", "moon", "au", "U");
    for (std::size_t i = 0; i < targets.size(); ++i) {
        const Target &t = targets[i];
        if (refined[i].by_the_moon) {
            continue;
        }
        const Orbit_record &record =
            catalog.records[static_cast<std::size_t>(t.index)];
        const Sky_prediction &at = refined[i].done ? refined[i].at : t.at;
        const double rate = refined[i].done ? refined[i].rate :
            t.rate_arcsec_per_min;
        const double pa = refined[i].done ? refined[i].pa : t.pa_deg;
        // The longest exposure that trails the object 1 star width (or
        // what was asked), in whole seconds; "-" for 1 over a quarter
        // hour, which no single frame here would be.
        const double exposure =
            exposure_for_trail(rate, seeing, trail_widths);
        char exposure_text[16];
        if (exposure < 900.0) {
            std::snprintf(exposure_text, sizeof exposure_text, "%.0f",
                std::max(1.0, std::floor(exposure)));
        } else {
            std::snprintf(exposure_text, sizeof exposure_text, "-");
        }
        // The Moon's angle from the object; "down" when it is below the
        // horizon and its angle does not matter.
        char moon_text[16] = "";
        if (std::isfinite(refined[i].moon_angle)) {
            if (refined[i].moon_altitude > 0.0) {
                std::snprintf(moon_text, sizeof moon_text, "%.0f",
                    refined[i].moon_angle);
            } else {
                std::snprintf(moon_text, sizeof moon_text, "down");
            }
        }
        std::printf("%-10s %5.1f  %-19s %4.0f %5.1f %10.4f %+10.4f %7.2f "
            "%4.0f %5s %5s %7.3f %c%s\n",
            readable_designation(record).c_str(),
            at.v_mag, format_utc(t.best, 0).c_str(), t.altitude_deg,
            t.hours, at.ra_deg, at.dec_deg, rate, pa, exposure_text,
            moon_text, at.delta_au,
            record.uncertainty == '\0' ? ' ' : record.uncertainty,
            refined[i].done ? "" : "  screening place");
        if (file != nullptr) {
            std::fprintf(file, "%s\t%s\t%.2f\t%s\t%.1f\t%.2f\t%.5f\t%.5f\t"
                "%.3f\t%.1f\t%.4f\t%c\t%.0f\t%.1f\t%.1f\t%s\n",
                record.packed,
                readable_designation(record).c_str(), at.v_mag,
                format_utc(t.best, 0).c_str(), t.altitude_deg, t.hours,
                at.ra_deg, at.dec_deg, rate, pa, at.delta_au,
                record.uncertainty == '\0' ? ' ' : record.uncertainty,
                exposure, refined[i].moon_angle, refined[i].moon_altitude,
                refined[i].done ? "integrated" : "screening");
        }
    }
    std::printf("\nbest: when the object stands highest in the dark hours; "
        "alt: its altitude then,\nwith no refraction; hours: time above "
        "%.0f degrees in the dark; RA, Dec, the rate\nand its position "
        "angle are for that time, from the site; exp: the longest\n"
        "exposure, seconds, that trails the object %.3g star width%s of "
        "%.3g arcseconds\n('-' for a quarter hour or more); moon: its "
        "angle from the object, degrees, or\n'down'; U: the MPC's "
        "uncertainty parameter, 0 the best.\n",
        options.least_altitude_deg, trail_widths,
        trail_widths == 1.0 ? "" : "s", seeing);
    if (file != nullptr) {
        std::fclose(file);
        std::printf("%-22s%s\n", "list written", output.c_str());
    }
    return EXIT_SUCCESS;
}

// The text of a place for the plain list: RA in hours, minutes and
// seconds, Dec in degrees, minutes and seconds, as N.I.N.A. holds them.
std::string
nina_place_text(double ra_deg, double dec_deg)
{
    const objectica::Nina_coordinates c =
        objectica::nina_coordinates(ra_deg, dec_deg);
    char text[64];
    std::snprintf(text, sizeof text, "%02d %02d %06.3f  %c%02d %02d %05.2f",
        c.ra_hours, c.ra_minutes, c.ra_seconds, c.negative_dec ? '-' : '+',
        std::abs(c.dec_degrees), c.dec_minutes, c.dec_seconds);
    return text;
}

// "hh:mm" of a clock time.
std::string
clock_hm(const objectica::Clock_time &t)
{
    char text[16];
    std::snprintf(text, sizeof text, "%02d:%02d", t.hours, t.minutes);
    return text;
}

// Writes `text` to `path` through a file beside it, so a reader never sees
// half of it. Returns false when it cannot.
bool
write_whole_file(const std::string &path, const std::string &text)
{
    const std::string part = path + ".part";
    {
        std::ofstream out(part, std::ios::binary);
        out << text;
        if (!out) {
            return false;
        }
    }
    std::error_code ec;
    std::filesystem::rename(part, path, ec);
    if (ec) {
        std::filesystem::remove(part, ec);
        return false;
    }
    return true;
}

// Writes a night's sequence for N.I.N.A. from the site's template: the
// near-Earth asteroids of a code application, each in a time window of its
// own, and a plain list of the same plan beside it. The design is
// docs/design-nina-sequences.md.
int
cmd_nina(int argc, char **argv)
{
    using namespace objectica;
    std::string date;
    std::string site_name;
    std::string orbits_option;
    std::string observatory_option;
    std::string template_option;
    std::string folder_option;
    std::string output;
    std::string zone_option;
    std::string not_before;         // a UTC instant, or empty
    std::string grappa_option;      // the GRAPPA3E folder, or empty
    double field_radius = 1.0;      // degrees of sky a target's frame needs
    bool any_catalog = false;       // plan targets the catalog cannot solve
    std::string label = "application";
    std::vector<std::string> first;
    double sun_limit = -12.0;
    double moon_limit = 30.0;
    double seeing = 3.0;
    double trail_widths = 1.0;
    double preparation = std::nan("");
    double overhead = 30.0;         // seconds a frame beyond its exposure
    int frames = 5;
    bool screen_only = false;
    bool replace = false;
    bool dry_run = false;
    Plan_options options;
    const auto designations = [](const char *list,
        std::vector<std::string> &into) {
        std::istringstream names(list);
        std::string name;
        while (std::getline(names, name, ',')) {
            const auto packed = pack_designation(name);
            if (!packed) {
                std::cerr << "objectica nina: '" << name << "' is not a "
                             "designation of a minor planet\n";
                return false;
            }
            into.push_back(*packed);
        }
        return true;
    };
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        const bool has_value = i + 1 < argc;
        if (arg == "-h" || arg == "--help") {
            std::cout <<
                "Usage: objectica nina --date <YYYY-MM-DD> [options]\n\n"
                "Writes the night's sequence for N.I.N.A.: the targets of "
                "'objectica targets',\neach given a time window of its own, "
                "in a copy of the target block of the\ntemplate sequence "
                "the site saved in N.I.N.A. Each block waits for its start\n"
                "time, images until its end time (or until the template's "
                "own limits stop it),\nand gives way to the next; only the "
                "last keeps the template's closure steps.\nA plain list of "
                "the same plan is written beside it (.txt). Nothing is sent\n"
                "to N.I.N.A. and nothing is started: a person opens the "
                "file in N.I.N.A.,\nchecks it and starts it.\n\n"
                "  --template <file>   the template (nina.template)\n"
                "  --folder <dir>      where to write (nina.sequence_folder)"
                "\n"
                "  -o <file>           the sequence's own path, in place of "
                "the folder's\n"
                "                      objectica-<date>-application.json\n"
                "  --time-zone <zone>  the observatory computer's, as "
                "Europe/Berlin\n"
                "                      (nina.time_zone)\n"
                "  --first <list>      objects placed before the others, as "
                "433,1036: those\n"
                "                      needing a second night, as 'report "
                "--application' names\n"
                "  --only <list>       only these objects\n"
                "  --not-before <UTC>  no window opens before this instant, "
                "as\n"
                "                      2026-11-04T09:10: a night begun late, "
                "or after\n"
                "                      moonset\n"
                "  --label <word>      the word in the file's and the "
                "sequence's name in\n"
                "                      place of 'application', for a second "
                "file of a night\n"
                "  --frames <n>        frames each window allows (5)\n"
                "  --preparation <min> time a window allows before its "
                "first frame\n"
                "                      (nina.preparation_minutes, else 20: "
                "the mount\n"
                "                      and dome, centering and focusing)\n"
                "  --overhead <s>      time each frame takes beyond its "
                "exposure (30)\n"
                "  --grappa <folder>   the GRAPPA3E catalog on disk "
                "(catalog.grappa3e_dir).\n"
                "                      When one is known, a target whose "
                "field has no\n"
                "                      reference stars there is left out, "
                "since its frames\n"
                "                      could not be solved\n"
                "  --field <deg>       how far from the target the stars "
                "must reach (1)\n"
                "  --any-catalog       plan such targets all the same\n"
                "  --replace           replace a sequence this command "
                "wrote before\n"
                "  --dry-run           print the plan and write nothing\n"
                "  --site, --faintest, --brightest, --altitude, --hours, "
                "--sun, --moon,\n"
                "  --seeing, --trail, --screen, --orbits, --observatory: "
                "as for 'targets'\n";
            return EXIT_SUCCESS;
        }
        if (arg == "--date" && has_value) {
            date = argv[++i];
        } else if (arg == "--site" && has_value) {
            site_name = argv[++i];
        } else if (arg == "--template" && has_value) {
            template_option = argv[++i];
        } else if (arg == "--folder" && has_value) {
            folder_option = argv[++i];
        } else if (arg == "-o" && has_value) {
            output = argv[++i];
        } else if (arg == "--time-zone" && has_value) {
            zone_option = argv[++i];
        } else if (arg == "--not-before" && has_value) {
            not_before = argv[++i];
        } else if (arg == "--label" && has_value) {
            label = argv[++i];
        } else if (arg == "--grappa" && has_value) {
            grappa_option = argv[++i];
        } else if (arg == "--field" && has_value) {
            field_radius = std::atof(argv[++i]);
        } else if (arg == "--any-catalog") {
            any_catalog = true;
        } else if (arg == "--first" && has_value) {
            if (!designations(argv[++i], first)) {
                return EXIT_FAILURE;
            }
        } else if (arg == "--only" && has_value) {
            if (!designations(argv[++i], options.only)) {
                return EXIT_FAILURE;
            }
        } else if (arg == "--frames" && has_value) {
            frames = std::atoi(argv[++i]);
        } else if (arg == "--preparation" && has_value) {
            preparation = std::atof(argv[++i]);
        } else if (arg == "--overhead" && has_value) {
            overhead = std::atof(argv[++i]);
        } else if (arg == "--faintest" && has_value) {
            options.faintest_v = std::atof(argv[++i]);
        } else if (arg == "--brightest" && has_value) {
            options.brightest_v = std::atof(argv[++i]);
        } else if (arg == "--altitude" && has_value) {
            options.least_altitude_deg = std::atof(argv[++i]);
        } else if (arg == "--hours" && has_value) {
            options.least_hours = std::atof(argv[++i]);
        } else if (arg == "--sun" && has_value) {
            sun_limit = std::atof(argv[++i]);
        } else if (arg == "--moon" && has_value) {
            moon_limit = std::atof(argv[++i]);
        } else if (arg == "--seeing" && has_value) {
            seeing = std::atof(argv[++i]);
        } else if (arg == "--trail" && has_value) {
            trail_widths = std::atof(argv[++i]);
        } else if (arg == "--all-orbits") {
            options.near_earth_only = false;
        } else if (arg == "--unnumbered") {
            options.numbered_only = false;
        } else if (arg == "--screen") {
            screen_only = true;
        } else if (arg == "--replace") {
            replace = true;
        } else if (arg == "--dry-run") {
            dry_run = true;
        } else if (arg == "--orbits" && has_value) {
            orbits_option = argv[++i];
        } else if (arg == "--observatory" && has_value) {
            observatory_option = argv[++i];
        } else {
            std::cerr << "objectica nina: unknown argument '" << arg
                      << "'; see 'objectica nina --help'\n";
            return EXIT_FAILURE;
        }
    }
    int year = 0;
    int month = 0;
    int day = 0;
    if (date.size() != 10 || std::sscanf(date.c_str(), "%4d-%2d-%2d", &year,
        &month, &day) != 3 || !parse_utc(date + "T12:00:00")) {
        std::cerr << "objectica nina: give the night as --date YYYY-MM-DD, "
                     "the date its evening falls on\n";
        return EXIT_FAILURE;
    }
    std::optional<Utc_time> earliest;
    if (!not_before.empty()) {
        earliest = parse_utc(not_before.size() == 16 ? not_before + ":00" :
            not_before);
        if (!earliest) {
            std::cerr << "objectica nina: give --not-before as a UTC "
                         "instant, as 2026-11-04T09:10\n";
            return EXIT_FAILURE;
        }
    }
    const bool label_ok = !label.empty() && std::all_of(label.begin(),
        label.end(), [](unsigned char c) {
            return std::isalnum(c) != 0 || c == '-';
        });
    if (!label_ok) {
        std::cerr << "objectica nina: --label takes letters, digits and "
                     "'-' only\n";
        return EXIT_FAILURE;
    }
    Observatory obs;
    const std::string obs_path = find_observatory(observatory_option);
    if (!obs_path.empty()) {
        obs = load_observatory(obs_path);
    }
    if (std::isnan(preparation)) {
        preparation = obs.nina.preparation_minutes.value_or(20.0);
    }
    if (!(options.faintest_v > options.brightest_v) ||
        !(options.least_altitude_deg >= 0.0) ||
        !(options.least_altitude_deg < 90.0) ||
        !(options.least_hours >= 0.0) || !(sun_limit < 0.0) ||
        !(sun_limit > -60.0) || !(moon_limit >= 0.0) ||
        !(moon_limit < 180.0) || !(seeing > 0.0) || !(trail_widths > 0.0) ||
        frames < 1 || frames > 100 || !(preparation >= 0.0) ||
        !(preparation <= 120.0) || !(overhead >= 0.0) ||
        !(overhead <= 600.0) || !(field_radius > 0.0) ||
        !(field_radius <= 10.0)) {
        std::cerr << "objectica nina: the faintest magnitude must be above "
                     "the brightest, the altitude from 0 to under 90, the "
                     "hours not negative, the Sun's limit below 0, the "
                     "Moon's angle from 0 to under 180, the seeing and the "
                     "trail above 0, the frames from 1 to 100, the "
                     "preparation from 0 to 120 minutes, the overhead "
                     "from 0 to 600 seconds and the field above 0 to 10 "
                     "degrees\n";
        return EXIT_FAILURE;
    }
    const std::string template_path = !template_option.empty() ?
        template_option : obs.nina.template_path;
    if (template_path.empty()) {
        std::cerr << "objectica nina: name the template sequence with "
                     "--template or the observatory file's nina.template\n";
        return EXIT_FAILURE;
    }
    const std::string folder = !folder_option.empty() ? folder_option :
        obs.nina.sequence_folder;
    const std::string stem = "objectica-" + date + "-" + label;
    const std::string sequence_path = !output.empty() ? output :
        folder.empty() ? std::string() :
        (std::filesystem::path(folder) / (stem + ".json")).string();
    if (sequence_path.empty() && !dry_run) {
        std::cerr << "objectica nina: name where to write with --folder, "
                     "the observatory file's nina.sequence_folder, or -o\n";
        return EXIT_FAILURE;
    }
    std::string list_path;
    if (!sequence_path.empty()) {
        std::filesystem::path p(sequence_path);
        list_path = p.replace_extension(".txt").string();
    }
    const std::string zone = !zone_option.empty() ? zone_option :
        obs.nina.time_zone;
    if (zone.empty()) {
        std::cerr << "objectica nina: name the observatory computer's time "
                     "zone with --time-zone or the observatory file's "
                     "nina.time_zone; N.I.N.A.'s times are its clock times\n";
        return EXIT_FAILURE;
    }
    try {
        local_time(Utc_time(), zone);
    } catch (const std::invalid_argument &e) {
        std::cerr << "objectica nina: " << e.what() << "\n";
        return EXIT_FAILURE;
    }
    // A file already there is replaced only when asked, and only when this
    // command wrote it.
    if (!dry_run && std::filesystem::exists(sequence_path)) {
        bool ours = false;
        try {
            std::ifstream in(sequence_path, std::ios::binary);
            std::stringstream text;
            text << in.rdbuf();
            const std::string body = text.str();
            const std::size_t name_at = body.find("\"Name\": \"objectica-");
            ours = name_at != std::string::npos && name_at < 400;
        } catch (const std::exception &) {
            ours = false;
        }
        if (!replace || !ours) {
            std::cerr << "objectica nina: " << sequence_path << " is there "
                      << (ours ? "already; --replace replaces it" :
                          "and was not written by this command; it is left "
                          "alone") << "\n";
            return EXIT_FAILURE;
        }
    }
    Nina_template tmpl;
    {
        std::ifstream in(template_path, std::ios::binary);
        if (!in) {
            std::cerr << "objectica nina: cannot read " << template_path
                      << "\n";
            return EXIT_FAILURE;
        }
        std::stringstream text;
        text << in.rdbuf();
        try {
            tmpl = read_nina_template(text.str());
        } catch (const Nina_error &e) {
            std::cerr << "objectica nina: " << template_path << ": "
                      << e.what() << "\n";
            return EXIT_FAILURE;
        }
    }
    const Site *where = nullptr;
    if (!site_name.empty()) {
        where = find_site(obs, site_name);
    } else if (obs.sites.size() == 1) {
        where = &obs.sites.front();
    }
    if (where == nullptr) {
        std::cerr << "objectica nina: "
                  << (site_name.empty() ? "the observatory file has " +
                      std::to_string(obs.sites.size()) + " sites; name 1 "
                      "with --site" : "no site '" + site_name + "' in the "
                      "observatory file") << "\n";
        return EXIT_FAILURE;
    }
    Geodetic site;
    site.east_longitude = where->longitude_deg * k_pi / 180.0;
    site.latitude = where->latitude_deg * k_pi / 180.0;
    site.height_m = where->elevation_m;
    const std::string data_dir = find_data_dir("", obs.data.dir);
    bool orbits_from_data = false;
    const std::string orbit_path =
        find_orbit_file(orbits_option, data_dir, orbits_from_data);
    if (orbit_path.empty()) {
        std::cerr << "objectica nina: no orbit file; fetch it with "
                     "'objectica data fetch orbits' or name it with "
                     "--orbits\n";
        return EXIT_FAILURE;
    }
    const Leap_table leap = best_leap_table(data_dir);
    const Utc_time noon = local_noon(site, year, month, day);
    const Dark_hours dark = dark_hours(site, noon, sun_limit, leap);
    std::ostringstream list;
    char line[512];
    std::snprintf(line, sizeof line, "%-22s%s, at site %s\n", "night of",
        date.c_str(), where->name.c_str());
    list << line;
    if (!dark.any) {
        std::printf("%s%-22snone: the Sun does not get %.0f degrees below "
            "the horizon; nothing written\n", list.str().c_str(),
            "dark hours", -sun_limit);
        return EXIT_SUCCESS;
    }
    const Local_time dark_from = local_time(dark.start, zone);
    const Local_time dark_to = local_time(dark.end, zone);
    std::snprintf(line, sizeof line, "%-22s%s to %s UTC (%s to %s %s), "
        "%.1f hours with the Sun %.0f degrees or more down\n", "dark hours",
        format_utc(dark.start, 0).c_str(), format_utc(dark.end, 0).c_str(),
        clock_hm(dark_from.clock).c_str(), clock_hm(dark_to.clock).c_str(),
        dark_from.zone_abbreviation.c_str(), dark.hours, -sun_limit);
    list << line;
    // A night begun late: no window opens before the instant asked for.
    Utc_time first_start = dark.start;
    if (earliest && earliest->ns > dark.start.ns) {
        first_start = *earliest;
        if (first_start.ns >= dark.end.ns) {
            std::printf("%s%-22s%s UTC is after the dark hours end; "
                "nothing written\n", list.str().c_str(), "not before",
                format_utc(first_start, 0).c_str());
            return EXIT_SUCCESS;
        }
        const Local_time from = local_time(first_start, zone);
        std::snprintf(line, sizeof line, "%-22s%s UTC (%s %s): no window "
            "opens earlier\n", "not before",
            format_utc(first_start, 0).c_str(),
            clock_hm(from.clock).c_str(), from.zone_abbreviation.c_str());
        list << line;
    }
    std::snprintf(line, sizeof line, "%-22s%s (target block from '%s'; "
        "exposures at most %.0f s)\n", "template", template_path.c_str(),
        tmpl.target_name.c_str(), tmpl.exposure_s);
    list << line;
    const Orbit_catalog catalog = orbits_from_data ?
        load_orbit_catalog(orbit_path, orbit_path + ".objorb") :
        read_orbit_file(orbit_path);
    const std::vector<Target> targets =
        plan_targets(catalog, site, dark, options, leap);
    std::unique_ptr<Ephemeris> jpl;
    const std::string planets = data_path(data_dir, "de440.bsp");
    const std::string asteroids = data_path(data_dir, "sb441-n16.bsp");
    if (!screen_only && assist_built_in() &&
        std::filesystem::exists(planets) &&
        std::filesystem::exists(asteroids)) {
        jpl = open_assist_ephemeris(planets, asteroids);
    }
    // The Moon by the minute, since every window asks about it often.
    std::map<std::int64_t, Moon_at> moons;
    const auto moon_at = [&](Utc_time t) -> const Moon_at & {
        const std::int64_t minute = t.ns / 60000000000LL;
        auto it = moons.find(minute);
        if (it == moons.end()) {
            Utc_time m;
            m.ns = minute * 60000000000LL;
            it = moons.emplace(minute, moon_from(*jpl, site, m, leap)).first;
        }
        return it->second;
    };
    struct Candidate {
        const Orbit_record *record = nullptr;
        Elements elements;
        double exposure = 0.0;
    };
    std::vector<Candidate> candidates;
    std::vector<Window_request> requests;
    std::vector<std::string> skipped;
    // A frame is solved against the star catalog on disk; a target whose
    // field has no stars there would be imaged for nothing.
    const std::string star_dir = grappa_dir_from(grappa_option, obs.catalog);
    const bool check_stars = !any_catalog && !star_dir.empty() &&
        (!grappa_option.empty() || obs.catalog.source != "gaia");
    std::size_t without_stars = 0;
    for (const Target &t : targets) {
        const Orbit_record &record =
            catalog.records[static_cast<std::size_t>(t.index)];
        if (check_stars) {
            const std::vector<std::string> missing =
                grappa_missing_archives(star_dir, t.at.ra_deg, t.at.dec_deg,
                field_radius);
            if (!missing.empty()) {
                std::string archives;
                for (const std::string &file : missing) {
                    archives += (archives.empty() ? "" : ", ") + file;
                }
                char dec[16];
                std::snprintf(dec, sizeof dec, "%+.0f", t.at.dec_deg);
                skipped.push_back(readable_designation(record) + ": at "
                    "declination " + dec + " the star catalog on disk has "
                    "no stars for its field (not installed: " + archives +
                    "; 'objectica catalog --grappa-fetch " + dec +
                    "' brings it, --any-catalog plans it regardless)");
                ++without_stars;
                continue;
            }
        }
        Candidate c;
        c.record = &record;
        c.elements = elements_of(record);
        c.exposure = std::min(std::floor(exposure_for_trail(
            t.rate_arcsec_per_min, seeing, trail_widths)), tmpl.exposure_s);
        if (!(c.exposure >= 1.0)) {
            skipped.push_back(readable_designation(record) + ": moves too "
                "fast for an exposure of 1 second");
            continue;
        }
        Window_request r;
        r.name = readable_designation(record);
        r.best = t.best;
        r.hours = t.hours;
        r.minutes = std::ceil(preparation + frames * (c.exposure +
            overhead) / 60.0);
        r.first = std::find(first.begin(), first.end(),
            std::string(record.packed)) != first.end();
        const Elements elements = c.elements;
        const double least = options.least_altitude_deg;
        const bool moon_known = jpl != nullptr;
        r.observable = [&, elements, least, moon_known, h = record.h,
            g = record.g](Utc_time u) {
            const Sky_prediction p = predict_two_body(elements, h, g,
                approximate_observer(u, &site, leap));
            if (altitude_deg(site, u, p.ra_deg, p.dec_deg, leap) < least) {
                return false;
            }
            if (moon_known && moon_limit > 0.0) {
                const Moon_at &m = moon_at(u);
                if (m.altitude_deg > 0.0 && sky_separation_deg(p.ra_deg,
                    p.dec_deg, m.ra_deg, m.dec_deg) < moon_limit) {
                    return false;
                }
            }
            return true;
        };
        candidates.push_back(c);
        requests.push_back(std::move(r));
    }
    for (const std::string &packed : first) {
        bool found = false;
        for (const Candidate &c : candidates) {
            found = found || packed == c.record->packed;
        }
        if (!found) {
            skipped.push_back(packed + ": named first, but not among "
                "tonight's targets");
        }
    }
    const Window_plan plan = plan_windows(requests, first_start, dark.end);
    std::snprintf(line, sizeof line, "%-22s%zu of %zu targets given a "
        "window; places %s\n", "plan", plan.windows.size(), targets.size(),
        jpl != nullptr ? "integrated (JPL's files)" : "from two-body "
        "motion (screening places; JPL's files refine them)");
    list << line;
    if (jpl == nullptr) {
        std::snprintf(line, sizeof line, "%-22snot considered: its place "
            "comes from JPL's files\n", "Moon");
        list << line;
    }
    if (check_stars) {
        std::snprintf(line, sizeof line, "%-22sGRAPPA3E under %s: %zu "
            "target%s left out for want of stars within %.1f degrees\n",
            "star catalog", star_dir.c_str(), without_stars,
            without_stars == 1 ? "" : "s", field_radius);
    } else {
        std::snprintf(line, sizeof line, "%-22snot checked (%s): a target "
            "may lie where no frame can be solved\n", "star catalog",
            any_catalog ? "--any-catalog" : "no GRAPPA3E folder is named");
    }
    list << line;
    std::vector<Sequence_block> blocks;
    std::snprintf(line, sizeof line, "\n%-3s %-22s %5s  %-11s %-11s  "
        "%-27s %5s %5s %6s\n", "#", "object", "V", "UTC", "local",
        "RA (J2000) Dec", "exp", "count", "\"/min");
    list << line;
    for (std::size_t k = 0; k < plan.windows.size(); ++k) {
        const Planned_window &w = plan.windows[k];
        const Candidate &c = candidates[w.request];
        const Window_request &r = requests[w.request];
        const Utc_time middle = add_seconds(w.start,
            0.5 * seconds_between(w.start, w.end));
        Sky_prediction place = predict_two_body(c.elements, c.record->h,
            c.record->g, approximate_observer(middle, &site, leap));
        Sky_prediction later = predict_two_body(c.elements, c.record->h,
            c.record->g, approximate_observer(add_seconds(middle, 600.0),
            &site, leap));
        if (jpl != nullptr) {
            try {
                const Earth_orientation rotation;
                const Precise_observer now = precise_observer(*jpl, middle,
                    &site, leap, rotation);
                const Precise_observer then = precise_observer(*jpl,
                    add_seconds(middle, 600.0), &site, leap, rotation);
                const Orbit_start start = orbit_start(*jpl, c.elements);
                Orbit_start arrived;
                place = predict_precise(*jpl, start, now, c.record->h,
                    c.record->g, &arrived);
                later = predict_precise(*jpl, arrived, then, c.record->h,
                    c.record->g);
            } catch (const std::exception &) {
                // An orbit the integration cannot follow keeps its
                // screening place.
            }
        }
        double rate = 0.0;
        double pa = 0.0;
        sky_motion(place, later, 10.0, rate, pa);
        Sequence_block b;
        b.name = r.name;
        b.ra_deg = place.ra_deg;
        b.dec_deg = place.dec_deg;
        b.start = local_time(w.start, zone).clock;
        b.end = local_time(w.end, zone).clock;
        b.exposure_s = c.exposure;
        b.count = static_cast<int>(std::ceil(r.minutes * 60.0 /
            c.exposure));
        blocks.push_back(b);
        char utc_window[32];
        std::snprintf(utc_window, sizeof utc_window, "%s-%s",
            format_utc(w.start, 0).substr(11, 5).c_str(),
            format_utc(w.end, 0).substr(11, 5).c_str());
        const std::string local_window = clock_hm(b.start) + "-" +
            clock_hm(b.end);
        std::snprintf(line, sizeof line, "%-3zu %-22s %5.1f  %-11s %-11s  "
            "%-27s %5.0f %5d %6.2f%s\n", k + 1, r.name.c_str(),
            place.v_mag, utc_window, local_window.c_str(),
            nina_place_text(b.ra_deg, b.dec_deg).c_str(), b.exposure_s,
            b.count, rate, r.first ? "  first" : "");
        list << line;
    }
    if (!plan.left_out.empty() || !skipped.empty()) {
        list << "\nleft out:\n";
        for (const auto &l : plan.left_out) {
            list << "  " << requests[l.first].name << ": " << l.second
                 << "\n";
        }
        for (const std::string &s : skipped) {
            list << "  " << s << "\n";
        }
    }
    std::snprintf(line, sizeof line, "\nEach window allows %.0f minutes "
        "before its first frame and %d frames of the\nexposure shown plus "
        "%.0f s each. UTC and local times are the window's start and\nend; "
        "local is the observatory computer's clock (%s), which N.I.N.A. "
        "reads.\nexp: seconds, the longest that trails the object %.3g "
        "star width%s of %.3g\narcseconds, and no longer than the "
        "template's; \"/min: the motion at the\nwindow's middle, where the "
        "place is computed.\n", preparation, frames, overhead,
        zone.c_str(), trail_widths, trail_widths == 1.0 ? "" : "s",
        seeing);
    list << line;
    std::cout << list.str();
    if (blocks.empty()) {
        std::printf("%-22snothing: no target was given a window\n",
            "written");
        return EXIT_SUCCESS;
    }
    std::string text;
    try {
        text = write_nina_sequence(tmpl, stem, blocks);
    } catch (const Nina_error &e) {
        std::cerr << "objectica nina: " << e.what() << "\n";
        return EXIT_FAILURE;
    }
    if (dry_run) {
        std::printf("%-22snothing (--dry-run); the sequence would be %zu "
            "bytes\n", "written", text.size());
        return EXIT_SUCCESS;
    }
    if (!write_whole_file(sequence_path, text) ||
        !write_whole_file(list_path, list.str())) {
        std::cerr << "objectica nina: cannot write " << sequence_path
                  << " or " << list_path << "\n";
        return EXIT_FAILURE;
    }
    std::printf("%-22s%s and %s\n", "written", sequence_path.c_str(),
        list_path.c_str());
    std::printf("%-22snothing; open the sequence in N.I.N.A., check it "
        "against the list, and start it\n", "sent");
    return EXIT_SUCCESS;
}

// Posts a report to the Minor Planet Center's test endpoint, or rehearses
// doing so. Nothing leaves without --send, and nothing can go to the live
// endpoints: they are not in the program.
int
cmd_submit(int argc, char **argv)
{
    using namespace objectica;
    std::string path;
    std::string message;
    std::string object_type;
    std::string schema_option;
    std::string values_option;
    std::string observatory_option;
    bool send = false;
    bool list = false;
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        const bool has_value = i + 1 < argc;
        if (arg == "-h" || arg == "--help") {
            std::cout <<
                "Usage: objectica submit <report.xml | report.psv> "
                "[--send]\n"
                "       objectica submit --list\n\n"
                "Posts a report to the Minor Planet Center's TEST endpoint, "
                "which the MPC\nprovides for trying out a submission. "
                "Without --send it is a rehearsal:\nthe report is checked "
                "and what would be sent is shown, and nothing leaves.\nA "
                "report that fails the MPC's schema or rules is not sent. "
                "The live\nendpoints are not in this program.\n\n"
                "The MPC requires an address to acknowledge to. It comes "
                "from the\nenvironment variable OBJECTICA_MPC_CONTACT or "
                "the observatory file's\nmpc.contact, goes to the MPC with "
                "the report, and is never printed or kept\nin the record. "
                "Every post is recorded in the data folder, with the text\n"
                "sent; --list shows the record.\n\n"
                "  --send              post it\n"
                "  --message <words>   the acknowledgment message the MPC "
                "echoes back\n"
                "  --object-type <t>   unclassified, neocp, 'neo "
                "candidate', neo, 'new comet',\n"
                "                      comet, tno or artsat; none is sent "
                "unless given\n"
                "  --schema <xsd>      the MPC's schema, when not in the "
                "data folder\n"
                "  --values <json>     the MPC's lists of valid values\n"
                "  --observatory <file>\n";
            return EXIT_SUCCESS;
        }
        if (arg == "--send") {
            send = true;
        } else if (arg == "--list") {
            list = true;
        } else if (arg == "--message" && has_value) {
            message = argv[++i];
        } else if (arg == "--object-type" && has_value) {
            object_type = argv[++i];
        } else if (arg == "--schema" && has_value) {
            schema_option = argv[++i];
        } else if (arg == "--values" && has_value) {
            values_option = argv[++i];
        } else if (arg == "--observatory" && has_value) {
            observatory_option = argv[++i];
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "objectica submit: unknown option '" << arg
                      << "'\n";
            return EXIT_FAILURE;
        } else if (path.empty()) {
            path = arg;
        } else {
            std::cerr << "objectica submit: 1 report at a time\n";
            return EXIT_FAILURE;
        }
    }
    Observatory obs;
    const std::string obs_path = find_observatory(observatory_option);
    if (!obs_path.empty()) {
        obs = load_observatory(obs_path);
    }
    const std::string data_dir = find_data_dir("", obs.data.dir);
    const std::string record_dir = data_dir + "/submissions";
    if (list) {
        const std::vector<Submit_record> records =
            read_submissions(record_dir);
        std::printf("%-22s%s\n", "record", record_dir.c_str());
        if (records.empty()) {
            std::printf("%-22snothing has been posted\n", "");
        }
        for (const Submit_record &r : records) {
            std::printf("\n%s  %s\n  %s, %lld bytes, %ld observations, "
                "SHA-256 %s\n  %s\n", r.when_utc.c_str(), r.url.c_str(),
                r.file.c_str(), r.bytes, r.observations,
                r.sha256.substr(0, 16).c_str(), r.error.empty() ?
                ("status " + std::to_string(r.status) + ": " +
                r.answer.substr(0, 300)).c_str() : r.error.c_str());
        }
        return EXIT_SUCCESS;
    }
    if (path.empty()) {
        std::cerr << "objectica submit: name a report; see 'objectica "
                     "submit --help'\n";
        return EXIT_FAILURE;
    }

    // The report must pass both layers of checking before it may leave.
    const std::string text = read_whole_file(path);
    const bool is_xml = text.find("<ades") != std::string::npos;
    Ades_file file;
    try {
        file = is_xml ? read_ades_xml(text) : read_ades_psv(text);
    } catch (const std::runtime_error &e) {
        std::cerr << "objectica submit: " << path << ": " << e.what()
                  << "\n";
        return EXIT_FAILURE;
    }
    const std::string schema_path = !schema_option.empty() ? schema_option :
        data_path(data_dir, "submit.xsd");
    if (!readable(schema_path)) {
        std::cerr << "objectica submit: the MPC's schema is not at "
                  << schema_path << ", and a report is not sent "
                     "unchecked\nfetch it with 'objectica data fetch "
                     "ades' or name it with --schema\n";
        return EXIT_FAILURE;
    }
    const Ades_values values =
        values_with_fetched_lists(values_option, data_dir);
    long observations = 0;
    for (const Ades_block &block : file.blocks) {
        observations += static_cast<long>(block.records.size());
    }
    const std::string digest = sha256_of(text);
    std::printf("%-22s%s (%s), %ld observations, %zu bytes\n", "report",
        path.c_str(), is_xml ? "XML" : "PSV", observations, text.size());
    std::printf("%-22s%s\n", "SHA-256", digest.c_str());
    const long errors = print_ades_checks(file, is_xml ? text :
        write_ades_xml(file), schema_path, values, {});
    if (errors > 0) {
        std::printf("%-22snothing: the report is not valid\n", "sent");
        return EXIT_FAILURE;
    }

    Submit_request request;
    request.content = text;
    request.form = is_xml ? Report_form::Xml : Report_form::Psv;
    request.message = !message.empty() ? message : "Objectica "
        OBJECTICA_VERSION " test: " +
        std::filesystem::path(path).filename().string();
    request.object_type = object_type;
    request.test_root = obs.mpc.submit_test_root;
    const char *from_env = std::getenv("OBJECTICA_MPC_CONTACT");
    request.contact = from_env != nullptr && *from_env != '\0' ? from_env :
        obs.mpc.contact;
    const std::vector<std::string> &types = mpc_object_types();
    if (!object_type.empty() && std::find(types.begin(), types.end(),
        object_type) == types.end()) {
        std::cerr << "objectica submit: '" << object_type << "' is not an "
                     "object type of the MPC's form; see 'objectica "
                     "submit --help'\n";
        return EXIT_FAILURE;
    }
    const std::string url =
        test_submit_url(request.form, request.test_root);
    std::printf("%-22s%s (the MPC's test endpoint%s)\n", "to", url.c_str(),
        request.test_root.empty() ? "" : ", at the root the observatory "
        "file sets");
    std::printf("%-22s%s\n", "message", request.message.c_str());
    std::printf("%-22s%s\n", "object type", object_type.empty() ?
        "none sent" : object_type.c_str());
    std::printf("%-22s%s\n", "acknowledged to", request.contact.empty() ?
        "no address is set (OBJECTICA_MPC_CONTACT, or mpc.contact in the "
        "observatory file)" : "the address set; it goes to the MPC with "
        "the report and is not shown");
    if (!send) {
        std::printf("%-22snothing: a rehearsal. --send posts it\n", "sent");
        return EXIT_SUCCESS;
    }
    if (request.contact.empty()) {
        std::cerr << "objectica submit: the MPC requires an address to "
                     "acknowledge to, and none is set\n";
        return EXIT_FAILURE;
    }
    Curl_http http;
    const Submit_result result = submit_to_test(http, request);
    Submit_record record;
    {
        const std::time_t now = std::time(nullptr);
        char when[32];
        std::strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%SZ",
            std::gmtime(&now));
        record.when_utc = when;
    }
    record.url = result.url;
    record.file = std::filesystem::path(path).filename().string();
    record.bytes = static_cast<long long>(text.size());
    record.sha256 = digest;
    record.observations = observations;
    record.message = request.message;
    record.object_type = object_type;
    record.status = result.status;
    record.answer = result.answer;
    record.error = result.error;
    record_submission(record_dir, record, text, request.form);
    if (!result.sent) {
        std::printf("%-22snothing arrived: %s\n", "sent",
            result.error.c_str());
        std::printf("%-22s%s\n", "recorded in", record_dir.c_str());
        return EXIT_FAILURE;
    }
    std::printf("%-22s%s at %s\n", "sent", record.file.c_str(),
        record.when_utc.c_str());
    std::printf("%-22sHTTP status %ld\n", "the MPC answered", result.status);
    std::istringstream lines(result.answer.substr(0, 4000));
    std::string line;
    while (std::getline(lines, line)) {
        if (line.find_first_not_of(" \t\r") != std::string::npos) {
            std::printf("  %s\n", line.c_str());
        }
    }
    std::printf("%-22s%s\n", "recorded in", record_dir.c_str());
    std::printf("%-22san answer is a receipt, not a verdict: the MPC "
        "gives a submission ID\n%-22seven to text that is no report\n", "",
        "");
    return result.status == 200 ? EXIT_SUCCESS : EXIT_FAILURE;
}

// Lists the outside data sets and their state on disk, fetches the sets
// named, or checks what is on disk.
int
cmd_data(int argc, char **argv)
{
    using namespace objectica;
    std::string dir_option;
    std::string observatory_option;
    std::string action = "list";
    std::vector<std::string> names;
    bool action_seen = false;
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--dir" && i + 1 < argc) {
            dir_option = argv[++i];
        } else if (arg == "--observatory" && i + 1 < argc) {
            observatory_option = argv[++i];
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "objectica data: unknown option '" << arg << "'\n";
            return EXIT_FAILURE;
        } else if (!action_seen) {
            action = arg;
            action_seen = true;
        } else {
            names.push_back(arg);
        }
    }
    if (action != "list" && action != "fetch" && action != "check") {
        std::cerr << "Usage: objectica data [--dir <folder>] "
                     "[--observatory <file>]\n"
                     "       objectica data fetch <set>... | all\n"
                     "       objectica data check [<set>...]\n"
                     "Lists the outside data files Objectica uses and "
                     "whether each is installed,\n"
                     "fetches a set you name, or checks what is on disk. "
                     "Nothing is fetched\n"
                     "unless you ask. Sets: orbits, jpl, earth, leap, ades, lists.\n";
        return EXIT_FAILURE;
    }
    Observatory obs;
    const std::string obs_path = find_observatory(observatory_option);
    if (!obs_path.empty()) {
        obs = load_observatory(obs_path);
    }
    const std::string dir = find_data_dir(dir_option, obs.data.dir);

    // Which sets: those named, or all of them.
    std::vector<const Data_set *> sets;
    if (names.empty() || (names.size() == 1 && names[0] == "all")) {
        if (action == "fetch" && names.empty()) {
            std::cerr << "objectica data fetch: name a set (orbits, jpl, "
                         "earth, leap) or 'all'\n";
            return EXIT_FAILURE;
        }
        for (const Data_set &set : data_sets()) {
            sets.push_back(&set);
        }
    } else {
        for (const std::string &name : names) {
            const Data_set *set = find_data_set(name);
            if (set == nullptr) {
                std::cerr << "objectica data: no data set '" << name
                          << "'; the sets are orbits, jpl, earth, leap, "
                             "ades and lists\n";
                return EXIT_FAILURE;
            }
            sets.push_back(set);
        }
    }
    std::printf("%-22s%s\n", "data folder", dir.c_str());

    if (action == "list") {
        for (const Data_set *set : sets) {
            std::printf("\n%s: %s (%s)\n", set->id.c_str(),
                set->title.c_str(), set->source.c_str());
            std::printf("    worth fetching again: %s\n",
                set->refresh.c_str());
            bool lacking = false;
            for (const Data_file &file : set->files) {
                const File_status st = file_status(dir, file);
                std::string when;
                if (!st.fetched.empty()) {
                    when = "fetched " + st.fetched;
                } else if (!st.modified.empty()) {
                    when = "dated " + st.modified;
                }
                std::printf("    %-20s %-11s %10s  %s\n", file.name.c_str(),
                    file_state_name(st.state), megabytes(st.size).c_str(),
                    when.c_str());
                if (st.state == File_state::Partial) {
                    std::printf("    %-20s %s of it arrived; fetching "
                        "again continues\n", "",
                        megabytes(st.part_size).c_str());
                }
                if (st.state == File_state::Changed) {
                    std::printf("    %-20s its size is not the one "
                        "recorded when it was fetched\n", "");
                }
                lacking = lacking || st.size < 0 ||
                    st.state == File_state::Changed;
            }
            if (lacking) {
                std::printf("    to get it: objectica data fetch %s\n",
                    set->id.c_str());
            }
        }
        std::printf("\n'unrecorded' is a file put there by something "
            "other than a fetch;\n'objectica data check' reads every "
            "file through and says what it holds\n");
        return EXIT_SUCCESS;
    }

    if (action == "check") {
        bool all_ok = true;
        for (const Data_set *set : sets) {
            for (const Data_file &file : set->files) {
                const File_status st = file_status(dir, file);
                if (st.size < 0) {
                    std::printf("%-8s%-20s not installed\n",
                        names.empty() ? "-" : "FAILED", file.name.c_str());
                    all_ok = all_ok && names.empty();
                    continue;
                }
                const Check_result result = check_file(dir, file);
                std::printf("%-8s%-20s %s\n", result.ok ? "ok" : "FAILED",
                    file.name.c_str(), result.detail.c_str());
                all_ok = all_ok && result.ok;
            }
        }
        return all_ok ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    Fetch_options options;
    options.jpl_contact = jpl_contact_from(obs);
    options.sources = obs.data.sources;
    bool all_ok = true;
    for (const Data_set *set : sets) {
        for (const Data_file &file : set->files) {
            const std::string url = url_of(file, options);
            std::string error;
            const long long size = server_size(file, options, error);
            // The size is stated before anything is fetched.
            std::printf("%-22s%s, %s%s\n", file.name.c_str(),
                size >= 0 ? megabytes(size).c_str() : "size not stated",
                url.c_str(),
                contact_note_for(url, options).empty() ? "" :
                " (your contact address is sent to this server)");
            std::fflush(stdout);
            const bool show = isatty(fileno(stderr)) != 0;
            int last_percent = -1;
            options.progress = [&](long long now, long long total) {
                const int percent = total > 0 ?
                    static_cast<int>(100.0 * now / total) : 0;
                if (show && percent != last_percent) {
                    std::fprintf(stderr, "\r    %3d%%  %s of %s", percent,
                        megabytes(now).c_str(), megabytes(total).c_str());
                    last_percent = percent;
                }
            };
            const Fetch_result got = fetch_file(dir, *set, file, options);
            if (show && last_percent >= 0) {
                std::fprintf(stderr, "\n");
            }
            if (!got.ok) {
                std::printf("    FAILED: %s\n", got.detail.c_str());
                all_ok = false;
            } else if (got.already) {
                std::printf("    already installed and complete: %s\n",
                    got.detail.c_str());
            } else {
                std::printf("    installed%s%s: %s\n",
                    got.resumed ? ", continuing an unfinished download" : "",
                    got.same_content ? ", the same as the copy it replaced" :
                    "", got.detail.c_str());
            }
        }
    }
    return all_ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

// The words for where screening put an object. `solved` says the frame
// has a plate solution; an object in the screening field is then said to
// be near the frame.
const char *
screen_status_name(objectica::Screen_status status, bool solved)
{
    switch (status) {
    case objectica::Screen_status::InField:
        return solved ? "near the frame" : "in the field";
    case objectica::Screen_status::InMargin:
        return "in the margin";
    case objectica::Screen_status::NearEarthReach:
        return "near-Earth, in reach";
    }
    return "";
}

// The word for a match's outcome, as printed and as the KNOWN table holds
// it.
const char *
match_status_name(objectica::Match_status status)
{
    switch (status) {
    case objectica::Match_status::Found:
        return "found";
    case objectica::Match_status::NotFound:
        return "not found";
    case objectica::Match_status::Crowded:
        return "crowded";
    case objectica::Match_status::OnStar:
        return "on a star";
    case objectica::Match_status::Spoiled:
        return "spoiled";
    }
    return "";
}

// What `known --measure` is told on the command line.
struct Measure_request {
    std::vector<std::string> paths;
    std::string orbit_path;
    std::string copy_path;
    std::string data_dir;
    std::string dialects_option;
    std::string output;
    std::optional<double> faintest;
    bool every = false;
    bool geocenter = false;
    bool list = false;
    // Folders holding the frames the tables were made from. With them,
    // every object found is measured again as the trail its motion left.
    std::vector<std::string> frame_dirs;
    // Take each candidate's orbit from the MPC's API, or from what was
    // kept of its answers, where there is one; the orbit file's otherwise.
    bool mpc_orbits = false;
    objectica::Match_options match;
    objectica::Track_options track;
};

// A night's solved source tables against the orbit file: each object
// predicted on a frame is looked for among that frame's sources, the
// candidates of a night are held to each other, and the residuals are
// summed up. Positions come from stage 2 only; with no ASSIST or without
// JPL's files this stops, since a screening place is never compared with
// a measurement.
int
known_measure(const Measure_request &request,
    const objectica::Observatory &obs)
{
    using namespace objectica;
    if (!assist_built_in()) {
        std::cerr << "objectica known: this build has no ASSIST, so no "
                     "orbit is integrated, and a screening position is "
                     "never compared with a measurement\n";
        return EXIT_FAILURE;
    }
    const std::string planets = data_path(request.data_dir, "de440.bsp");
    const std::string asteroids =
        data_path(request.data_dir, "sb441-n16.bsp");
    std::string missing;
    for (const std::string &file : {planets, asteroids}) {
        if (!std::filesystem::exists(file)) {
            missing += (missing.empty() ? "" : " and ") + file;
        }
    }
    if (!missing.empty()) {
        std::cerr << "objectica known: measuring against orbits needs "
                     "JPL's planetary files (766 MB together), and "
                  << missing << " is not installed\n"
                     "fetch them with 'objectica data fetch jpl'\n";
        return EXIT_FAILURE;
    }

    // Every frame: its solution, time, site and sources.
    struct Frame {
        std::string path;
        std::string name;
        int width = 0;
        int height = 0;
        Sky_wcs wcs;
        Utc_time when;
        bool suspect = false;
        // For a report: the rig, the star catalog and band of the
        // solution, the exposure, and the solution's fit.
        std::string rig;
        std::string catalog;
        std::string band;
        double exposure_s = std::nan("");
        double rms_fit = std::nan("");
        double stars = std::nan("");
        double seeing = std::nan("");   // the stars' width, arcseconds
        std::optional<Geodetic> site;
        std::string site_text;
        std::optional<double> limiting_mag;
        Screen_field field;
        std::vector<Known_source> sources;
        std::vector<double> mag;
        std::vector<double> sigma_mag;
        // Each source on the detector as its star fit left it, and the
        // factors the frame's check put on fitted uncertainties: what a
        // second fit of the same source starts from and replaces.
        std::vector<double> pixel[7];   // x, y, sigma_x, sigma_y, rho,
                                        // flux, sigma_flux
        double position_factor = 1.0;
        double brightness_factor = 1.0;
        // How many sources chance alone puts in the least circle.
        double chance = 0.0;
    };
    const Dialect_table dialects =
        load_dialect_table(find_dialect_table(request.dialects_option));
    std::vector<Frame> frames;
    for (const std::string &path : request.paths) {
        Frame frame;
        frame.path = path;
        frame.name = std::filesystem::path(path).filename().string();
        Header header;
        const Fits_table table = read_fits_table(path, "SOURCES", header);
        const char *k_needed[] = {"RA", "DEC", "SIGMA_RA", "SIGMA_DEC",
            "MAG", "SIGMA_MAG", "STAR_G", "flags"};
        const Table_column *columns[8];
        for (int c = 0; c < 8; ++c) {
            columns[c] = table.column(k_needed[c]);
            if (columns[c] == nullptr || columns[c]->is_text) {
                throw std::runtime_error(path + ": the table has no " +
                    k_needed[c] + " column, so its frame was not solved; "
                    "'objectica solve -o' writes a table that has");
            }
        }
        const auto wcs = wcs_from_header(header);
        const auto width = header.number("OBJWIDTH");
        const auto height = header.number("OBJHEIGH");
        if (!wcs || !width || !height) {
            throw std::runtime_error(path + ": the table's header holds "
                "no plate solution or no frame size");
        }
        frame.wcs = *wcs;
        frame.width = static_cast<int>(*width);
        frame.height = static_cast<int>(*height);
        const Frame_meta meta = resolve_frame_meta(header, dialects);
        const Rig_identity rig = identify_rig(obs, meta, frame.width,
            frame.height, read_archive_path(obs.archive,
            std::filesystem::absolute(path).lexically_normal().string()));
        const Frame_timing timing = resolve_timing(meta, rig.settings);
        if (!timing.mid_exposure) {
            throw std::runtime_error(path + ": the frame gives no "
                "mid-exposure time, and a position without a time "
                "measures nothing");
        }
        frame.when = *timing.mid_exposure;
        frame.suspect = timing.suspect;
        frame.rig = rig.name;
        frame.catalog = header.text("OBJREFCA").value_or("");
        frame.band = header.text("OBJZPBND").value_or("");
        frame.exposure_s = meta.exposure_s.value_or(std::nan(""));
        frame.stars = header.number("OBJNFIT").value_or(std::nan(""));
        frame.seeing = header.number("OBJFWHM").value_or(std::nan("")) *
            header.number("OBJSCALE").value_or(std::nan(""));
        {
            const auto rms_ra = header.number("OBJRMSRA");
            const auto rms_dec = header.number("OBJRMSDE");
            if (rms_ra && rms_dec) {
                // Of both coordinates together, as 1 figure.
                frame.rms_fit = std::sqrt(0.5 * (*rms_ra * *rms_ra +
                    *rms_dec * *rms_dec));
            }
        }
        const Site_result where = resolve_site(meta, obs, rig.settings);
        if (where.site != nullptr && !request.geocenter) {
            Geodetic g;
            g.east_longitude = where.site->longitude_deg * k_pi / 180.0;
            g.latitude = where.site->latitude_deg * k_pi / 180.0;
            // The observatory file's height is above sea level and this
            // wants it above the ellipsoid; see the design, section 4.3.
            g.height_m = where.site->elevation_m;
            frame.site = g;
            frame.site_text = "site " + where.site->name;
        } else {
            frame.site_text = "the Earth's center";
        }
        frame.limiting_mag = header.number("OBJLIMAG");
        // The circle about the frame's middle that reaches its corners.
        pixel_to_sky(frame.wcs, 0.5 * (frame.width - 1),
            0.5 * (frame.height - 1), frame.field.ra_deg,
            frame.field.dec_deg);
        for (int corner = 0; corner < 4; ++corner) {
            double cra = 0.0;
            double cdec = 0.0;
            pixel_to_sky(frame.wcs,
                (corner & 1) != 0 ? frame.width - 1.0 : 0.0,
                (corner & 2) != 0 ? frame.height - 1.0 : 0.0, cra, cdec);
            frame.field.radius_deg = std::max(frame.field.radius_deg,
                sky_separation_deg(frame.field.ra_deg, frame.field.dec_deg,
                cra, cdec));
        }
        const char *k_pixel[] = {"x", "y", "sigma_x", "sigma_y", "rho",
            "flux", "sigma_flux"};
        for (int c = 0; c < 7; ++c) {
            if (const Table_column *column = table.column(k_pixel[c])) {
                frame.pixel[c] = column->values;
            }
        }
        frame.position_factor = header.number("OBJPSCAL").value_or(1.0);
        frame.brightness_factor = header.number("OBJMSCAL").value_or(1.0);
        const std::size_t rows = columns[0]->values.size();
        frame.sources.resize(rows);
        long measured = 0;
        frame.mag = columns[4]->values;
        frame.sigma_mag = columns[5]->values;
        for (std::size_t r = 0; r < rows; ++r) {
            Known_source &s = frame.sources[r];
            s.ra_deg = columns[0]->values[r];
            s.dec_deg = columns[1]->values[r];
            s.sigma_ra_arcsec = columns[2]->values[r];
            s.sigma_dec_arcsec = columns[3]->values[r];
            s.on_star = std::isfinite(columns[6]->values[r]);
            const unsigned flags =
                static_cast<unsigned>(std::lround(columns[7]->values[r]));
            s.spoiled = (flags & (k_src_edge | k_src_saturated |
                k_src_blended)) != 0;
            measured += std::isfinite(s.ra_deg) ? 1 : 0;
        }
        {
            // The pixel scale, from 1 pixel's step at the frame's middle.
            double ra = 0.0;
            double dec = 0.0;
            pixel_to_sky(frame.wcs, 0.5 * (frame.width - 1) + 1.0,
                0.5 * (frame.height - 1), ra, dec);
            const double scale = 3600.0 * sky_separation_deg(
                frame.field.ra_deg, frame.field.dec_deg, ra, dec);
            frame.chance = chance_sources(measured, frame.width,
                frame.height, scale, request.match.least_radius_arcsec);
        }
        frames.push_back(std::move(frame));
    }
    std::sort(frames.begin(), frames.end(),
        [](const Frame &a, const Frame &b) {
            return a.when.ns < b.when.ns;
        });

    // How faint to look: the deepest frame's limit plus 1, unless told.
    Screen_options screen;
    std::string faintest_text = "no limit";
    if (request.every) {
        // No limit.
    } else if (request.faintest) {
        screen.faintest_v = *request.faintest;
        faintest_text = "V " + number_text(*request.faintest, 1) +
            ", from the command line";
    } else {
        double deepest = std::nan("");
        for (const Frame &frame : frames) {
            if (frame.limiting_mag && !(deepest >= *frame.limiting_mag)) {
                deepest = *frame.limiting_mag;
            }
        }
        if (std::isfinite(deepest)) {
            screen.faintest_v = deepest + 1.0;
            faintest_text = "V " + number_text(screen.faintest_v, 1) +
                ", the deepest frame's limiting magnitude plus 1";
        } else {
            screen.faintest_v = 20.0;
            faintest_text = "V 20.0, the default with no limiting "
                "magnitude in hand";
        }
    }

    const Leap_table leap = best_leap_table(request.data_dir);
    const Orbit_catalog catalog = request.copy_path.empty() ?
        read_orbit_file(request.orbit_path) :
        load_orbit_catalog(request.orbit_path, request.copy_path);

    // Screening at the first, middle and last frame; an object is a
    // candidate if any of the 3 keeps it. Its margin and the reach kept
    // for near-Earth objects are far wider than a night's motion.
    std::vector<long> candidates;
    {
        std::vector<std::size_t> at = {0, frames.size() / 2,
            frames.size() - 1};
        std::sort(at.begin(), at.end());
        at.erase(std::unique(at.begin(), at.end()), at.end());
        for (const std::size_t i : at) {
            const Frame &frame = frames[i];
            const Geodetic *site = frame.site ? &*frame.site : nullptr;
            const Observer observer =
                approximate_observer(frame.when, site, leap);
            for (const Screen_candidate &c : screen_two_body(catalog,
                observer, nullptr, frame.field, screen)) {
                candidates.push_back(c.index);
            }
        }
        std::sort(candidates.begin(), candidates.end());
        candidates.erase(std::unique(candidates.begin(), candidates.end()),
            candidates.end());
    }

    const std::unique_ptr<Ephemeris> jpl =
        open_assist_ephemeris(planets, asteroids);
    // The Earth's rotation for each frame, when the data folder's file
    // reaches its date.
    std::optional<Eop_table> eop;
    const std::string eop_path =
        data_path(request.data_dir, "finals2000A.daily");
    if (std::filesystem::exists(eop_path)) {
        std::ifstream in(eop_path);
        std::stringstream text;
        text << in.rdbuf();
        eop = Eop_table::from_finals(text.str());
    }
    const double k_motion_minutes = 10.0;
    std::vector<Precise_observer> now;
    std::vector<Precise_observer> later;
    long with_rotation = 0;
    long suspect = 0;
    bool leap_confirmed = true;
    for (const Frame &frame : frames) {
        Earth_orientation rotation;
        if (eop) {
            if (const auto value = eop->lookup(frame.when)) {
                rotation = value->orientation;
                ++with_rotation;
            }
        }
        const Geodetic *site = frame.site ? &*frame.site : nullptr;
        now.push_back(precise_observer(*jpl, frame.when, site, leap,
            rotation));
        later.push_back(precise_observer(*jpl,
            add_seconds(frame.when, 60.0 * k_motion_minutes), site, leap,
            rotation));
        leap_confirmed = leap_confirmed && now.back().leap_seconds_confirmed;
        suspect += frame.suspect ? 1 : 0;
    }

    // Each object's place at each frame, and the source that answers.
    struct Sighting {
        std::size_t frame = 0;
        Known_prediction predicted;
        double x = 0.0;
        double y = 0.0;
        Known_match match;
        long track_at = -1;         // its place in the object's track
        bool trailed = false;       // measured as the trail of its motion
        double trail_arcsec = 0.0;  // the trail's length on the sky
    };
    struct Object {
        long index = 0;
        bool from_api = false;      // its orbit is the MPC API's
        std::vector<Sighting> sightings;    // frames it is predicted on
        std::vector<Known_measurement> track;
        int judged = 0;
        Object_summary summary;
        long found = 0;
        long none = 0;
        long aside = 0;
        long not_integrated = 0;
        // How many sources chance alone would put in the circles drawn
        // for this object, from each frame's own density of sources.
        double chance = 0.0;
    };
    std::vector<Object> objects;
    // The MPC's API gives the orbit file's orbits with every digit. It is
    // asked only when the observatory file turns it on; what it answered
    // before is used either way.
    Curl_http mpc_http;
    Mpc_orbit_settings mpc_settings;
    mpc_settings.online = obs.mpc.online;
    mpc_settings.url = obs.mpc.url;
    mpc_settings.dir = request.data_dir + "/mpc_orb";
    mpc_settings.max_age_days = obs.mpc.orbit_max_age_days.value_or(30.0);
    Mpc_orbits mpc_orbits(mpc_http, mpc_settings);
    constexpr std::size_t k_most_asked = 500;
    const bool ask_mpc = request.mpc_orbits &&
        candidates.size() <= k_most_asked;
    long orbits_from_api = 0;
    std::vector<std::string> mpc_notes;
    for (const long index : candidates) {
        const Orbit_record &record =
            catalog.records[static_cast<std::size_t>(index)];
        Object object;
        object.index = index;
        Elements elements = elements_of(record);
        if (ask_mpc) {
            std::string note;
            if (const auto orbit = mpc_orbits.get(record.packed, note)) {
                elements = orbit->elements;
                object.from_api = true;
                ++orbits_from_api;
            }
            if (!note.empty() && mpc_notes.size() < 3 &&
                std::find(mpc_notes.begin(), mpc_notes.end(), note) ==
                mpc_notes.end()) {
                mpc_notes.push_back(note);
            }
        }
        std::vector<Known_prediction> places;
        try {
            places = predict_for_frames(*jpl, elements, record.h,
                record.g, now, later, k_motion_minutes);
        } catch (const std::exception &) {
            // An orbit the integration cannot start from: its epoch is
            // outside JPL's files, or it is not an ellipse.
            object.not_integrated = static_cast<long>(frames.size());
            objects.push_back(std::move(object));
            continue;
        }
        for (std::size_t f = 0; f < frames.size(); ++f) {
            const Frame &frame = frames[f];
            if (!places[f].done) {
                ++object.not_integrated;
                continue;
            }
            Sighting s;
            s.frame = f;
            s.predicted = places[f];
            if (!sky_to_pixel(frame.wcs, s.predicted.at.ra_deg,
                s.predicted.at.dec_deg, s.x, s.y) || s.x < 0.0 ||
                s.y < 0.0 || s.x > frame.width - 1.0 ||
                s.y > frame.height - 1.0) {
                continue;       // not on this frame
            }
            s.match = match_known(s.predicted.at.ra_deg,
                s.predicted.at.dec_deg, s.predicted.pa_deg, frame.sources,
                request.match);
            object.chance += frame.chance;
            object.sightings.push_back(s);
        }
        objects.push_back(std::move(object));
    }

    // With the frames at hand, every source that answered is measured
    // again as the trail the object's motion left during the exposure:
    // the frame's star shape drawn along a segment whose length and
    // direction come from the orbit (known_trail.hpp). A place where that
    // fit fails keeps its star fit.
    struct Refit_count {
        long frames = 0;
        long no_frame = 0;
        long trailed = 0;
        long kept_star = 0;
        std::vector<std::string> notes;
    };
    Refit_count refit;
    if (!request.frame_dirs.empty()) {
        // Which sightings lie on which frame.
        std::vector<std::vector<std::pair<std::size_t, std::size_t>>>
            on_frame(frames.size());
        for (std::size_t o = 0; o < objects.size(); ++o) {
            for (std::size_t i = 0; i < objects[o].sightings.size(); ++i) {
                const Sighting &s = objects[o].sightings[i];
                if (s.match.status == Match_status::Found) {
                    on_frame[s.frame].emplace_back(o, i);
                }
            }
        }
        std::vector<std::size_t> wanted;
        for (std::size_t f = 0; f < frames.size(); ++f) {
            if (!on_frame[f].empty()) {
                wanted.push_back(f);
            }
        }
        std::mutex tally;
        // Several frames at once: 1 frame's work leaves most cores idle
        // (design-extraction-solving.md, section 10.1).
        parallel_ranges(static_cast<long>(wanted.size()),
            std::min<unsigned>(8, thread_limit()),
            [&](long begin, long end) {
            for (long w = begin; w < end; ++w) {
                Frame &frame = frames[wanted[static_cast<std::size_t>(w)]];
                const auto &places =
                    on_frame[wanted[static_cast<std::size_t>(w)]];
                long trailed = 0;
                long kept_star = 0;
                std::string note;
                bool had_frame = false;
                try {
                    // The frame of a table: the table's name with its
                    // ending taken off, in 1 of the folders given.
                    std::string stem = frame.name;
                    for (const char *ending : {".sky.fits", ".sources.fits",
                        ".fits", ".fit"}) {
                        const std::string e = ending;
                        if (stem.size() > e.size() && stem.compare(
                            stem.size() - e.size(), e.size(), e) == 0) {
                            stem.erase(stem.size() - e.size());
                            break;
                        }
                    }
                    std::string frame_path;
                    for (const std::string &dir : request.frame_dirs) {
                        for (const char *ending : {".fits", ".fit"}) {
                            const std::string candidate =
                                dir + "/" + stem + ending;
                            if (frame_path.empty() &&
                                candidate != frame.path &&
                                readable(candidate)) {
                                frame_path = candidate;
                            }
                        }
                    }
                    if (frame_path.empty()) {
                        throw std::runtime_error("no frame named " + stem +
                            ".fits in the folders given");
                    }
                    if (frame.pixel[0].size() != frame.sources.size() ||
                        frame.pixel[6].size() != frame.sources.size()) {
                        throw std::runtime_error("the table lacks its "
                            "sources' detector positions");
                    }
                    const Extraction e = run_extraction(frame_path,
                        request.dialects_option, "", 0.0, 0.0, "moffat",
                        Background_options(), Find_options(), Psf_options(),
                        Measure_options(), false);
                    const Prepared_frame &p = e.p;
                    if (p.frame.image.width != frame.width ||
                        p.frame.image.height != frame.height) {
                        throw std::runtime_error(frame_path + " is not "
                            "the size of the frame the table was made "
                            "from");
                    }
                    had_frame = true;
                    const Frame_view view = make_frame_view(p.frame.image,
                        p.layout ? &*p.layout : nullptr, p.bad.empty() ?
                        nullptr : &p.bad, p.saturation ?
                        static_cast<float>(*p.saturation) :
                        std::numeric_limits<float>::infinity(),
                        p.detection, p.background, e.gain);
                    for (const auto &place : places) {
                        Sighting &s =
                            objects[place.first].sightings[place.second];
                        const std::size_t row =
                            static_cast<std::size_t>(s.match.row);
                        const double length = s.predicted
                            .rate_arcsec_per_min * frame.exposure_s / 60.0;
                        const double old_flux = frame.pixel[5][row];
                        const Trail_on_frame trail = std::isfinite(length) ?
                            trail_on_frame(frame.wcs,
                            s.predicted.at.ra_deg, s.predicted.at.dec_deg,
                            s.predicted.pa_deg, length) : Trail_on_frame();
                        if (!trail.ok || !(old_flux > 0.0)) {
                            ++kept_star;
                            continue;
                        }
                        const Fit_result fit = fit_known_trail(view, e.psf,
                            frame.pixel[0][row], frame.pixel[1][row],
                            old_flux, trail.length_px, trail.angle_deg);
                        // A fit that worked must also be of the source
                        // the table found: about as much light, and not
                        // further off than half the trail and a star's
                        // width. Anything else is noise or a neighbor.
                        const double moved = std::hypot(
                            fit.x - frame.pixel[0][row],
                            fit.y - frame.pixel[1][row]);
                        if (!fit.ok() || !(fit.flux > 0.5 * old_flux) ||
                            moved > 0.5 * trail.length_px +
                            e.psf.median_fwhm) {
                            ++kept_star;
                            continue;
                        }
                        const Fit_on_sky before = fit_on_sky(frame.wcs,
                            frame.pixel[0][row], frame.pixel[1][row],
                            frame.pixel[2][row], frame.pixel[3][row],
                            frame.pixel[4][row]);
                        const Fit_on_sky after = fit_on_sky(frame.wcs,
                            fit.x, fit.y, fit.sigma_x, fit.sigma_y,
                            fit.rho);
                        Known_source &source = frame.sources[row];
                        source.ra_deg = after.ra_deg;
                        source.dec_deg = after.dec_deg;
                        source.sigma_ra_arcsec = exchange_fit_part(
                            source.sigma_ra_arcsec, frame.position_factor,
                            before.var_ra, after.var_ra);
                        source.sigma_dec_arcsec = exchange_fit_part(
                            source.sigma_dec_arcsec, frame.position_factor,
                            before.var_dec, after.var_dec);
                        if (std::isfinite(frame.mag[row])) {
                            const double k_mag = 2.5 / std::log(10.0);
                            const double was = k_mag *
                                frame.pixel[6][row] / old_flux;
                            const double now_is = k_mag * fit.sigma_flux /
                                fit.flux;
                            frame.mag[row] -=
                                2.5 * std::log10(fit.flux / old_flux);
                            frame.sigma_mag[row] = exchange_fit_part(
                                frame.sigma_mag[row],
                                frame.brightness_factor, was * was,
                                now_is * now_is);
                        }
                        s.match.residual = residual_of(
                            s.predicted.at.ra_deg, s.predicted.at.dec_deg,
                            s.predicted.pa_deg, source);
                        s.trailed = true;
                        s.trail_arcsec = length;
                        ++trailed;
                    }
                } catch (const std::exception &e) {
                    note = frame.name + ": " + e.what();
                    kept_star = static_cast<long>(places.size()) - trailed;
                }
                const std::lock_guard<std::mutex> lock(tally);
                refit.frames += had_frame ? 1 : 0;
                refit.no_frame += had_frame ? 0 : 1;
                refit.trailed += trailed;
                refit.kept_star += kept_star;
                if (!note.empty() && refit.notes.size() < 5) {
                    refit.notes.push_back(note);
                }
            }
        });
    }

    // Each object's track from the sources that answered, judged.
    for (Object &object : objects) {
        for (Sighting &s : object.sightings) {
            const Frame &frame = frames[s.frame];
            if (s.match.status == Match_status::Found) {
                Known_measurement m;
                m.minutes = seconds_between(frames.front().when,
                    frame.when) / 60.0;
                m.rate_arcsec_per_min = s.predicted.rate_arcsec_per_min;
                m.residual = s.match.residual;
                s.track_at = static_cast<long>(object.track.size());
                object.track.push_back(m);
                ++object.found;
            } else if (s.match.status == Match_status::NotFound) {
                ++object.none;
            } else {
                ++object.aside;
            }
        }
        if (object.not_integrated ==
            static_cast<long>(frames.size())) {
            continue;       // never integrated: nothing to judge
        }
        object.judged = judge_track(object.track, request.track);
        object.summary = summarize_object(object.track,
            request.match.prediction_sigma_arcsec);
    }
    // A track too short to be judged is listed and left out of the
    // night's sums: 1 or 2 positions cannot show that they belong to the
    // object, and chance puts a source in a circle now and then.
    std::vector<std::vector<Known_measurement>> tracks;
    long on_some_frame = 0;
    long dropped = 0;
    long not_integrated = 0;
    long unjudged = 0;
    for (const Object &object : objects) {
        if (object.judged >= 0) {
            tracks.push_back(object.track);
        } else if (!object.track.empty()) {
            ++unjudged;
        }
        on_some_frame += object.sightings.empty() ? 0 : 1;
        dropped += object.judged > 0 ? object.judged : 0;
        not_integrated += object.not_integrated > 0 ? 1 : 0;
    }
    const Night_summary night = summarize_night(tracks,
        request.match.prediction_sigma_arcsec);

    std::printf("%-22s%zu from %s%s\n", "orbits", catalog.records.size(),
        request.orbit_path.c_str(),
        catalog.from_binary_copy ? " (binary copy)" : "");
    std::printf("%-22s%zu, %s to %s UTC\n", "frames", frames.size(),
        format_utc(frames.front().when, 0).c_str(),
        format_utc(frames.back().when, 0).c_str());
    std::printf("%-22s%s\n", "observer", frames.front().site_text.c_str());
    std::printf("%-22s%s\n", "faintest kept", faintest_text.c_str());
    std::printf("%-22s%s\n", "integrated by", jpl->description().c_str());
    std::printf("%-22sUT1 - UTC from the data folder for %ld of %zu "
        "frames, taken as 0 for the rest\n", "Earth's rotation",
        with_rotation, frames.size());
    std::printf("%-22sa source within %.1f sigma of a prediction, the "
        "orbit's own taken as %.2f\",\n%-22sand never under %.1f\" or "
        "over %.1f\"\n", "what answers", request.match.sigmas,
        request.match.prediction_sigma_arcsec, "",
        request.match.least_radius_arcsec,
        request.match.largest_radius_arcsec);
    std::printf("%-22s%zu screened, %ld predicted on at least 1 frame\n",
        "objects", objects.size(), on_some_frame);
    if (not_integrated > 0) {
        std::printf("%-22s%ld could not be integrated for some or all "
            "frames\n", "", not_integrated);
    }
    if (suspect > 0) {
        std::printf("%-22s%ld of the frames have their timing marked "
            "suspect\n", "note", suspect);
    }
    if (!leap_confirmed) {
        std::printf("%-22sthe leap second table does not reach these "
            "dates; 'objectica data fetch leap' brings it up to date\n",
            "note");
    }

    std::printf("\nResiduals are measured less predicted, in arcseconds; "
        "0 is agreement.\n");
    std::printf("%-13s %5s %6s %5s %4s %4s %4s %4s %4s %7s %7s %6s %6s "
        "%7s %7s %8s %5s\n", "object", "V", "\"/min", "pa", "on", "fnd",
        "none", "asid", "drop", "dRA", "dDec", "sRA", "sDec", "along",
        "across", "clock s", "chnc");
    for (const Object &object : objects) {
        if (object.sightings.empty()) {
            continue;
        }
        const Orbit_record &record =
            catalog.records[static_cast<std::size_t>(object.index)];
        const Known_prediction &first = object.sightings.front().predicted;
        const Object_summary &s = object.summary;
        char mag[16] = "    -";
        if (std::isfinite(first.at.v_mag)) {
            std::snprintf(mag, sizeof mag, "%5.1f", first.at.v_mag);
        }
        const auto cell = [](double v, int width, int decimals) {
            char text[24];
            if (std::isfinite(v)) {
                std::snprintf(text, sizeof text, "%+*.*f", width, decimals,
                    v);
            } else {
                std::snprintf(text, sizeof text, "%*s", width, "-");
            }
            return std::string(text);
        };
        char drop[16] = "   -";
        if (object.judged >= 0) {
            std::snprintf(drop, sizeof drop, "%4d", object.judged);
        }
        std::printf("%-13s %s %6.3f %5.1f %4zu %4ld %4ld %4ld %s %s %s "
            "%s %s %s %s %s %5.2f\n", readable_designation(record).c_str(),
            mag, first.rate_arcsec_per_min, first.pa_deg,
            object.sightings.size(), object.found, object.none,
            object.aside, drop,
            cell(s.mean_ra_arcsec, 7, 3).c_str(),
            cell(s.mean_dec_arcsec, 7, 3).c_str(),
            cell(s.scatter_ra_arcsec, 6, 3).c_str(),
            cell(s.scatter_dec_arcsec, 6, 3).c_str(),
            cell(s.mean_along_arcsec, 7, 3).c_str(),
            cell(s.mean_across_arcsec, 7, 3).c_str(),
            cell(s.clock_s, 8, 1).c_str(), object.chance);
    }
    std::printf("on: frames the object is predicted on; fnd, none, asid: "
        "found, not found, set\naside (crowded, on a star, or spoiled); "
        "drop: dropped from the track, '-' when\nfewer than %d were found "
        "and the track could not be judged; chnc: how many\nsources chance "
        "alone would put in this object's circles\n", request.track.least);
    if (request.mpc_orbits) {
        const long total = static_cast<long>(candidates.size());
        if (!ask_mpc) {
            std::printf("\n%-22sthe orbit file's: %ld candidates are more "
                "than the %zu the MPC's API is asked for\n", "orbits",
                total, k_most_asked);
        } else {
            std::printf("\n%-22s%ld of %ld from the MPC's API (%ld asked "
                "for now, the rest kept from before); %ld from the orbit "
                "file\n", "orbits", orbits_from_api, total,
                mpc_orbits.fetched(), total - orbits_from_api);
        }
        for (const std::string &note : mpc_notes) {
            std::printf("%-22s%s\n", "", note.c_str());
        }
    }
    if (!request.frame_dirs.empty()) {
        std::printf("\n%-22s%ld position%s on %ld frame%s measured as the "
            "trail of the object's motion\n", "as trails", refit.trailed,
            refit.trailed == 1 ? "" : "s", refit.frames,
            refit.frames == 1 ? "" : "s");
        if (refit.kept_star > 0) {
            std::printf("%-22s%ld position%s kept as measured in the "
                "table: the trail fit failed, or\n%-22sthe frame was not "
                "to be had (%ld frame%s)\n", "", refit.kept_star,
                refit.kept_star == 1 ? "" : "s", "", refit.no_frame,
                refit.no_frame == 1 ? "" : "s");
        }
        for (const std::string &note : refit.notes) {
            std::printf("%-22s%s\n", "", note.c_str());
        }
    } else {
        std::printf("\n%-22sno frames given (--frames): positions are the "
            "tables' own, which fit\n%-22sa moving object as a star and "
            "claim too little along its motion\n", "as stars", "");
    }
    std::printf("\n%-22s%d object%s, %d position%s kept, %ld dropped for "
        "disagreeing with their track\n", "measured", night.objects,
        night.objects == 1 ? "" : "s", night.measurements,
        night.measurements == 1 ? "" : "s", dropped);
    if (unjudged > 0) {
        std::printf("%-22s%ld more object%s with fewer than %d positions: "
            "listed above, and left out of\n%-22swhat follows\n", "",
            unjudged, unjudged == 1 ? "" : "s", request.track.least, "");
    }
    if (night.objects > 0) {
        std::printf("%-22sdRA %+.3f\"  dDec %+.3f\"", "mean of the objects",
            night.mean_ra_arcsec, night.mean_dec_arcsec);
        if (night.objects > 1) {
            std::printf(", differing from object to object by %.3f\" and "
                "%.3f\"", night.between_ra_arcsec, night.between_dec_arcsec);
        }
        std::printf("\n");
    }
    if (night.freedom > 0) {
        std::printf("%-22s%.2f times the uncertainties claimed, over %d "
            "degrees of freedom\n%-22s(1 is what honest claims give; each "
            "object's own mean is taken out first)\n", "scatter",
            night.ratio, night.freedom, "");
        if (night.implied_floor_arcsec > 0.0) {
            std::printf("%-22s%.3f\" added to every claim would bring "
                "that to 1\n", "", night.implied_floor_arcsec);
        }
    } else {
        std::printf("%-22sno object has 2 positions, so the scatter "
            "cannot be judged\n", "scatter");
    }
    if (std::isfinite(night.clock_s)) {
        std::printf("%-22s%+.1f s, give or take %.1f: what added to the "
            "frames' times would best\n%-22sexplain the residuals along "
            "the motion. An orbit's own error counts as %.2f\"\n%-22sand "
            "is not told from a clock error by 1 object\n", "clock",
            night.clock_s, night.sigma_clock_s, "",
            request.match.prediction_sigma_arcsec, "");
        if (night.clock_disagreement > 1.0) {
            std::printf("%-22sthe objects disagree about it by %.1f times "
                "what their uncertainties allow,\n%-22sand its uncertainty "
                "is widened by that\n", "", night.clock_disagreement, "");
        }
    }

    if (request.list) {
        std::printf("\n%-13s %-23s %10s %10s %8s %8s %-9s %7s %7s %7s %7s "
            "%6s\n", "object", "time (UTC)", "ra", "dec", "x", "y",
            "outcome", "dRA", "dDec", "along", "across", "mag");
        for (const Object &object : objects) {
            const Orbit_record &record =
                catalog.records[static_cast<std::size_t>(object.index)];
            for (const Sighting &s : object.sightings) {
                const Frame &frame = frames[s.frame];
                const bool has = s.match.row >= 0;
                const bool kept = s.track_at >= 0 && object.track[
                    static_cast<std::size_t>(s.track_at)].kept;
                const char *outcome = s.track_at >= 0 && !kept ?
                    "dropped" : match_status_name(s.match.status);
                if (has) {
                    std::printf("%-13s %-23s %10.5f %+10.5f %8.1f %8.1f "
                        "%-9s %+7.3f %+7.3f %+7.3f %+7.3f %6.2f\n",
                        readable_designation(record).c_str(),
                        format_utc(frame.when, 3).c_str(),
                        s.predicted.at.ra_deg, s.predicted.at.dec_deg, s.x,
                        s.y, outcome, s.match.residual.ra_arcsec,
                        s.match.residual.dec_arcsec,
                        s.match.residual.along_arcsec,
                        s.match.residual.across_arcsec,
                        frame.mag[static_cast<std::size_t>(s.match.row)]);
                } else {
                    std::printf("%-13s %-23s %10.5f %+10.5f %8.1f %8.1f "
                        "%-9s\n", readable_designation(record).c_str(),
                        format_utc(frame.when, 3).c_str(),
                        s.predicted.at.ra_deg, s.predicted.at.dec_deg, s.x,
                        s.y, outcome);
                }
            }
        }
    }

    if (!request.output.empty()) {
        // One row for each frame an object is predicted on.
        const char *k_text[] = {"OBJECT", "NAME", "FRAME", "UTC", "OUTCOME",
            "RIG", "CATALOG", "BAND", "ORBIT"};
        const int k_words = 9;
        const char *k_numbers[] = {"MJD", "PRED_RA", "PRED_DEC", "PRED_X",
            "PRED_Y", "RATE", "PA", "PRED_V", "DELTA", "R", "PHASE",
            "INSIDE", "ROW", "RA", "DEC", "SIGMA_RA", "SIGMA_DEC", "RES_RA",
            "RES_DEC", "RES_ALONG", "RES_ACROSS", "MAG", "SIGMA_MAG",
            "KEPT", "JUDGED", "EXPTIME", "RMSFIT", "NSTARS", "NEO",
            "NUMBERED", "TIMESUS", "TRAILED", "TRAIL", "SEEING"};
        const char *k_units[] = {"d", "deg", "deg", "pixel", "pixel",
            "arcsec/min", "deg", "mag", "au", "au", "deg", "", "", "deg",
            "deg", "arcsec", "arcsec", "arcsec", "arcsec", "arcsec",
            "arcsec", "mag", "mag", "", "", "s", "arcsec", "", "", "", "",
            "", "arcsec", "arcsec"};
        const int k_count = 34;
        Fits_table table;
        table.name = "KNOWN";
        for (const char *name : k_text) {
            Table_column column;
            column.name = name;
            column.is_text = true;
            table.columns.push_back(column);
        }
        for (int c = 0; c < k_count; ++c) {
            Table_column column;
            column.name = k_numbers[c];
            column.unit = k_units[c];
            column.integer = column.name == "INSIDE" ||
                column.name == "ROW" || column.name == "KEPT" ||
                column.name == "JUDGED" || column.name == "NEO" ||
                column.name == "NUMBERED" || column.name == "TIMESUS" ||
                column.name == "TRAILED";
            table.columns.push_back(column);
        }
        const double nan = std::nan("");
        for (const Object &object : objects) {
            const Orbit_record &record =
                catalog.records[static_cast<std::size_t>(object.index)];
            for (const Sighting &s : object.sightings) {
                const Frame &frame = frames[s.frame];
                const bool has = s.match.row >= 0;
                const bool kept = s.track_at >= 0 && object.track[
                    static_cast<std::size_t>(s.track_at)].kept;
                const std::size_t row = has ?
                    static_cast<std::size_t>(s.match.row) : 0;
                const Julian_date jd = utc_julian_date(frame.when);
                const std::string words[] = {record.packed,
                    readable_designation(record), frame.name,
                    format_utc(frame.when, 6), s.track_at >= 0 && !kept ?
                    "dropped" : match_status_name(s.match.status),
                    frame.rig, frame.catalog, frame.band,
                    object.from_api ? "api" : "file"};
                for (int c = 0; c < k_words; ++c) {
                    table.columns[static_cast<std::size_t>(c)].text
                        .push_back(words[c]);
                }
                const Residual &r = s.match.residual;
                const double numbers[] = {
                    (jd.day - 2400000.5) + jd.fraction,
                    s.predicted.at.ra_deg, s.predicted.at.dec_deg, s.x, s.y,
                    s.predicted.rate_arcsec_per_min, s.predicted.pa_deg,
                    s.predicted.at.v_mag, s.predicted.at.delta_au,
                    s.predicted.at.r_au, s.predicted.at.phase_deg,
                    static_cast<double>(s.match.inside),
                    static_cast<double>(s.match.row),
                    has ? frame.sources[row].ra_deg : nan,
                    has ? frame.sources[row].dec_deg : nan,
                    has ? r.sigma_ra_arcsec : nan,
                    has ? r.sigma_dec_arcsec : nan,
                    has ? r.ra_arcsec : nan, has ? r.dec_arcsec : nan,
                    has ? r.along_arcsec : nan, has ? r.across_arcsec : nan,
                    has ? frame.mag[row] : nan,
                    has ? frame.sigma_mag[row] : nan, kept ? 1.0 : 0.0,
                    object.judged >= 0 ? 1.0 : 0.0, frame.exposure_s,
                    frame.rms_fit, frame.stars,
                    record.is_near_earth() ? 1.0 : 0.0,
                    record.is_numbered() ? 1.0 : 0.0,
                    frame.suspect ? 1.0 : 0.0, s.trailed ? 1.0 : 0.0,
                    s.trailed ? s.trail_arcsec : nan, frame.seeing};
                for (int c = 0; c < k_count; ++c) {
                    table.columns[static_cast<std::size_t>(k_words + c)]
                        .values
                        .push_back(numbers[c]);
                }
            }
        }
        std::vector<Card> cards;
        const auto number_card = [&](const char *key, double value,
            const char *comment) {
            Card card;
            card.key = key;
            card.value = std::isfinite(value) ? number_text(value, 4) : "";
            card.comment = comment;
            if (std::isfinite(value)) {
                cards.push_back(card);
            }
        };
        number_card("OBJNFRAM", static_cast<double>(frames.size()),
            "frames searched");
        number_card("OBJKNOBJ", night.objects, "objects measured");
        number_card("OBJKNPOS", night.measurements, "positions kept");
        number_card("OBJKPSIG", request.match.prediction_sigma_arcsec,
            "[arcsec] taken as the orbits' own error");
        number_card("OBJKRATI", night.ratio,
            "scatter over claimed uncertainty; 1 is right");
        number_card("OBJKFLOR", night.implied_floor_arcsec,
            "[arcsec] floor that would bring it to 1");
        number_card("OBJKCLOK", night.clock_s,
            "[s] to add to the frames' times");
        number_card("OBJKCLSG", night.sigma_clock_s,
            "[s] uncertainty of the clock offset");
        const std::vector<std::string> history = {
            "Objectica known --measure: predicted places from " +
            jpl->description(),
            "orbits from " +
            std::filesystem::path(request.orbit_path).filename().string(),
            "residuals are measured less predicted; RES_RA is times "
            "cos(dec)",
            "TRAILED 1: measured as a trail of length TRAIL along PA, "
            "not as a star",
            "ORBIT: 'api' for an orbit from the MPC's API, 'file' for the "
            "orbit file's",
            "KEPT 1: found and not dropped. JUDGED 1: the object had "
            "enough positions",
            "for its track to be tested; only those enter the header's "
            "sums"};
        write_fits_table(request.output, Header(), cards, history, table);
        std::printf("\n%-22s%s (%zu rows)\n", "table written",
            request.output.c_str(), table.columns.front().text.size());
    }
    return EXIT_SUCCESS;
}

// Lists the catalogued minor planets predicted in a field (screening,
// then precise places unless --screen); with --measure or more than 1
// table, looks for them among a night's solved source tables.
int
cmd_known(int argc, char **argv)
{
    using namespace objectica;
    std::string path;
    std::string orbits_option;
    std::string copy_path;
    std::string dialects_option;
    std::string observatory_option;
    std::string date_option;
    std::string output;
    std::optional<double> ra;
    std::optional<double> dec;
    std::optional<double> radius;
    std::optional<double> faintest;
    bool every = false;
    bool geocenter = false;
    std::vector<std::string> frame_dirs;
    bool mpc_orbits = false;
    bool screen_only = false;
    bool measure = false;
    bool list = false;
    std::vector<std::string> more_paths;
    Match_options match_options;
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        const bool has_value = i + 1 < argc;
        if (arg == "--screen") {
            screen_only = true;
        } else if (arg == "--measure") {
            measure = true;
        } else if (arg == "--list") {
            list = true;
        } else if (arg == "--search" && has_value) {
            match_options.least_radius_arcsec = std::atof(argv[++i]);
        } else if (arg == "--orbit-sigma" && has_value) {
            match_options.prediction_sigma_arcsec = std::atof(argv[++i]);
        } else if (arg == "--orbits" && has_value) {
            orbits_option = argv[++i];
        } else if (arg == "--copy" && has_value) {
            copy_path = argv[++i];
        } else if (arg == "--dialects" && has_value) {
            dialects_option = argv[++i];
        } else if (arg == "--observatory" && has_value) {
            observatory_option = argv[++i];
        } else if (arg == "--date" && has_value) {
            date_option = argv[++i];
        } else if (arg == "--ra" && has_value) {
            ra = std::atof(argv[++i]);
        } else if (arg == "--dec" && has_value) {
            dec = std::atof(argv[++i]);
        } else if (arg == "--radius" && has_value) {
            radius = std::atof(argv[++i]);
        } else if (arg == "--faintest" && has_value) {
            faintest = std::atof(argv[++i]);
        } else if (arg == "--all") {
            every = true;
        } else if (arg == "--geocenter") {
            geocenter = true;
        } else if (arg == "--frames" && has_value) {
            frame_dirs.push_back(argv[++i]);
        } else if (arg == "--mpc-orbits") {
            mpc_orbits = true;
        } else if (arg == "-o" && has_value) {
            output = argv[++i];
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "objectica known: unknown option '" << arg
                      << "'\n";
            return EXIT_FAILURE;
        } else if (path.empty()) {
            path = arg;
        } else {
            more_paths.push_back(arg);
        }
    }
    // More than 1 table is a night to measure.
    measure = measure || !more_paths.empty();
    if (measure && (screen_only || ra || dec || radius ||
        !date_option.empty() || path.empty())) {
        std::cerr << "objectica known: measuring takes solved source "
                     "tables and none of --screen, --date, --ra, --dec "
                     "and --radius\n";
        return EXIT_FAILURE;
    }
    match_options.largest_radius_arcsec = std::max(
        match_options.largest_radius_arcsec,
        match_options.least_radius_arcsec);
    if (!(match_options.least_radius_arcsec > 0.0) ||
        !(match_options.prediction_sigma_arcsec >= 0.0)) {
        std::cerr << "objectica known: --search must be above 0 and "
                     "--orbit-sigma not under 0\n";
        return EXIT_FAILURE;
    }
    const bool field_named = ra && dec && radius;
    if ((ra || dec || radius) && !field_named) {
        std::cerr << "objectica known: --ra, --dec and --radius go "
                     "together\n";
        return EXIT_FAILURE;
    }
    if (path.empty() && !(field_named && !date_option.empty())) {
        std::cerr << "Usage: objectica known [--orbits <MPCORB.DAT or .gz>] "
                     "[--copy <binary copy>]\n"
                     "           [--faintest <V> | --all] [--date <UTC>] "
                     "[--geocenter]\n"
                     "           [--ra <deg> --dec <deg> --radius <deg>] "
                     "[-o <table.tsv>]\n"
                     "           [--screen] [--observatory <file>] "
                     "[--dialects <table>]\n"
                     "           [<frame or sources.fits>]\n"
                     "Lists the catalogued minor planets predicted in a "
                     "frame's field at its\n"
                     "time. Every orbit is screened by two-body motion, and "
                     "each candidate is\n"
                     "then placed by integrating its orbit with ASSIST over "
                     "JPL's files, which\n"
                     "'objectica data fetch jpl' installs. --screen stops "
                     "after the screening.\n"
                     "With no frame, name the field and the date.\n"
                     "\n"
                     "       objectica known --measure [--list] "
                     "[-o <known.fits>]\n"
                     "           [--search <arcsec>] "
                     "[--orbit-sigma <arcsec>]\n"
                     "           [--frames <folder>]... "
                     "<sources.fits> [<sources.fits>...]\n"
                     "Looks for each predicted object among the sources of "
                     "a night's solved\n"
                     "tables ('objectica solve -o'), holds the candidates "
                     "of a night to each\n"
                     "other, and reports the residuals, what they say of "
                     "the clock, and whether\n"
                     "the uncertainties claimed are borne out. -o writes "
                     "the KNOWN table, and\n"
                     "--list prints every position. More than 1 table "
                     "implies --measure.\n"
                     "--frames names a folder holding the frames the tables "
                     "were made from\n"
                     "(a table's name with .sky.fits or .sources.fits "
                     "replaced by .fits). Each\n"
                     "object found is then measured again as the trail its "
                     "motion left during\n"
                     "the exposure, which is what a moving object's "
                     "position and uncertainty\n"
                     "should come from. --mpc-orbits takes each "
                     "candidate's orbit from the MPC's\n"
                     "API, which gives every digit where the orbit file "
                     "rounds; the API is asked\n"
                     "only if the observatory file's mpc section turns it "
                     "on, and what it\n"
                     "answered before is used either way.\n";
        return EXIT_FAILURE;
    }
    Observatory obs;
    const std::string obs_path = find_observatory(observatory_option);
    if (!obs_path.empty()) {
        obs = load_observatory(obs_path);
    }
    const std::string data_dir = find_data_dir("", obs.data.dir);
    bool orbits_from_data = false;
    const std::string orbit_path =
        find_orbit_file(orbits_option, data_dir, orbits_from_data);
    if (orbit_path.empty()) {
        // A stage that lacks its data says which file and how to get it.
        std::cerr << "objectica known: the MPC's orbit file "
                     "(MPCORB.DAT.gz, about 95 MB) is not installed in "
                  << data_dir << "\n"
                     "fetch it with 'objectica data fetch orbits', or name "
                     "a copy with --orbits or $OBJECTICA_ORBITS\n";
        return EXIT_FAILURE;
    }
    if (orbits_from_data && copy_path.empty()) {
        // The data folder's file gets its binary copy beside it.
        copy_path = data_path(data_dir, "MPCORB.objorb");
    }
    if (measure) {
        Measure_request request;
        request.paths.push_back(path);
        request.paths.insert(request.paths.end(), more_paths.begin(),
            more_paths.end());
        request.orbit_path = orbit_path;
        request.copy_path = copy_path;
        request.data_dir = data_dir;
        request.dialects_option = dialects_option;
        request.output = output;
        request.faintest = faintest;
        request.every = every;
        request.geocenter = geocenter;
        request.list = list;
        request.frame_dirs = frame_dirs;
        request.mpc_orbits = mpc_orbits;
        request.match = match_options;
        return known_measure(request, obs);
    }

    // What the frame says: its size, its solution if it has one, its
    // pointing, its time and its site.
    Header header;
    int frame_width = 0;
    int frame_height = 0;
    std::optional<Sky_wcs> wcs;
    std::optional<Utc_time> when;
    std::string when_source;
    std::optional<Geodetic> site;
    std::string site_text = "the Earth's center";
    std::optional<double> limiting_mag;
    Screen_field field;
    std::string field_source;
    std::vector<std::string> notes;
    if (!path.empty()) {
        try {
            read_fits_table(path, "SOURCES", header);
            const auto width = header.number("OBJWIDTH");
            const auto height = header.number("OBJHEIGH");
            if (width && height) {
                frame_width = static_cast<int>(*width);
                frame_height = static_cast<int>(*height);
            }
        } catch (const std::runtime_error &) {
            const Fits_frame frame = read_frame(path, false);
            header = frame.header;
            frame_width = static_cast<int>(frame.image.width);
            frame_height = static_cast<int>(frame.image.height);
        }
        const Dialect_table table =
            load_dialect_table(find_dialect_table(dialects_option));
        const Frame_meta meta = resolve_frame_meta(header, table);
        const Rig_identity rig = identify_rig(obs, meta, frame_width,
            frame_height, read_archive_path(obs.archive,
            std::filesystem::absolute(path).lexically_normal().string()));
        const Frame_timing timing = resolve_timing(meta, rig.settings);
        if (timing.mid_exposure) {
            when = timing.mid_exposure;
            when_source = "mid-exposure, from the frame";
            if (timing.suspect) {
                notes.push_back("the frame's timing is marked suspect");
            }
        }
        const Site_result where = resolve_site(meta, obs, rig.settings);
        if (where.site != nullptr && !geocenter) {
            Geodetic g;
            g.east_longitude = where.site->longitude_deg * k_pi / 180.0;
            g.latitude = where.site->latitude_deg * k_pi / 180.0;
            // The observatory file's height is above sea level and this
            // wants it above the ellipsoid; the tens of meters between
            // them are far below what screening can see.
            g.height_m = where.site->elevation_m;
            site = g;
            site_text = "site " + where.site->name;
        } else if (!geocenter) {
            notes.push_back("the frame's site is not known, so the "
                "observer is put at the Earth's center and the margin "
                "widened to cover it");
        }
        limiting_mag = header.number("OBJLIMAG");
        wcs = wcs_from_header(header);
        if (wcs && frame_width > 0 && frame_height > 0 && !field_named) {
            // The circle about the frame's middle that reaches its corners.
            const double cx = 0.5 * (frame_width - 1);
            const double cy = 0.5 * (frame_height - 1);
            pixel_to_sky(*wcs, cx, cy, field.ra_deg, field.dec_deg);
            for (int corner = 0; corner < 4; ++corner) {
                double cra = 0.0;
                double cdec = 0.0;
                pixel_to_sky(*wcs,
                    (corner & 1) != 0 ? frame_width - 1.0 : 0.0,
                    (corner & 2) != 0 ? frame_height - 1.0 : 0.0, cra, cdec);
                field.radius_deg = std::max(field.radius_deg,
                    sky_separation_deg(field.ra_deg, field.dec_deg, cra,
                    cdec));
            }
            field_source = "the frame's plate solution";
        } else if (!field_named) {
            wcs.reset();
            const auto scale = pixel_scale_arcsec(meta);
            if (!meta.ra_deg || !meta.dec_deg || !scale ||
                frame_width <= 0 || frame_height <= 0) {
                throw std::runtime_error(path + ": no plate solution, and "
                    "the header lacks the pointing or the pixel scale; "
                    "name the field with --ra, --dec and --radius");
            }
            field.ra_deg = *meta.ra_deg;
            field.dec_deg = *meta.dec_deg;
            // The header's pointing can be off, so a tenth of a degree is
            // added to half the diagonal.
            field.radius_deg = 0.5 * std::hypot(frame_width, frame_height) *
                *scale / 3600.0 + 0.1;
            field_source = "the header's pointing and pixel scale, the "
                "frame not being solved; 0.1 degree added";
        }
    }
    if (field_named) {
        if (!(*radius > 0.0) || !(*radius <= 90.0) || !(*dec >= -90.0) ||
            !(*dec <= 90.0)) {
            std::cerr << "objectica known: the field named is not a place "
                         "on the sky\n";
            return EXIT_FAILURE;
        }
        wcs.reset();
        field.ra_deg = *ra;
        field.dec_deg = *dec;
        field.radius_deg = *radius;
        field_source = "the command line";
    }
    if (!date_option.empty()) {
        when = parse_utc(date_option);
        if (!when) {
            std::cerr << "objectica known: '" << date_option
                      << "' is not a date and time\n";
            return EXIT_FAILURE;
        }
        when_source = "the command line";
    }
    if (!when) {
        throw std::runtime_error(path + ": the frame gives no time; name "
            "one with --date");
    }

    Screen_options options;
    std::string faintest_text = "no limit";
    if (every) {
        // No limit.
    } else if (faintest) {
        options.faintest_v = *faintest;
        faintest_text = "V " + number_text(*faintest, 1) +
            ", from the command line";
    } else if (limiting_mag) {
        options.faintest_v = *limiting_mag + 1.0;
        faintest_text = "V " + number_text(options.faintest_v, 1) +
            ", the frame's limiting magnitude plus 1";
    } else {
        options.faintest_v = 20.0;
        faintest_text = "V 20.0, the default with no limiting magnitude "
            "in hand";
    }

    // Leap seconds: the table compiled in, or the data folder's when its
    // bulletin vouches further.
    const Leap_table leap = best_leap_table(data_dir);
    const Geodetic *site_ptr = site ? &*site : nullptr;
    const Observer observer = approximate_observer(*when, site_ptr, leap);
    Utc_time after = *when;
    after.ns += 600LL * 1000000000LL;
    const Observer later = approximate_observer(after, site_ptr, leap);

    const auto started = std::chrono::steady_clock::now();
    const Orbit_catalog catalog = copy_path.empty() ?
        read_orbit_file(orbit_path) :
        load_orbit_catalog(orbit_path, copy_path);
    const double load_seconds = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - started).count();
    const auto screen_started = std::chrono::steady_clock::now();
    const std::vector<Screen_candidate> found =
        screen_two_body(catalog, observer, &later, field, options);
    const double screen_seconds = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - screen_started).count();

    // Stage 2: each candidate's orbit is taken up from its epoch by ASSIST
    // and seen from the site. A build without ASSIST says so and lists the
    // screening; a build with it and without JPL's files stops, since a
    // screening position passed off as a precise one would mislead.
    struct Refined {
        Sky_prediction at;
        double rate = std::nan("");
        double pa = std::nan("");
        double shift_arcsec = std::nan("");     // from the screening place
        bool done = false;
    };
    std::vector<Refined> refined(found.size());
    bool precise = false;
    std::string ephemeris_text;
    std::string rotation_text;
    double precise_seconds = 0.0;
    long not_integrated = 0;
    if (!screen_only && !assist_built_in()) {
        notes.push_back("this build has no ASSIST, so no orbit is "
            "integrated and these are screening positions");
    } else if (!screen_only) {
        const std::string planets = data_path(data_dir, "de440.bsp");
        const std::string asteroids = data_path(data_dir, "sb441-n16.bsp");
        std::string missing;
        for (const std::string &file : {planets, asteroids}) {
            if (!std::filesystem::exists(file)) {
                missing += (missing.empty() ? "" : " and ") + file;
            }
        }
        if (!missing.empty()) {
            std::cerr << "objectica known: precise positions need JPL's "
                         "planetary files (766 MB together), and "
                      << missing << " is not installed\n"
                         "fetch them with 'objectica data fetch jpl', or "
                         "pass --screen for the screening list alone\n";
            return EXIT_FAILURE;
        }
        const std::unique_ptr<Ephemeris> jpl =
            open_assist_ephemeris(planets, asteroids);
        ephemeris_text = jpl->description();
        // The Earth's rotation, when the data folder's file reaches the
        // date.
        Earth_orientation rotation;
        rotation_text = "UT1 - UTC and the pole taken as 0: the data "
            "folder has no IERS values for this date";
        const std::string eop_path = data_path(data_dir, "finals2000A.daily");
        if (std::filesystem::exists(eop_path)) {
            std::ifstream in(eop_path);
            std::stringstream text;
            text << in.rdbuf();
            const Eop_table eop = Eop_table::from_finals(text.str());
            if (const auto value = eop.lookup(*when)) {
                rotation = value->orientation;
                rotation_text = "UT1 - UTC " +
                    number_text(rotation.ut1_minus_utc, 4) + " s, " +
                    (value->predicted ? "predicted" : "measured") +
                    ", from " + eop_path;
            }
        }
        const auto precise_started = std::chrono::steady_clock::now();
        const Precise_observer now =
            precise_observer(*jpl, *when, site_ptr, leap, rotation);
        const Precise_observer then =
            precise_observer(*jpl, after, site_ptr, leap, rotation);
        if (!now.leap_seconds_confirmed) {
            notes.push_back("the leap second table does not reach this "
                "date; 'objectica data fetch leap' brings it up to date");
        }
        for (std::size_t i = 0; i < found.size(); ++i) {
            const Orbit_record &record = catalog.records[found[i].index];
            Refined &r = refined[i];
            try {
                const Orbit_start start =
                    orbit_start(*jpl, elements_of(record));
                Orbit_start arrived;
                r.at = predict_precise(*jpl, start, now, record.h, record.g,
                    &arrived);
                const Sky_prediction next = predict_precise(*jpl, arrived,
                    then, record.h, record.g);
                sky_motion(r.at, next, 10.0, r.rate, r.pa);
                r.shift_arcsec = 3600.0 * sky_separation_deg(r.at.ra_deg,
                    r.at.dec_deg, found[i].at.ra_deg, found[i].at.dec_deg);
                r.done = true;
            } catch (const std::exception &) {
                // An orbit the integration cannot follow, or an epoch
                // outside JPL's files, keeps its screening place.
                ++not_integrated;
            }
        }
        precise_seconds = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - precise_started).count();
        precise = true;
    }

    // With a solution every candidate gets its pixel, and only those on
    // the frame count as in it.
    struct Row {
        const Screen_candidate *c;
        const Refined *r;       // null when the place is the screening's
        Sky_prediction at;
        double rate;
        double pa;
        bool has_pixel;
        double x;
        double y;
        bool on_frame;
        bool in_circle;
    };
    std::vector<Row> rows;
    long on_frame = 0;
    long in_field = 0;
    long in_margin = 0;
    long in_reach = 0;
    long old_orbits = 0;
    long in_circle = 0;
    for (std::size_t i = 0; i < found.size(); ++i) {
        const Screen_candidate &c = found[i];
        const bool use = precise && refined[i].done;
        Row row{&c, use ? &refined[i] : nullptr, use ? refined[i].at : c.at,
            use ? refined[i].rate : c.rate_arcsec_per_min,
            use ? refined[i].pa : c.motion_pa_deg, false, 0.0, 0.0, false,
            false};
        if (wcs) {
            row.has_pixel = sky_to_pixel(*wcs, row.at.ra_deg, row.at.dec_deg,
                row.x, row.y);
            row.on_frame = row.has_pixel && row.x >= 0.0 && row.y >= 0.0 &&
                row.x <= frame_width - 1.0 && row.y <= frame_height - 1.0;
        }
        row.in_circle = sky_separation_deg(row.at.ra_deg, row.at.dec_deg,
            field.ra_deg, field.dec_deg) <= field.radius_deg;
        on_frame += row.on_frame ? 1 : 0;
        in_circle += row.in_circle ? 1 : 0;
        in_field += c.status == Screen_status::InField ? 1 : 0;
        in_margin += c.status == Screen_status::InMargin ? 1 : 0;
        in_reach += c.status == Screen_status::NearEarthReach ? 1 : 0;
        old_orbits += c.margin_capped ? 1 : 0;
        rows.push_back(row);
    }
    // Where a row is, in words. A precise place is on the frame or in the
    // field or not; a screening place keeps the screening's word.
    const auto where_of = [&](const Row &row) -> std::string {
        if (row.on_frame) {
            return "on the frame";
        }
        if (row.r == nullptr) {
            return std::string(screen_status_name(row.c->status,
                wcs.has_value())) + (precise ? "; not integrated" : "");
        }
        if (wcs) {
            return row.in_circle ? "off the frame, near it" : "off the frame";
        }
        return row.in_circle ? "in the field" : "outside the field";
    };

    std::printf("%-22s%zu from %s, read in %.2f s%s\n", "orbits",
        catalog.records.size(), orbit_path.c_str(), load_seconds,
        catalog.from_binary_copy ? " (binary copy)" : "");
    std::printf("%-22s%s UTC (%s)\n", "time",
        format_utc(*when, 3).c_str(), when_source.c_str());
    std::printf("%-22s%s\n", "observer", site_text.c_str());
    std::printf("%-22sra %.5f  dec %+.5f, radius %.3f deg (%s)\n", "field",
        field.ra_deg, field.dec_deg, field.radius_deg, field_source.c_str());
    std::printf("%-22s%s\n", "faintest kept", faintest_text.c_str());
    std::printf("%-22s%.3f s for every orbit\n", "screened in",
        screen_seconds);
    if (wcs && !precise) {
        std::printf("%-22s%zu: %ld on the frame, %ld more inside the "
            "circle about it,\n%-22s%ld in the margin beyond, %ld "
            "near-Earth objects kept for their reach\n", "candidates",
            found.size(), on_frame, in_field - on_frame, "", in_margin,
            in_reach);
    } else if (wcs) {
        std::printf("%-22s%zu: %ld inside the circle about the frame, %ld "
            "in the margin beyond,\n%-22s%ld near-Earth objects kept for "
            "their reach\n", "candidates", found.size(), in_field, in_margin,
            "", in_reach);
    } else {
        std::printf("%-22s%zu: %ld in the field, %ld in the margin beyond, "
            "%ld near-Earth\n%-22sobjects kept for their reach\n",
            "candidates", found.size(), in_field, in_margin, in_reach, "");
    }
    if (precise) {
        std::printf("%-22s%s\n", "integrated by", ephemeris_text.c_str());
        std::printf("%-22s%s\n", "Earth's rotation", rotation_text.c_str());
        const std::size_t integrated = found.size() - not_integrated;
        std::printf("%-22s%.3f s for %zu orbit%s\n", "integrated in",
            precise_seconds, integrated, integrated == 1 ? "" : "s");
        if (wcs) {
            std::printf("%-22s%ld on the frame, %ld more inside the circle "
                "about it, %ld outside\n", "after integration", on_frame,
                in_circle - on_frame,
                static_cast<long>(found.size()) - in_circle);
        } else {
            std::printf("%-22s%ld in the field, %ld outside\n",
                "after integration", in_circle,
                static_cast<long>(found.size()) - in_circle);
        }
        if (not_integrated > 0) {
            std::printf("%-22s%ld could not be integrated and keep their "
                "screening place\n", "", not_integrated);
        }
    }
    for (const std::string &n : notes) {
        std::printf("%-22s%s\n", "note", n.c_str());
    }
    if (precise) {
        std::printf("%-22s%s\n", "what these are", "each orbit carried "
            "from its epoch under the Sun, planets, Moon and 16");
        std::printf("%-22s%s\n", "", "asteroids, and seen from the "
            "observer with light-time allowed for. They are");
        std::printf("%-22s%s\n", "", "as good as the orbit file's "
            "elements, which are rounded and for some");
        std::printf("%-22s%s\n", "", "objects poorly known; shift\" is "
            "how far each moved from its screening place");
    } else {
        std::printf("%-22s%s\n", "what these are", "two-body positions "
            "from the file's rounded elements and an approximate");
        std::printf("%-22s%s\n", "", "Earth, good to each object's "
            "margin: they say what to look for and are");
        std::printf("%-22s%s\n", "", "never compared with a measurement");
    }

    if (!found.empty()) {
        std::printf("\n%-13s %5s %10s %10s %8s %8s %7s %5s %6s %6s %5s %5s "
            "%7s  %s\n", "object", "V", "ra", "dec", "x", "y", "\"/min",
            "pa", "delta", "r", "phase", "days",
            precise ? "shift\"" : "margin\"", "where");
    }
    for (const Row &row : rows) {
        const Screen_candidate &c = *row.c;
        const Orbit_record &record = catalog.records[c.index];
        char mag[16] = "    -";
        if (std::isfinite(row.at.v_mag)) {
            std::snprintf(mag, sizeof mag, "%5.1f", row.at.v_mag);
        }
        char px[32] = "       -        -";
        if (row.has_pixel && std::fabs(row.x) < 1e6 && std::fabs(row.y) < 1e6) {
            std::snprintf(px, sizeof px, "%8.1f %8.1f", row.x, row.y);
        }
        char last[16] = "      -";
        if (row.r != nullptr) {
            std::snprintf(last, sizeof last, "%7.1f", row.r->shift_arcsec);
        } else if (!precise) {
            std::snprintf(last, sizeof last, "%7.1f", c.margin_arcsec);
        }
        std::printf("%-13s %s %10.5f %+10.5f %s %7.3f %5.1f %6.3f %6.3f "
            "%5.1f %5.0f %s  %s%s\n",
            readable_designation(record).c_str(),
            mag, row.at.ra_deg, row.at.dec_deg, px, row.rate, row.pa,
            row.at.delta_au, row.at.r_au, row.at.phase_deg, c.span_days,
            last, where_of(row).c_str(),
            c.margin_capped && row.r == nullptr ?
            "; orbit too old to place" : "");
    }
    if (old_orbits > 0 && !precise) {
        std::printf("\n%ld of these have an orbit so far from its epoch "
            "that two-body motion cannot\nplace it; each was tested with "
            "the largest margin allowed, %.1f degree\n", old_orbits,
            options.largest_margin_deg);
    }

    if (!output.empty()) {
        std::FILE *out = std::fopen(output.c_str(), "w");
        if (out == nullptr) {
            std::cerr << "objectica known: cannot write " << output << "\n";
            return EXIT_FAILURE;
        }
        // The place is the integrated one where `stage` says precise;
        // the screening's own place and margin follow for comparison.
        std::fprintf(out, "packed\tdesignation\tstage\tv_mag\tra_deg\t"
            "dec_deg\tx\ty\tarcsec_per_min\tpa_deg\tdelta_au\tr_au\t"
            "phase_deg\tdays_from_epoch\tscreen_ra_deg\tscreen_dec_deg\t"
            "shift_arcsec\tmargin_arcsec\tmargin_capped\twhere\n");
        for (const Row &row : rows) {
            const Screen_candidate &c = *row.c;
            const Orbit_record &record = catalog.records[c.index];
            std::fprintf(out, "%s\t%s\t%s\t%.3f\t%.7f\t%.7f\t%.2f\t%.2f\t"
                "%.4f\t%.2f\t%.8f\t%.8f\t%.3f\t%.2f\t%.6f\t%.6f\t%.2f\t"
                "%.2f\t%d\t%s\n",
                record.packed, readable_designation(record).c_str(),
                row.r != nullptr ? "precise" : "screening",
                row.at.v_mag, row.at.ra_deg, row.at.dec_deg,
                row.has_pixel ? row.x : std::nan(""),
                row.has_pixel ? row.y : std::nan(""),
                row.rate, row.pa, row.at.delta_au, row.at.r_au,
                row.at.phase_deg, c.span_days, c.at.ra_deg, c.at.dec_deg,
                row.r != nullptr ? row.r->shift_arcsec : std::nan(""),
                c.margin_arcsec, c.margin_capped ? 1 : 0,
                where_of(row).c_str());
        }
        std::fclose(out);
        std::printf("\n%-22s%s\n", "table written", output.c_str());
    }
    return EXIT_SUCCESS;
}

#ifdef OBJ_WITH_DB
// Opens the database the observatory file names, with its tables at the
// step this program knows. Throws std::runtime_error saying what to do when
// no database is named or its tables are not current.
std::unique_ptr<objectica::Database>
open_store(const objectica::Observatory &obs, const std::string &obs_path)
{
    using namespace objectica;
    if (!obs.database.present) {
        throw std::runtime_error((obs_path.empty() ?
            std::string("no observatory file") : obs_path) +
            " has no 'database' section");
    }
    auto db = std::make_unique<Database>(db_config_from(obs.database,
        std::getenv("OBJECTICA_DB_PASSWORD")));
    require_current(*db);
    return db;
}

// A file's name without its folders.
std::string
file_name_of(const std::string &path)
{
    const std::size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

// A table's or frame's name with its ending taken off: ".sky.fits",
// ".sources.fits", ".fits" or ".fit", the first that fits.
std::string
stem_of(const std::string &name)
{
    for (const char *ending : {".sky.fits", ".sources.fits", ".fits",
        ".fit"}) {
        const std::string e = ending;
        if (name.size() > e.size() &&
            name.compare(name.size() - e.size(), e.size(), e) == 0) {
            return name.substr(0, name.size() - e.size());
        }
    }
    return name;
}

// One frame of a night as the night command gathers it: the frame, when it
// was found, and its solved table, when there is one, with the reason when
// there is none.
struct Night_entry {
    std::string frame_path;
    std::string table_path;
    std::string reason;
};

// Builds the night to record from its entries: reads each table's header
// (or the frame's, for a frame with no table), names the rig, field, night
// and filter by the observatory file's rules, and reads the KNOWN table
// when one is given. Throws std::runtime_error when the entries do not all
// belong to 1 sequence, or a file cannot be read.
objectica::Night
gather_night(const std::vector<Night_entry> &entries,
    const std::string &known_path, const objectica::Dialect_table &dialects,
    const objectica::Observatory &obs)
{
    using namespace objectica;
    Night night;
    night.program = std::string("objectica ") + build_info().version;
    std::vector<std::string> labels;
    for (const Night_entry &e : entries) {
        const bool has_table = !e.table_path.empty();
        // A table's primary header is the frame's own header with the
        // solution added, and holds the frame's size on 2 cards.
        Header header;
        long width = 0;
        long height = 0;
        if (has_table) {
            read_fits_table(e.table_path, "SOURCES", header);
            width = static_cast<long>(
                header.number("OBJWIDTH").value_or(0.0));
            height = static_cast<long>(
                header.number("OBJHEIGH").value_or(0.0));
        } else {
            const Fits_frame file = read_fits(e.frame_path, false);
            header = file.header;
            width = file.image.width;
            height = file.image.height;
        }
        const Sequence_frame seen = describe_frame(
            e.frame_path.empty() ? e.table_path : e.frame_path, header,
            width, height, dialects, obs);
        const std::string label = night_label(seen.field, seen.night,
            seen.filter, seen.rig.name.empty() ? "unknown-rig" :
            seen.rig.name);
        labels.push_back(label);
        if (night.label.empty()) {
            night.label = label;
            night.field = seen.field;
            night.night = seen.night;
            night.filter = seen.filter;
            night.rig = seen.rig.name.empty() ? "unknown-rig" :
                seen.rig.name;
            night.exposure_s = seen.meta.exposure_s.value_or(
                k_not_a_number);
        }
        Night_frame f;
        f.table_name = has_table ? file_name_of(e.table_path) : "";
        f.name = e.frame_path.empty() ? stem_of(f.table_name) + ".fits" :
            file_name_of(e.frame_path);
        f.path = e.frame_path;
        if (!e.frame_path.empty()) {
            std::error_code ec;
            const auto size = std::filesystem::file_size(e.frame_path, ec);
            if (!ec) {
                f.size_bytes = static_cast<long long>(size);
            }
            struct stat info;
            if (stat(e.frame_path.c_str(), &info) == 0) {
                char text[32];
                std::tm parts;
                gmtime_r(&info.st_mtime, &parts);
                std::strftime(text, sizeof text, "%Y-%m-%d %H:%M:%S",
                    &parts);
                f.modified_at = text;
            }
        }
        if (seen.timing.mid_exposure) {
            f.mid_utc = format_utc(*seen.timing.mid_exposure, 3);
        }
        f.exposure_s = seen.meta.exposure_s.value_or(k_not_a_number);
        f.time_rule = seen.timing.rule;
        f.timing_suspect = seen.timing.suspect;
        f.reason = e.reason;
        if (has_table) {
            f.table_path = e.table_path;
            f.table_sha256 = sha256_of_file(e.table_path);
            f.solution = solution_from_header(header);
            if (!f.solution.solved && f.reason.empty()) {
                f.reason = "the table holds no plate solution";
            }
        }
        night.frames.push_back(std::move(f));
    }
    one_sequence(labels);
    if (!known_path.empty()) {
        Header primary;
        const Fits_table table = read_fits_table(known_path, "KNOWN",
            primary);
        night.known = known_rows(table);
        night.known_path = known_path;
        night.known_sha256 = sha256_of_file(known_path);
        night.scatter_ratio =
            primary.number("OBJKRATI").value_or(k_not_a_number);
        night.clock_s = primary.number("OBJKCLOK").value_or(k_not_a_number);
        night.clock_sigma_s =
            primary.number("OBJKCLSG").value_or(k_not_a_number);
    }
    return night;
}

// The last line of a file that is not blank, for a refusal's reason, with
// each run of blanks made 1 (the commands pad their labels into columns);
// empty when the file cannot be read.
std::string
last_line_of(const std::string &path)
{
    std::ifstream in(path);
    std::string line;
    std::string last;
    while (std::getline(in, line)) {
        if (line.find_first_not_of(" \t\r") != std::string::npos) {
            last = line;
        }
    }
    std::string out;
    for (const char c : last) {
        const bool blank = c == ' ' || c == '\t' || c == '\r';
        if (!blank) {
            out += c;
        } else if (!out.empty() && out.back() != ' ') {
            out += ' ';
        }
    }
    while (!out.empty() && out.back() == ' ') {
        out.pop_back();
    }
    return out;
}
#endif

// 'objectica night' records a night in the database. Given solved tables
// it records them as they are; with --run it first solves every frame of a
// folder and measures the known objects in them, each as a run of this
// program, and then records the result. --list shows what is recorded.
int
cmd_night(int argc, char **argv)
{
    using namespace objectica;
    std::vector<std::string> tables;
    std::vector<std::string> frame_dirs;
    std::string run_folder;
    std::string known_option;
    std::string grappa_option;
    std::string work_option;
    std::string observatory_option;
    std::string dialects_option;
    std::vector<std::string> solve_options;
    std::string forget_label;
    bool list = false;
    bool check = false;
    bool discard_reviews = false;
    bool solve_only = false;
    long jobs = 0;
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        const bool has_value = i + 1 < argc;
        if (arg == "-h" || arg == "--help") {
            std::cout <<
                "Usage: objectica night [--frames <folder>]... "
                "[--known <known.fits>]\n"
                "                       <solved table>...\n"
                "       objectica night --run <folder of light frames> "
                "[--solve-only]\n"
                "       objectica night --list\n"
                "       objectica night --check\n"
                "       objectica night --forget <label>\n\n"
                "Records a night in Objectica's database: the sequence, "
                "its frames, each\nframe's plate solution in summary, and "
                "the known objects measured. The\nfiles stay where they "
                "are; the database keeps their paths and checksums.\n"
                "Recording a night again replaces its earlier record.\n\n"
                "Given solved tables (from 'solve -o') it records them, "
                "with the KNOWN table\n'known --measure -o' wrote when "
                "--known names it. All must belong to 1\nsequence: 1 "
                "field, rig, night and filter.\n\n"
                "With --run it does the work first: every frame of the "
                "folder is solved and\nthe known objects are measured from "
                "the frames, each as a run of this\nprogram, with what "
                "each printed kept beside its table. The tables go under\n"
                "the data folder's work/ unless --work names a place.\n\n"
                "  --frames <folder>   where the tables' frames are "
                "(repeatable)\n"
                "  --known <file>      the night's KNOWN table\n"
                "  --run <folder>      solve and measure this folder's "
                "frames, then record\n"
                "  --solve-only        with --run: do not measure known "
                "objects\n"
                "  --grappa <dir>      with --run: the GRAPPA3E catalog, "
                "passed to solve\n"
                "  --solve-option <a>  with --run: 1 more argument for each "
                "solve, as it is\n"
                "                      (repeat it for an option and its "
                "value)\n"
                "  --jobs <n>          with --run: frames solved at once "
                "[8]\n"
                "  --work <dir>        with --run: where tables and logs "
                "go\n"
                "  --discard-reviews   record again a night about whose "
                "objects a person has\n"
                "                      made decisions; they are lost with "
                "the old measurements\n"
                "  --list              show the nights on record\n"
                "  --forget <label>    remove a night's record (its label is "
                "shown when it is\n"
                "                      recorded); the files are not "
                "touched\n"
                "  --check             compare every recorded file with "
                "the file on disk:\n"
                "                      tables by checksum, frames by "
                "size\n"
                "  --observatory <file>, --dialects <table>\n";
            return EXIT_SUCCESS;
        }
        if (arg == "--list") {
            list = true;
        } else if (arg == "--check") {
            check = true;
        } else if (arg == "--discard-reviews") {
            discard_reviews = true;
        } else if (arg == "--forget" && has_value) {
            forget_label = argv[++i];
        } else if (arg == "--solve-only") {
            solve_only = true;
        } else if (arg == "--frames" && has_value) {
            frame_dirs.push_back(argv[++i]);
        } else if (arg == "--known" && has_value) {
            known_option = argv[++i];
        } else if (arg == "--run" && has_value) {
            run_folder = argv[++i];
        } else if (arg == "--grappa" && has_value) {
            grappa_option = argv[++i];
        } else if (arg == "--solve-option" && has_value) {
            solve_options.push_back(argv[++i]);
        } else if (arg == "--work" && has_value) {
            work_option = argv[++i];
        } else if (arg == "--jobs" && has_value) {
            char *rest = nullptr;
            jobs = std::strtol(argv[++i], &rest, 10);
            if (*rest != '\0' || jobs < 1 || jobs > 256) {
                std::cerr << "objectica night: --jobs takes a number from "
                    "1 to 256\n";
                return EXIT_FAILURE;
            }
        } else if (arg == "--observatory" && has_value) {
            observatory_option = argv[++i];
        } else if (arg == "--dialects" && has_value) {
            dialects_option = argv[++i];
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "objectica night: unknown option '" << arg
                << "'\n";
            return EXIT_FAILURE;
        } else {
            tables.push_back(arg);
        }
    }
    const int modes = (list ? 1 : 0) + (check ? 1 : 0) +
        (forget_label.empty() ? 0 : 1) + (run_folder.empty() ? 0 : 1) +
        (tables.empty() ? 0 : 1);
    if (modes != 1) {
        std::cerr << "objectica night: give solved tables, or --run "
            "<folder>, or --list, --check or --forget (objectica night "
            "--help)\n";
        return EXIT_FAILURE;
    }
    if (run_folder.empty() && (solve_only || jobs != 0 ||
        !grappa_option.empty() || !work_option.empty() ||
        !solve_options.empty())) {
        std::cerr << "objectica night: --solve-only, --jobs, --grappa, "
            "--solve-option and --work go with --run\n";
        return EXIT_FAILURE;
    }
    if (!run_folder.empty() && (!known_option.empty() ||
        !frame_dirs.empty())) {
        std::cerr << "objectica night: --known and --frames go with "
            "tables, not with --run\n";
        return EXIT_FAILURE;
    }
#ifndef OBJ_WITH_DB
    // Read only where there is a database to record in.
    static_cast<void>(discard_reviews);
    std::cerr << "objectica night: this build has no database layer; it "
        "was configured with -DOBJ_WITH_DB=OFF\n";
    return EXIT_FAILURE;
#else
    try {
        const std::string obs_path = find_observatory(observatory_option);
        const Observatory obs =
            obs_path.empty() ? Observatory() : load_observatory(obs_path);
        std::unique_ptr<Database> db = open_store(obs, obs_path);

        if (list) {
            const std::vector<Night_listed> nights = list_nights(*db);
            if (nights.empty()) {
                std::printf("no night is on record\n");
                return EXIT_SUCCESS;
            }
            std::printf("%-10s  %-16s %-20s %-8s %6s %6s %7s %9s %6s\n",
                "night", "field", "rig", "filter", "frames", "solved",
                "objects", "positions", "ratio");
            for (const Night_listed &n : nights) {
                char objects[16] = "-";
                char ratio[16] = "-";
                if (n.objects >= 0) {
                    std::snprintf(objects, sizeof objects, "%d", n.objects);
                }
                if (std::isfinite(n.scatter_ratio)) {
                    std::snprintf(ratio, sizeof ratio, "%.2f",
                        n.scatter_ratio);
                }
                std::printf("%-10s  %-16s %-20s %-8s %6d %6d %7s %9d %6s\n",
                    n.night.c_str(), n.field.c_str(), n.rig.c_str(),
                    n.filter.c_str(), n.frames, n.solved, objects,
                    n.positions, ratio);
            }
            std::printf("\nratio is scatter over claimed uncertainty; 1 "
                "means the claims are right.\n");
            return EXIT_SUCCESS;
        }

        if (!forget_label.empty()) {
            if (!forget_night(*db, forget_label)) {
                std::cerr << "objectica night: no night is on record as '"
                    << forget_label << "'\n";
                return EXIT_FAILURE;
            }
            std::printf("%-22s%s; its files were not touched\n",
                "forgotten", forget_label.c_str());
            return EXIT_SUCCESS;
        }
        if (check) {
            const Files_checked found = check_recorded_files(*db);
            std::printf("%-22s%d tables, %d KNOWN tables, %d frames\n",
                "files on record", found.tables, found.known, found.frames);
            if (found.problems.empty()) {
                std::printf("%-22severy one is as it was recorded\n", "");
                return EXIT_SUCCESS;
            }
            for (const File_problem &p : found.problems) {
                std::printf("  %-12s%s: %s (%s)\n", p.kind.c_str(),
                    p.problem.c_str(), p.path.c_str(), p.night.c_str());
            }
            std::printf("%-22s%zu not as recorded\n", "",
                found.problems.size());
            return EXIT_FAILURE;
        }

        const Dialect_table dialects =
            load_dialect_table(find_dialect_table(dialects_option));
        std::vector<Night_entry> entries;
        std::string known_path = known_option;

        if (!run_folder.empty()) {
            // The folder's frames, in name order.
            std::vector<std::string> frames;
            for (const auto &item :
                std::filesystem::directory_iterator(run_folder)) {
                const std::string name = item.path().filename().string();
                const std::string ext = item.path().extension().string();
                if (item.is_regular_file() &&
                    (ext == ".fits" || ext == ".fit") &&
                    name.find(".sky.") == std::string::npos) {
                    frames.push_back(item.path().string());
                }
            }
            std::sort(frames.begin(), frames.end());
            if (frames.empty()) {
                std::cerr << "objectica night: no .fits or .fit frame in "
                    << run_folder << "\n";
                return EXIT_FAILURE;
            }
            // Where the tables go: named for the sequence the first frame
            // belongs to.
            const Fits_frame first = read_fits(frames.front(), false);
            const Sequence_frame seen = describe_frame(frames.front(),
                first.header, first.image.width, first.image.height,
                dialects, obs);
            const std::string label = night_label(seen.field, seen.night,
                seen.filter, seen.rig.name.empty() ? "unknown-rig" :
                seen.rig.name);
            const std::string work = !work_option.empty() ? work_option :
                find_data_dir("", obs.data.dir) + "/work/" + label;
            std::filesystem::create_directories(work + "/tables");
            std::filesystem::create_directories(work + "/logs");
            std::printf("%-22s%s, %zu frames\n", "night", label.c_str(),
                frames.size());
            std::printf("%-22s%s\n", "work folder", work.c_str());

            const std::string self = own_program_path();
            std::vector<std::string> reasons(frames.size());
            std::vector<std::string> made(frames.size());
            std::atomic<long> done{0};
            // Several frames at once, each a run of this program held to a
            // share of the cores: 1 solve alone leaves most of them idle.
            const long at_once = std::min<long>(
                jobs > 0 ? jobs : 8, static_cast<long>(frames.size()));
            const unsigned each = std::max<unsigned>(1,
                thread_limit() / static_cast<unsigned>(at_once));
            parallel_chunks(static_cast<long>(frames.size()),
                static_cast<unsigned>(at_once), 1,
                [&](long begin, long end) {
                for (long i = begin; i < end; ++i) {
                    const std::size_t k = static_cast<std::size_t>(i);
                    const std::string stem =
                        stem_of(file_name_of(frames[k]));
                    const std::string table =
                        work + "/tables/" + stem + ".sky.fits";
                    const std::string log = work + "/logs/" + stem + ".txt";
                    std::vector<std::string> command = {self, "--threads",
                        std::to_string(each), "solve"};
                    if (!observatory_option.empty()) {
                        command.push_back("--observatory");
                        command.push_back(observatory_option);
                    }
                    if (!grappa_option.empty()) {
                        command.push_back("--grappa");
                        command.push_back(grappa_option);
                    }
                    command.insert(command.end(), solve_options.begin(),
                        solve_options.end());
                    command.push_back("-o");
                    command.push_back(table);
                    command.push_back(frames[k]);
                    std::error_code ec;
                    std::filesystem::remove(table, ec);
                    int status = 1;
                    try {
                        status = run_program(command, log);
                    } catch (const std::exception &e) {
                        reasons[k] = e.what();
                    }
                    if (status == 0 && readable(table)) {
                        made[k] = table;
                    } else if (reasons[k].empty()) {
                        reasons[k] = last_line_of(log);
                        if (reasons[k].empty()) {
                            reasons[k] = "solve ended with status " +
                                std::to_string(status);
                        }
                    }
                    ++done;
                }
            });
            std::vector<std::string> solved_tables;
            for (std::size_t k = 0; k < frames.size(); ++k) {
                entries.push_back({frames[k], made[k], reasons[k]});
                if (!made[k].empty()) {
                    solved_tables.push_back(made[k]);
                }
            }
            std::printf("%-22s%zu of %zu frames\n", "solved",
                solved_tables.size(), frames.size());

            if (!solve_only && !solved_tables.empty()) {
                const std::string known = work + "/known.fits";
                std::vector<std::string> command = {self, "known",
                    "--measure", "--frames", run_folder, "-o", known};
                if (!observatory_option.empty()) {
                    command.push_back("--observatory");
                    command.push_back(observatory_option);
                }
                command.insert(command.end(), solved_tables.begin(),
                    solved_tables.end());
                std::error_code ec;
                std::filesystem::remove(known, ec);
                const std::string log = work + "/logs/known.txt";
                const int status = run_program(command, log);
                if (status == 0 && readable(known)) {
                    known_path = known;
                    std::printf("%-22smeasured; see %s\n", "known objects",
                        log.c_str());
                } else {
                    std::printf("%-22snot measured: %s\n", "known objects",
                        last_line_of(log).c_str());
                }
            }
        } else {
            for (const std::string &table : tables) {
                // The frame of a table: the table's name with its ending
                // taken off, in 1 of the folders given.
                const std::string stem = stem_of(file_name_of(table));
                std::string frame_path;
                for (const std::string &dir : frame_dirs) {
                    for (const char *ending : {".fits", ".fit"}) {
                        const std::string candidate =
                            dir + "/" + stem + ending;
                        if (frame_path.empty() && candidate != table &&
                            readable(candidate)) {
                            frame_path = candidate;
                        }
                    }
                }
                entries.push_back({frame_path, table, ""});
            }
        }

        const Night night =
            gather_night(entries, known_path, dialects, obs);
        const Night_recorded did =
            record_night(*db, night, discard_reviews);
        std::printf("%-22s%s%s\n", "recorded", night.label.c_str(),
            did.replaced ? " (replacing its earlier record)" : "");
        std::printf("%-22s%d, %d with a plate solution\n", "frames",
            did.frames, did.solved);
        int on_disk = 0;
        for (const Night_frame &f : night.frames) {
            on_disk += f.path.empty() ? 0 : 1;
        }
        std::printf("%-22s%d of %d\n", "frames found on disk", on_disk,
            did.frames);
        if (night.known_path.empty()) {
            std::printf("%-22snot measured\n", "known objects");
        } else {
            std::printf("%-22s%d objects in %d rows\n", "known objects",
                did.tracks, did.positions);
        }
        for (const Night_frame &f : night.frames) {
            if (!f.solution.solved) {
                std::printf("  %-20s%s: %s\n", "not solved", f.name.c_str(),
                    f.reason.c_str());
            }
        }
        return EXIT_SUCCESS;
    } catch (const std::exception &e) {
        std::cerr << "objectica night: " << e.what() << "\n";
        return EXIT_FAILURE;
    }
#endif
}

#ifdef OBJ_WITH_DB
// Reads a password. At a terminal it is asked for twice with the typing
// hidden, and the 2 must agree; otherwise 1 line is read from standard
// input, for a script. Throws std::runtime_error when the 2 differ or
// nothing can be read.
std::string
read_new_password(const std::string &name)
{
    if (isatty(STDIN_FILENO) == 0) {
        std::string line;
        if (!std::getline(std::cin, line)) {
            throw std::runtime_error("no password was given on standard "
                "input");
        }
        return line;
    }
    // Asks once with the terminal's echo turned off, and puts it back.
    const auto ask = [](const std::string &prompt) {
        std::fprintf(stderr, "%s", prompt.c_str());
        std::fflush(stderr);
        termios before;
        tcgetattr(STDIN_FILENO, &before);
        termios hidden = before;
        hidden.c_lflag &= ~static_cast<tcflag_t>(ECHO);
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &hidden);
        std::string line;
        std::getline(std::cin, line);
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &before);
        std::fprintf(stderr, "\n");
        return line;
    };
    const std::string first = ask("Password for " + name + ": ");
    const std::string second = ask("The same again: ");
    if (first != second) {
        throw std::runtime_error("the 2 passwords differ");
    }
    return first;
}
#endif

// 'objectica user' adds, lists and removes the users who may change things
// through the review pages, and sets a password.
int
cmd_user(int argc, char **argv)
{
    using namespace objectica;
    std::vector<std::string> words;
    std::string observatory_option;
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            std::cout <<
                "Usage: objectica user add <name>\n"
                "       objectica user password <name>\n"
                "       objectica user remove <name>\n"
                "       objectica user list\n\n"
                "The users who may change things through the review pages: "
                "accept or reject\na position, and later approve a "
                "report. Looking needs no user.\n\n"
                "A name is 1 to 60 letters, digits, '.', '_' and '-'. A "
                "password is at least 10\ncharacters. At a terminal it is "
                "asked for twice, unseen; otherwise 1 line is\nread from "
                "standard input. Only a key derived from it is stored. "
                "Setting a\npassword closes that user's open sessions.\n\n"
                "  --observatory <file>\n";
            return EXIT_SUCCESS;
        }
        if (arg == "--observatory" && i + 1 < argc) {
            observatory_option = argv[++i];
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "objectica user: unknown option '" << arg << "'\n";
            return EXIT_FAILURE;
        } else {
            words.push_back(arg);
        }
    }
    const std::string action = words.empty() ? "" : words[0];
    const bool named = action == "add" || action == "password" ||
        action == "remove";
    if (!(action == "list" && words.size() == 1) &&
        !(named && words.size() == 2)) {
        std::cerr << "objectica user: say 'add <name>', 'password <name>', "
            "'remove <name>' or 'list' (objectica user --help)\n";
        return EXIT_FAILURE;
    }
#ifndef OBJ_WITH_DB
    std::cerr << "objectica user: this build has no database layer; it "
        "was configured with -DOBJ_WITH_DB=OFF\n";
    return EXIT_FAILURE;
#else
    try {
        if (action == "add") {
            const std::string fault = user_name_fault(words[1]);
            if (!fault.empty()) {
                std::cerr << "objectica user: " << fault << "\n";
                return EXIT_FAILURE;
            }
        }
        const std::string obs_path = find_observatory(observatory_option);
        const Observatory obs =
            obs_path.empty() ? Observatory() : load_observatory(obs_path);
        std::unique_ptr<Database> db = open_store(obs, obs_path);
        if (action == "list") {
            const std::vector<User_listed> users = list_users(*db);
            if (users.empty()) {
                std::printf("there is no user; 'objectica user add <name>' "
                    "makes one\n");
                return EXIT_SUCCESS;
            }
            std::printf("%-24s %-20s %s\n", "name", "made (UTC)",
                "open sessions");
            for (const User_listed &u : users) {
                std::printf("%-24s %-20s %d\n", u.name.c_str(),
                    u.created_at.c_str(), u.sessions);
            }
            return EXIT_SUCCESS;
        }
        const std::string &name = words[1];
        if (action == "remove") {
            if (!remove_user(*db, name)) {
                std::cerr << "objectica user: there is no user '" << name
                    << "'\n";
                return EXIT_FAILURE;
            }
            audit(*db, "command line", "user removed", name, "");
            std::printf("%-22s%s\n", "removed", name.c_str());
            return EXIT_SUCCESS;
        }
        const std::string password = read_new_password(name);
        if (action == "add") {
            add_user(*db, name, password);
            audit(*db, "command line", "user added", name, "");
            std::printf("%-22s%s\n", "added", name.c_str());
        } else {
            if (!set_password(*db, name, password)) {
                std::cerr << "objectica user: there is no user '" << name
                    << "'\n";
                return EXIT_FAILURE;
            }
            audit(*db, "command line", "password set", name, "");
            std::printf("%-22s%s; open sessions were closed\n",
                "password set for", name.c_str());
        }
        return EXIT_SUCCESS;
    } catch (const std::exception &e) {
        std::cerr << "objectica user: " << e.what() << "\n";
        return EXIT_FAILURE;
    }
#endif
}

// True for an address only this machine can reach: "localhost", "::1", or
// a dotted address beginning 127. The server's own test of the same thing
// is not in a build without the database.
bool
is_loopback_ok(const std::string &address)
{
    return address == "localhost" || address == "::1" ||
        (address.rfind("127.", 0) == 0 &&
        address.find_first_not_of("0123456789.") == std::string::npos);
}

#ifdef OBJ_WITH_DB
// The server a signal is to stop; set while 'serve' runs.
objectica::Review_server *g_serving = nullptr;

// On SIGINT or SIGTERM: makes the server's serve() return.
void
stop_serving(int)
{
    if (g_serving != nullptr) {
        g_serving->stop();
    }
}
#endif

// 'objectica serve' runs the review server in the foreground until it is
// interrupted: JSON answers about the nights on record, to this machine
// only. Read-only in this step.
int
cmd_serve(int argc, char **argv)
{
    using namespace objectica;
    std::string observatory_option;
    std::string dialects_option;
    std::string pages_option;
    std::string address = "127.0.0.1";
    long port = 8765;
    bool tls_option = false;
    std::string cert_option;
    std::string key_option;
    std::vector<std::string> name_options;
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        const bool has_value = i + 1 < argc;
        if (arg == "-h" || arg == "--help") {
            std::cout <<
                "Usage: objectica serve [--port <n>] [--bind <address>] "
                "[--name <host>]...\n"
                "                       [--tls] [--tls-cert <file> "
                "--tls-key <file>] [--observatory <file>]\n\n"
                "Runs the review server until interrupted (Ctrl-C). Open "
                "the address it prints\nin a browser for "
                "the review pages: the nights on record, a\nnight, and "
                "an object's frames blinked. The same is answered as "
                "JSON:\n\n"
                "  /api/health        that it runs, and its version\n"
                "  /api/nights        the nights on record\n"
                "  /api/nights/<id>   1 night: frames, plate solutions, "
                "objects\n"
                "  /api/tracks/<id>   1 object's night: its place in "
                "every frame\n"
                "  /api/frames/<id>/cutout?ra=&dec=   a picture of the "
                "frame around a place\n"
                "                     on the sky (degrees), as PNG; "
                "size= and stretch= adjust it\n"
                "  /api/frames/<id>/overlay?ra=&dec=  what is in that "
                "picture\n\n"
                "By default only this machine can reach it: it binds a "
                "loopback address and\nspeaks plain HTTP. Bound to any "
                "other address (0.0.0.0 for every interface),\nit speaks "
                "HTTPS with a self-signed certificate made on first use "
                "under the\ndata folder's tls/, and every page asked for "
                "from another machine needs a\nsigned-in user. Compare "
                "the fingerprint it prints with the one your browser\n"
                "shows before accepting the certificate.\n\n"
                "  --port <n>       the port [8765]; 0 takes any free "
                "one\n"
                "  --bind <address> where to listen [127.0.0.1]; 0.0.0.0 "
                "or :: for the LAN\n"
                "  --name <host>    another name the LAN reaches this "
                "machine by (repeatable);\n"
                "                   the host name and the bound addresses "
                "are taken already\n"
                "  --tls            HTTPS on a loopback address too\n"
                "  --tls-cert, --tls-key <file>   your own certificate "
                "and key, as PEM\n"
                "  --pages <folder> the review pages, when not the "
                "installed ones\n";
            return EXIT_SUCCESS;
        }
        if (arg == "--observatory" && has_value) {
            observatory_option = argv[++i];
        } else if (arg == "--dialects" && has_value) {
            dialects_option = argv[++i];
        } else if (arg == "--pages" && has_value) {
            pages_option = argv[++i];
        } else if (arg == "--bind" && has_value) {
            address = argv[++i];
        } else if (arg == "--name" && has_value) {
            name_options.push_back(argv[++i]);
        } else if (arg == "--tls") {
            tls_option = true;
        } else if (arg == "--tls-cert" && has_value) {
            cert_option = argv[++i];
        } else if (arg == "--tls-key" && has_value) {
            key_option = argv[++i];
        } else if (arg == "--port" && has_value) {
            char *rest = nullptr;
            port = std::strtol(argv[++i], &rest, 10);
            if (*rest != '\0' || port < 0 || port > 65535) {
                std::cerr << "objectica serve: --port takes a number from "
                    "0 to 65535\n";
                return EXIT_FAILURE;
            }
        } else {
            std::cerr << "objectica serve: unknown argument '" << arg
                << "'\n";
            return EXIT_FAILURE;
        }
    }
    if (cert_option.empty() != key_option.empty()) {
        std::cerr << "objectica serve: --tls-cert and --tls-key go "
            "together\n";
        return EXIT_FAILURE;
    }
    // HTTPS whenever the server is reachable from beyond this machine.
    const bool tls = tls_option || !cert_option.empty() ||
        !is_loopback_ok(address);
#ifndef OBJ_WITH_TLS
    if (tls) {
        std::cerr << "objectica serve: this build cannot speak HTTPS, which "
            "serving beyond this machine needs; it was configured with "
            "-DOBJ_WITH_TLS=OFF\n";
        return EXIT_FAILURE;
    }
#endif
#ifndef OBJ_WITH_DB
    std::cerr << "objectica serve: this build has no database layer; it "
        "was configured with -DOBJ_WITH_DB=OFF\n";
    return EXIT_FAILURE;
#else
    try {
        const std::string obs_path = find_observatory(observatory_option);
        const Observatory obs =
            obs_path.empty() ? Observatory() : load_observatory(obs_path);
        // Once now, so that a database that cannot be used is said at
        // the start and not at the first request.
        open_store(obs, obs_path);
        const Db_config config = db_config_from(obs.database,
            std::getenv("OBJECTICA_DB_PASSWORD"));
        Review_server server([config] {
            return std::make_unique<Database>(config);
        }, std::string("objectica ") + build_info().version);
        // Pictures of frames, kept under the data folder once made.
        server.set_pictures(
            load_dialect_table(find_dialect_table(dialects_option)),
            find_data_dir("", obs.data.dir) + "/work/cutouts");
        // What a report names and is checked against. Without the MPC's
        // schema in the data folder a report is built but never valid.
        Report_context reports;
        reports.observatory = obs;
        reports.values = values_with_fetched_lists("",
            find_data_dir("", obs.data.dir));
        reports.schema_path =
            data_path(find_data_dir("", obs.data.dir), "submit.xsd");
        if (!readable(reports.schema_path)) {
            std::fprintf(stderr, "objectica serve: the MPC's schema is not "
                "at %s; reports will be built but not checked against it "
                "('objectica data fetch ades' brings it)\n",
                reports.schema_path.c_str());
            reports.schema_path.clear();
        }
        reports.folder = find_data_dir("", obs.data.dir) + "/work/reports";
        reports.software = "Objectica " OBJECTICA_VERSION;
        server.set_reports(reports);
        // Sending an approved report: through libcurl, with the address
        // the MPC acknowledges to taken from the environment or the
        // observatory file and never printed or recorded.
        Send_context sending;
        sending.http = [] {
            return std::unique_ptr<Http>(new Curl_http());
        };
        const char *contact_env = std::getenv("OBJECTICA_MPC_CONTACT");
        sending.contact = contact_env != nullptr && *contact_env != '\0' ?
            contact_env : obs.mpc.contact;
        sending.test_root = obs.mpc.submit_test_root;
        sending.live_root = obs.mpc.submit_live_root;
        sending.status_url = obs.mpc.submission_status_url;
        sending.software = "Objectica " OBJECTICA_VERSION;
        server.set_sending(sending);
        if (!sending.test_root.empty() || !sending.live_root.empty()) {
            std::fprintf(stderr, "objectica serve: reports are sent to a "
                "stand-in, not to the MPC (mpc.submit_test_root or "
                "mpc.submit_live_root is set in the observatory file)\n");
        }
        // The data page and the outside services the settings page
        // lists. A contact address is told as set or not, never shown.
        Data_context data;
        data.dir = find_data_dir("", obs.data.dir);
        data.options.jpl_contact = jpl_contact_from(obs);
        data.options.sources = obs.data.sources;
        const char *file_word = "the observatory file";
        data.services = {
            {"catalog.online", "The Gaia query service, asked for "
                "reference stars a local catalog lacks",
                obs.catalog.online ? "on" : "off", file_word},
            {"mpc.online", "The MPC's orbits API, asked for 1 object's "
                "orbit with every digit", obs.mpc.online ? "on" : "off",
                file_word},
            {"data.jpl_contact", "A contact address sent to JPL's "
                "servers when their files are fetched",
                data.options.jpl_contact.empty() ? "not set" : "set",
                "OBJECTICA_JPL_CONTACT or the observatory file"},
            {"mpc.contact", "The address the MPC acknowledges a report "
                "to", sending.contact.empty() ? "not set" : "set",
                "OBJECTICA_MPC_CONTACT or the observatory file"},
            {"mpc.submit_test_root", "Where reports go",
                sending.test_root.empty() && sending.live_root.empty() ?
                "the MPC" : "a stand-in, not the MPC", file_word}};
        server.set_data(data);
        // The review pages: the folder named, the installed copy, then
        // the copy in the source tree this program was built from.
        std::string pages = pages_option;
        if (pages.empty()) {
            for (const char *folder : {OBJ_INSTALL_DATA_DIR "/web",
                OBJ_SOURCE_CONFIG_DIR "/../web"}) {
                if (pages.empty() &&
                    readable(std::string(folder) + "/index.html")) {
                    pages = folder;
                }
            }
        }
        if (pages.empty()) {
            std::fprintf(stderr, "objectica serve: the review pages were "
                "not found; only the JSON paths will answer (--pages "
                "<folder> names them)\n");
        } else {
            server.set_pages(pages);
        }
        // HTTPS: the names the LAN reaches this machine by, and the
        // certificate, made under the data folder the first time.
        std::vector<std::string> names;
        std::string fingerprint;
#ifdef OBJ_WITH_TLS
        if (tls) {
            names = is_loopback_ok(address) ? std::vector<std::string>() :
                machine_names(address);
            for (const std::string &name : name_options) {
                if (std::find(names.begin(), names.end(), name) ==
                    names.end()) {
                    names.push_back(name);
                }
            }
            Tls_files files{cert_option, key_option};
            if (files.cert.empty()) {
                std::vector<std::string> for_cert = names;
                for (const char *local : {"localhost", "127.0.0.1",
                        "::1"}) {
                    for_cert.push_back(local);
                }
                const Certificate_state state = ensure_certificate(
                    find_data_dir("", obs.data.dir) + "/tls", for_cert);
                files = state.files;
                std::printf("%-22s%s %s\n", "certificate",
                    state.made ? "made" : "kept", files.cert.c_str());
                std::vector<std::string> missing;
                for (const std::string &name : names) {
                    if (std::find(state.names.begin(), state.names.end(),
                            name) == state.names.end()) {
                        missing.push_back(name);
                    }
                }
                if (!missing.empty()) {
                    std::string list;
                    for (const std::string &name : missing) {
                        list += (list.empty() ? "" : ", ") + name;
                    }
                    std::fprintf(stderr, "objectica serve: the certificate "
                        "does not name %s; move %s/tls away to have a new "
                        "one made\n", list.c_str(),
                        find_data_dir("", obs.data.dir).c_str());
                }
            }
            fingerprint = certificate_fingerprint(files.cert);
            server.set_tls(files.cert, files.key, names);
        }
#endif
        const int bound = server.bind(address, static_cast<int>(port));
        g_serving = &server;
        std::signal(SIGINT, stop_serving);
        std::signal(SIGTERM, stop_serving);
        const char *scheme = tls ? "https" : "http";
        if (names.empty()) {
            std::printf("%-22s%s://%s:%d/\n", "serving", scheme,
                address == "::1" ? "[::1]" : address.c_str(), bound);
        }
        for (const std::string &name : names) {
            std::printf("%-22s%s://%s:%d/\n", "serving", scheme,
                name.find(':') != std::string::npos ?
                ("[" + name + "]").c_str() : name.c_str(), bound);
        }
        if (!fingerprint.empty()) {
            std::printf("%-22s%s\n", "SHA-256 fingerprint",
                fingerprint.c_str());
        }
        if (is_loopback_ok(address)) {
            std::printf("%-22sthis machine only; Ctrl-C stops\n", "");
        } else {
            std::printf("%-22sother machines must sign in to read; this "
                "one need not; Ctrl-C stops\n", "");
        }
        std::fflush(stdout);
        server.serve();
        g_serving = nullptr;
        std::signal(SIGINT, SIG_DFL);
        std::signal(SIGTERM, SIG_DFL);
        std::printf("stopped\n");
        return EXIT_SUCCESS;
    } catch (const std::exception &e) {
        std::cerr << "objectica serve: " << e.what() << "\n";
        return EXIT_FAILURE;
    }
#endif
}

// 'objectica db status' says whether the database can be reached and which
// step its tables are at; 'objectica db init' makes or updates the tables.
// The database is named in the observatory file's database section, and
// the password comes from OBJECTICA_DB_PASSWORD or the file named there.
int
cmd_db(int argc, char **argv)
{
    using namespace objectica;
    std::string action;
    std::string observatory_option;
    for (int i = 0; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            std::cout <<
                "Usage: objectica db status [--observatory <file>]\n"
                "       objectica db init   [--observatory <file>]\n\n"
                "status says whether Objectica's database can be reached "
                "and which step its\ntables are at, and changes nothing. "
                "init makes the tables, or brings them up\nto the step this "
                "program knows. A database made by a newer Objectica is\n"
                "refused and left alone.\n\n"
                "The database is the one the observatory file's 'database' "
                "section names. The\npassword is not kept there: it comes "
                "from the environment variable\nOBJECTICA_DB_PASSWORD, or "
                "from the file that section names, which only you\nmay be "
                "able to read.\n";
            return EXIT_SUCCESS;
        }
        if (arg == "--observatory" && i + 1 < argc) {
            observatory_option = argv[++i];
        } else if (!arg.empty() && arg[0] == '-') {
            std::cerr << "objectica db: unknown option '" << arg << "'\n";
            return EXIT_FAILURE;
        } else if (action.empty()) {
            action = arg;
        } else {
            std::cerr << "objectica db: one action at a time\n";
            return EXIT_FAILURE;
        }
    }
    if (action != "status" && action != "init") {
        std::cerr << "objectica db: say 'status' or 'init' "
            "(objectica db --help)\n";
        return EXIT_FAILURE;
    }
#ifndef OBJ_WITH_DB
    std::cerr << "objectica db: this build has no database layer; it was "
        "configured with -DOBJ_WITH_DB=OFF\n";
    return EXIT_FAILURE;
#else
    try {
        const std::string obs_path = find_observatory(observatory_option);
        if (obs_path.empty()) {
            std::cerr << "objectica db: no observatory file, so no "
                "database is named\n";
            return EXIT_FAILURE;
        }
        const Observatory obs = load_observatory(obs_path);
        if (!obs.database.present) {
            std::cerr << "objectica db: " << obs_path
                << " has no 'database' section\n";
            return EXIT_FAILURE;
        }
        const Db_config config = db_config_from(obs.database,
            std::getenv("OBJECTICA_DB_PASSWORD"));
        Database db(config);
        std::printf("%-22s%s\n", "database", config.database.c_str());
        std::printf("%-22s%s\n", "server",
            db.server_version().c_str());
        if (action == "init") {
            const std::vector<int> done = migrate(db);
            if (done.empty()) {
                std::printf("%-22snone; the tables were up to date\n",
                    "steps applied");
            } else {
                std::printf("%-22s%zu (%d to %d)\n", "steps applied",
                    done.size(), done.front(), done.back());
            }
        }
        const Schema_state state = schema_state(db);
        if (!state.has_table || state.applied == 0) {
            std::printf("%-22snot made; 'objectica db init' makes them\n",
                "tables");
            return action == "status" ? EXIT_FAILURE : EXIT_SUCCESS;
        }
        std::printf("%-22sat step %d of the %d this program knows\n",
            "tables", state.applied, state.known);
        if (state.newer()) {
            std::printf("%-22smade by a newer Objectica; this program "
                "will not use it\n", "");
            return EXIT_FAILURE;
        }
        if (!state.current()) {
            std::printf("%-22s'objectica db init' brings them up to "
                "date\n", "");
            return EXIT_FAILURE;
        }
        return EXIT_SUCCESS;
    } catch (const std::exception &e) {
        std::cerr << "objectica db: " << e.what() << "\n";
        return EXIT_FAILURE;
    }
#endif
}

const Command k_commands[] = {
    {"info", "show version, compiler, and what this build can use",
        cmd_info},
    {"frame", "show what one frame's header says, and where each fact came "
        "from", cmd_frame},
    {"sequences", "list the sequences among the light frames in a folder, "
        "and whether\n            calibration has been chosen for each",
        cmd_sequences},
    {"masters", "register, list or remove the master frames Objectica may "
        "use", cmd_masters},
    {"select", "choose the calibration frames for a sequence", cmd_select},
    {"defaults", "set what a rig uses when you have not chosen",
        cmd_defaults},
    {"master", "build a master dark, flat or bias from raw calibration "
        "frames", cmd_master},
    {"background", "show the sky level and noise of one frame",
        cmd_background},
    {"extract", "find and measure the sources of one frame", cmd_extract},
    {"psf", "describe the frame's star profile from its bright stars",
        cmd_psf},
    {"catalog", "list the reference stars of a field, from the cache or "
        "a catalog service", cmd_catalog},
    {"orbits", "read the MPC's orbit file and show what it holds, or one "
        "object's orbit", cmd_orbits},
    {"known", "list the catalogued minor planets predicted in a frame's "
        "field", cmd_known},
    {"targets", "list the near-Earth asteroids a site can observe on a "
        "night", cmd_targets},
    {"nina", "write a night's sequence for N.I.N.A. from the site's "
        "template", cmd_nina},
    {"report", "write measured positions as a report for the Minor Planet "
        "Center (ADES) and check it", cmd_report},
    {"submit", "post a report to the Minor Planet Center's test endpoint, "
        "or rehearse it", cmd_submit},
    {"data", "list, fetch or check the outside data files (orbits, "
        "planets, Earth rotation)", cmd_data},
    {"db", "show the state of Objectica's database, or make its tables",
        cmd_db},
    {"night", "record a night's results in the database, after solving "
        "and measuring it if asked", cmd_night},
    {"user", "add, list or remove the users who may change things through "
        "the review pages", cmd_user},
    {"serve", "run the review server: what is on record, as JSON, to this "
        "machine only", cmd_serve},
    {"solve", "match a frame's sources to reference stars and fit the "
        "plate solution", cmd_solve},
    {"calibrate", "apply the chosen master dark and flat to a light frame",
        cmd_calibrate},
};

// Writes the usage text and the list of commands to `out`.
void
print_help(std::ostream &out)
{
    out << "objectica " << OBJECTICA_VERSION
        << " - solar system object detection and measurement\n\n"
        << "Usage: objectica [--version | --help] [--threads <n>] <command> "
           "[args]\n\n"
        << "--threads holds the program to that many threads; so does the "
           "environment\nvariable " << objectica::k_threads_variable
        << ". With neither it uses every core, which suits 1 run at a\n"
           "time and not several side by side.\n\n"
        << "Commands:\n";
    for (const Command &c : k_commands) {
        std::string name = c.name;
        name.resize(std::max<std::size_t>(name.size() + 1, 12), ' ');
        out << "  " << name << c.summary << '\n';
    }
}

}  // namespace

// Checks the thread limit (the environment variable, then --threads
// before the command), then runs the command named. An exception a
// command throws is printed and becomes a failure exit status.
int
main(int argc, char **argv)
{
    if (argc < 2) {
        print_help(std::cerr);
        return EXIT_FAILURE;
    }
    // How many threads this process may start: --threads before the
    // command, else the environment variable, else every core. A value
    // that is not a count is refused, not passed over, since a run
    // meant to be held to 4 threads and taking 80 is the fault this is
    // here to prevent.
    if (const char *named = std::getenv(objectica::k_threads_variable)) {
        unsigned count = 0;
        if (!objectica::parse_thread_count(named, count)) {
            std::cerr << "objectica: " << objectica::k_threads_variable
                      << " is '" << named << "', which is not a number of "
                         "threads from 1 up\n";
            return EXIT_FAILURE;
        }
    }
    if (std::strcmp(argv[1], "--threads") == 0) {
        unsigned count = 0;
        if (argc < 3 || !objectica::parse_thread_count(argv[2], count)) {
            std::cerr << "objectica: --threads takes a number of threads "
                         "from 1 up\n";
            return EXIT_FAILURE;
        }
        objectica::set_thread_limit(count);
        argc -= 2;
        argv += 2;
        if (argc < 2) {
            print_help(std::cerr);
            return EXIT_FAILURE;
        }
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
