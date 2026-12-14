// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          orbit_file.cpp
// Purpose:       Reader of the MPC's minor planet orbit file and of its
//                binary copy. The layout and its source are named in
//                orbit_file.hpp.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "orbit_file.hpp"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <system_error>

#include <zlib.h>

#include "designation.hpp"
#include "parallel.hpp"

namespace objectica {

namespace {

constexpr double k_radians_per_degree = 3.14159265358979323846 / 180.0;
constexpr std::size_t k_min_record_length = 160;
constexpr std::size_t k_problems_kept = 10;

// Columns as the MPC's format page numbers them, from 1, both ends
// included.
std::string_view
columns(std::string_view line, std::size_t first, std::size_t last)
{
    if (line.size() < last) {
        return std::string_view();
    }
    std::string_view field = line.substr(first - 1, last - first + 1);
    while (!field.empty() && field.front() == ' ') {
        field.remove_prefix(1);
    }
    while (!field.empty() && field.back() == ' ') {
        field.remove_suffix(1);
    }
    return field;
}

// The whole field as a number, or false.
bool
number_of(std::string_view field, double &value)
{
    if (field.empty()) {
        return false;
    }
    const char *end = field.data() + field.size();
    const std::from_chars_result r = std::from_chars(field.data(), end,
        value);
    return r.ec == std::errc() && r.ptr == end && std::isfinite(value);
}

// The whole field as an integer in the given base, or false.
bool
integer_of(std::string_view field, long &value, int base)
{
    if (field.empty()) {
        return false;
    }
    const char *end = field.data() + field.size();
    const std::from_chars_result r = std::from_chars(field.data(), end,
        value, base);
    return r.ec == std::errc() && r.ptr == end;
}

// A file's size and time of last change, which name the binary copy's
// source.
struct File_stamp {
    std::uint64_t size = 0;
    std::int64_t changed = 0;
};

// The file's size and time of last change; false when either cannot be had.
bool
stamp_of(const std::string &path, File_stamp &stamp)
{
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(path, error);
    if (error) {
        return false;
    }
    const std::filesystem::file_time_type changed =
        std::filesystem::last_write_time(path, error);
    if (error) {
        return false;
    }
    stamp.size = size;
    stamp.changed = static_cast<std::int64_t>(
        changed.time_since_epoch().count());
    return true;
}

// The whole file's text, through zlib, which passes a plain file through
// unchanged.
std::string
read_text(const std::string &path)
{
    gzFile file = gzopen(path.c_str(), "rb");
    if (file == nullptr) {
        throw std::runtime_error("orbit file: cannot open " + path);
    }
    gzbuffer(file, 1 << 20);
    std::string text;
    std::vector<char> block(1 << 22);
    for (;;) {
        const int got = gzread(file, block.data(),
            static_cast<unsigned>(block.size()));
        if (got < 0) {
            gzclose(file);
            throw std::runtime_error("orbit file: cannot read " + path);
        }
        if (got == 0) {
            break;
        }
        text.append(block.data(), static_cast<std::size_t>(got));
    }
    gzclose(file);
    return text;
}

// The binary copy opens with this.
struct Copy_header {
    char magic[8];              // "OBJORB1"
    std::uint32_t record_size;
    std::uint32_t byte_order;   // 0x01020304 as the writer stored it
    std::uint64_t count;
    std::uint64_t source_size;
    std::int64_t source_changed;
    std::uint64_t header_length;
    std::int64_t lines_skipped;
};

constexpr char k_copy_magic[8] = {'O', 'B', 'J', 'O', 'R', 'B', '1', 0};
constexpr std::uint32_t k_byte_order_mark = 0x01020304;

// Fills the catalog from the binary copy. False, with the catalog not to be
// used, when the copy is absent or cut short, has another layout or byte
// order, or was made from a file of another size or time.
bool
read_copy(const std::string &copy_path, const File_stamp &stamp,
    Orbit_catalog &catalog)
{
    std::ifstream in(copy_path, std::ios::binary);
    Copy_header head;
    if (!in || !in.read(reinterpret_cast<char *>(&head), sizeof head)) {
        return false;
    }
    if (std::memcmp(head.magic, k_copy_magic, sizeof k_copy_magic) != 0 ||
        head.record_size != sizeof(Orbit_record) ||
        head.byte_order != k_byte_order_mark ||
        head.source_size != stamp.size ||
        head.source_changed != stamp.changed ||
        head.header_length > (1u << 20) || head.count > (1u << 28)) {
        return false;
    }
    catalog.header.resize(head.header_length);
    catalog.records.resize(head.count);
    if (!in.read(catalog.header.data(),
        static_cast<std::streamsize>(head.header_length)) ||
        !in.read(reinterpret_cast<char *>(catalog.records.data()),
        static_cast<std::streamsize>(head.count * sizeof(Orbit_record)))) {
        return false;
    }
    catalog.lines_skipped = head.lines_skipped;
    catalog.from_binary_copy = true;
    return true;
}

// Written under another name and moved into place, so a reader never
// meets half a file.
void
write_copy(const std::string &copy_path, const File_stamp &stamp,
    const Orbit_catalog &catalog)
{
    Copy_header head{};
    std::memcpy(head.magic, k_copy_magic, sizeof k_copy_magic);
    head.record_size = sizeof(Orbit_record);
    head.byte_order = k_byte_order_mark;
    head.count = catalog.records.size();
    head.source_size = stamp.size;
    head.source_changed = stamp.changed;
    head.header_length = catalog.header.size();
    head.lines_skipped = catalog.lines_skipped;
    const std::string partial = copy_path + ".part";
    {
        std::ofstream out(partial, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char *>(&head), sizeof head);
        out.write(catalog.header.data(),
            static_cast<std::streamsize>(catalog.header.size()));
        out.write(reinterpret_cast<const char *>(catalog.records.data()),
            static_cast<std::streamsize>(catalog.records.size() *
            sizeof(Orbit_record)));
        if (!out) {
            std::error_code ignored;
            std::filesystem::remove(partial, ignored);
            return;
        }
    }
    std::error_code error;
    std::filesystem::rename(partial, copy_path, error);
    if (error) {
        std::filesystem::remove(partial, error);
    }
}

}  // namespace

// True when bit 11 of the flags is set.
bool
Orbit_record::is_near_earth() const
{
    return (flags & 0x0800) != 0;
}

// True when the packed designation has 5 characters.
bool
Orbit_record::is_numbered() const
{
    return std::strlen(packed) == 5;
}

// The low 6 bits of the flags.
int
Orbit_record::orbit_type() const
{
    return flags & 0x3f;
}

// Reads 1 line by its columns into `record`, with angles turned to radians.
// False with the reason in `why_not`, and `record` untouched, when the line is
// not a record.
bool
parse_orbit_record(std::string_view line, Orbit_record &record,
    std::string &why_not)
{
    why_not.clear();
    if (line.size() < k_min_record_length) {
        why_not = "shorter than 160 characters";
        return false;
    }
    Orbit_record r{};

    // Columns 1-7: number or provisional designation.
    const std::string_view packed = columns(line, 1, 7);
    if (!unpack_designation(packed)) {
        why_not = "designation not understood";
        return false;
    }
    std::memcpy(r.packed, packed.data(), packed.size());

    // Columns 9-13 and 15-19: H and G, which may be blank.
    double value = 0.0;
    r.h = number_of(columns(line, 9, 13), value) ?
        static_cast<float>(value) : std::numeric_limits<float>::quiet_NaN();
    r.g = number_of(columns(line, 15, 19), value) ?
        static_cast<float>(value) : std::numeric_limits<float>::quiet_NaN();

    // Columns 21-25: epoch, packed, 0h TT.
    const std::optional<double> epoch = unpack_date_jd(columns(line, 21, 25));
    if (!epoch) {
        why_not = "epoch not understood";
        return false;
    }
    r.epoch_jd_tt = *epoch;

    // Columns 27-35, 38-46, 49-57, 60-68: mean anomaly, argument of
    // perihelion, ascending node, inclination, in degrees. 71-79:
    // eccentricity. 81-91: mean daily motion in degrees. 93-103:
    // semimajor axis in au.
    double m = 0.0;
    double peri = 0.0;
    double node = 0.0;
    double incl = 0.0;
    double n = 0.0;
    if (!number_of(columns(line, 27, 35), m) ||
        !number_of(columns(line, 38, 46), peri) ||
        !number_of(columns(line, 49, 57), node) ||
        !number_of(columns(line, 60, 68), incl) ||
        !number_of(columns(line, 71, 79), r.eccentricity) ||
        !number_of(columns(line, 81, 91), n) ||
        !number_of(columns(line, 93, 103), r.semimajor_axis_au)) {
        why_not = "an orbital element is not a number";
        return false;
    }
    if (r.eccentricity < 0.0 || r.eccentricity >= 1.0 ||
        r.semimajor_axis_au <= 0.0 || n <= 0.0) {
        why_not = "not a closed orbit (eccentricity, axis or motion out "
            "of range)";
        return false;
    }
    r.mean_anomaly = m * k_radians_per_degree;
    r.arg_perihelion = peri * k_radians_per_degree;
    r.ascending_node = node * k_radians_per_degree;
    r.inclination = incl * k_radians_per_degree;
    r.mean_motion = n * k_radians_per_degree;

    // Column 106: uncertainty parameter or a letter.
    r.uncertainty = line[105];

    // Columns 118-122 and 124-126: observations and oppositions.
    long count = 0;
    r.observations = integer_of(columns(line, 118, 122), count, 10) ?
        static_cast<std::int32_t>(count) : -1;
    r.oppositions = integer_of(columns(line, 124, 126), count, 10) ?
        static_cast<std::int16_t>(count) : static_cast<std::int16_t>(-1);

    // Columns 162-165: flags, 4 hexadecimal digits. 195-202: date of the
    // last observation. Both may be absent.
    if (integer_of(columns(line, 162, 165), count, 16)) {
        r.flags = static_cast<std::uint16_t>(count);
    }
    if (integer_of(columns(line, 195, 202), count, 10)) {
        r.last_observation = static_cast<std::int32_t>(count);
    }
    record = r;
    return true;
}

// Reads the whole text, keeps a header that ends at a line of dashes within
// the first 200 lines, and parses the lines after it in parallel. Lines that
// are not records are counted and the first 10 explained.
Orbit_catalog
read_orbit_file(const std::string &path)
{
    const std::string text = read_text(path);

    // Where each line starts and ends.
    struct Span {
        std::size_t begin;
        std::size_t length;
    };
    std::vector<Span> lines;
    lines.reserve(text.size() / 200 + 16);
    for (std::size_t at = 0; at < text.size();) {
        std::size_t end = text.find('\n', at);
        if (end == std::string::npos) {
            end = text.size();
        }
        std::size_t length = end - at;
        if (length > 0 && text[at + length - 1] == '\r') {
            --length;
        }
        lines.push_back({at, length});
        at = end + 1;
    }

    // The header, when there is one, ends at a line of dashes. It is
    // looked for near the top only: no record begins with dashes.
    Orbit_catalog catalog;
    std::size_t first_record = 0;
    for (std::size_t i = 0; i < lines.size() && i < 200; ++i) {
        if (lines[i].length >= 5 &&
            text.compare(lines[i].begin, 5, "-----") == 0) {
            first_record = i + 1;
            catalog.header = text.substr(0,
                lines[i].begin + lines[i].length);
            break;
        }
    }

    const long count = static_cast<long>(lines.size() - first_record);
    std::vector<Orbit_record> parsed(static_cast<std::size_t>(count));
    // 0 blank, 1 record, 2 not a record.
    std::vector<char> kind(static_cast<std::size_t>(count), 0);
    parallel_ranges(count, 0, [&](long begin, long end) {
        std::string why;
        for (long i = begin; i < end; ++i) {
            const Span &span = lines[first_record +
                static_cast<std::size_t>(i)];
            const std::string_view line(text.data() + span.begin,
                span.length);
            if (line.find_first_not_of(' ') == std::string_view::npos) {
                continue;
            }
            const std::size_t at = static_cast<std::size_t>(i);
            kind[at] = parse_orbit_record(line, parsed[at], why) ? 1 : 2;
        }
    });

    catalog.records.reserve(static_cast<std::size_t>(count));
    std::string why;
    Orbit_record scratch;
    for (long i = 0; i < count; ++i) {
        const std::size_t at = static_cast<std::size_t>(i);
        if (kind[at] == 1) {
            catalog.records.push_back(parsed[at]);
        } else if (kind[at] == 2) {
            ++catalog.lines_skipped;
            if (catalog.problems.size() < k_problems_kept) {
                const Span &span = lines[first_record + at];
                const std::string_view line(text.data() + span.begin,
                    span.length);
                parse_orbit_record(line, scratch, why);
                catalog.problems.push_back("line " +
                    std::to_string(first_record + at + 1) + ": " + why);
            }
        }
    }
    if (catalog.records.empty()) {
        throw std::runtime_error("orbit file: no orbit record in " + path);
    }
    return catalog;
}

// The binary copy when it matches the file's size and time; otherwise the text
// is read and the copy written. Throws std::runtime_error when the file's size
// or time cannot be had.
Orbit_catalog
load_orbit_catalog(const std::string &path, const std::string &copy_path)
{
    File_stamp stamp;
    if (!stamp_of(path, stamp)) {
        throw std::runtime_error("orbit file: cannot open " + path);
    }
    Orbit_catalog catalog;
    if (read_copy(copy_path, stamp, catalog)) {
        return catalog;
    }
    catalog = read_orbit_file(path);
    write_copy(copy_path, stamp, catalog);
    return catalog;
}

// A search of the records in order for the packed designation; nullptr when
// none has it.
const Orbit_record *
find_orbit(const Orbit_catalog &catalog, std::string_view packed)
{
    for (const Orbit_record &record : catalog.records) {
        if (packed == record.packed) {
            return &record;
        }
    }
    return nullptr;
}

}  // namespace objectica
