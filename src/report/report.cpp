// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/report/report.cpp
// Purpose:       Choosing and printing measured positions as an ADES file,
//                and the rules of a code application. See report.hpp.
// Created:       2026-12-12
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "report.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <regex>
#include <set>
#include <stdexcept>

#include "designation.hpp"

namespace objectica {

namespace {

constexpr double k_deg = 3.14159265358979323846 / 180.0;
constexpr double k_least_sigma_arcsec = 0.001;
constexpr const char *k_no_code = "XXX";

// The time's count of nanoseconds as seconds.
double
seconds_of(Utc_time when)
{
    return static_cast<double>(when.ns) * 1e-9;
}

// Numbered objects by number, then the rest by packed designation.
bool
object_before(const std::string &a, const std::string &b)
{
    const auto na = unpack_number(a);
    const auto nb = unpack_number(b);
    if (na.has_value() != nb.has_value()) {
        return na.has_value();
    }
    if (na && nb && *na != *nb) {
        return *na < *nb;
    }
    return a < b;
}

// The value with at most that many decimals, trailing zeros and a bare point
// removed: "0.25" and "2", not "0.250" and "2.000".
std::string
plain_number(double value, int most_decimals)
{
    std::string text = ades_fixed(value, most_decimals);
    if (text.find('.') != std::string::npos) {
        while (text.back() == '0') {
            text.pop_back();
        }
        if (text.back() == '.') {
            text.pop_back();
        }
    }
    return text;
}

// Degrees as "123 45 06.7": whole degrees, 2 digits of minutes, seconds
// to 0.1. The rounding is done on tenths of a second so a carry reaches
// the minutes and degrees.
std::string
sexagesimal(double degrees)
{
    const long long tenths = std::llround(std::fabs(degrees) * 36000.0);
    char text[48];
    std::snprintf(text, sizeof text, "%lld %02lld %04.1f", tenths / 36000,
        (tenths / 600) % 60, static_cast<double>(tenths % 600) / 10.0);
    return text;
}

}  // namespace

// Reads the rows whose OUTCOME is "found" and whose KEPT and JUDGED are 1.
// `path` is used in messages only. Throws std::runtime_error for a missing
// column, a time that cannot be read, or a row without a finite position and
// uncertainties above 0.
std::vector<Report_position>
positions_from_known(const Fits_table &table, const std::string &path)
{
    const auto need = [&](const char *name, bool text) {
        const Table_column *column = table.column(name);
        if (column == nullptr || column->is_text != text) {
            throw std::runtime_error(path + ": the table has no " + name +
                " column; write it again with this version's 'objectica "
                "known --measure -o'");
        }
        return column;
    };
    const Table_column *object = need("OBJECT", true);
    const Table_column *frame = need("FRAME", true);
    const Table_column *utc = need("UTC", true);
    const Table_column *outcome = need("OUTCOME", true);
    const Table_column *rig = need("RIG", true);
    const Table_column *catalog = need("CATALOG", true);
    const Table_column *band = need("BAND", true);
    const char *k_numbers[] = {"RA", "DEC", "SIGMA_RA", "SIGMA_DEC", "MAG",
        "SIGMA_MAG", "KEPT", "JUDGED", "EXPTIME", "RMSFIT", "NSTARS",
        "PRED_V", "NEO", "NUMBERED", "TIMESUS", "RATE", "TRAILED",
        "SEEING"};
    const Table_column *n[18];
    for (int c = 0; c < 18; ++c) {
        n[c] = need(k_numbers[c], false);
    }
    std::vector<Report_position> out;
    for (std::size_t r = 0; r < object->rows(); ++r) {
        if (outcome->text[r] != "found" || n[6]->values[r] != 1.0 ||
            n[7]->values[r] != 1.0) {
            continue;
        }
        Report_position p;
        p.packed = object->text[r];
        p.frame = frame->text[r];
        p.rig = rig->text[r];
        p.catalog = catalog->text[r];
        p.band = band->text[r];
        const auto when = parse_utc(utc->text[r]);
        if (!when) {
            throw std::runtime_error(path + ": row " +
                std::to_string(r + 1) + " has the time '" + utc->text[r] +
                "'");
        }
        p.when = *when;
        p.ra_deg = n[0]->values[r];
        p.dec_deg = n[1]->values[r];
        p.sigma_ra_arcsec = n[2]->values[r];
        p.sigma_dec_arcsec = n[3]->values[r];
        p.mag = n[4]->values[r];
        p.sigma_mag = n[5]->values[r];
        p.exposure_s = n[8]->values[r];
        p.rms_fit_arcsec = n[9]->values[r];
        p.stars = std::isfinite(n[10]->values[r]) ?
            std::lround(n[10]->values[r]) : 0;
        p.predicted_v = n[11]->values[r];
        p.near_earth = n[12]->values[r] == 1.0;
        p.numbered = n[13]->values[r] == 1.0;
        p.suspect_time = n[14]->values[r] == 1.0;
        p.trail_arcsec = n[15]->values[r] * p.exposure_s / 60.0;
        p.fitted_as_trail = n[16]->values[r] == 1.0;
        p.seeing_arcsec = n[17]->values[r];
        if (!std::isfinite(p.ra_deg) || !std::isfinite(p.dec_deg) ||
            !(p.sigma_ra_arcsec > 0.0) || !(p.sigma_dec_arcsec > 0.0) ||
            !std::isfinite(p.sigma_ra_arcsec) ||
            !std::isfinite(p.sigma_dec_arcsec)) {
            throw std::runtime_error(path + ": row " +
                std::to_string(r + 1) + " is marked found and has no "
                "position or no uncertainty");
        }
        out.push_back(std::move(p));
    }
    return out;
}

// True when the trail is at least half the stars' width, or at least 1
// arcsecond when the width is unknown. False when the trail's length is
// unknown.
bool
is_trailed_image(const Report_position &position)
{
    if (!std::isfinite(position.trail_arcsec)) {
        return false;
    }
    const double limit = std::isfinite(position.seeing_arcsec) &&
        position.seeing_arcsec > 0.0 ? 0.5 * position.seeing_arcsec : 1.0;
    return position.trail_arcsec >= limit;
}

// Removes star fits of trailed images and suspect times unless the options keep
// them, numbers the nights, and sorts by object and time. An object's night is
// kept when it has least_per_night positions, thinned to most_per_night; each
// removal adds a note.
Report_selection
select_positions(std::vector<Report_position> positions,
    const Report_options &options)
{
    Report_selection out;
    {
        const auto as_star = [](const Report_position &p) {
            return is_trailed_image(p) && !p.fitted_as_trail;
        };
        const long count = std::count_if(positions.begin(), positions.end(),
            as_star);
        if (count > 0 && !options.star_fits) {
            positions.erase(std::remove_if(positions.begin(),
                positions.end(), as_star), positions.end());
            out.star_fits_dropped = count;
            out.notes.push_back(std::to_string(count) + " positions left "
                "out: the object trailed during the exposure and was "
                "fitted as a star, which understates the uncertainty along "
                "its motion; measure with 'known --measure --frames'");
        } else if (count > 0) {
            out.star_fits_kept = count;
            out.notes.push_back(std::to_string(count) + " positions of "
                "trailed images fitted as stars are reported as asked; "
                "their uncertainty along the motion is understated");
        }
    }
    if (!options.suspect_times) {
        const auto first = std::remove_if(positions.begin(),
            positions.end(), [](const Report_position &p) {
                return p.suspect_time;
            });
        out.suspect_dropped = positions.end() - first;
        positions.erase(first, positions.end());
        if (out.suspect_dropped > 0) {
            out.notes.push_back(std::to_string(out.suspect_dropped) +
                " positions left out because their frames' times are "
                "marked suspect");
        }
    }
    std::vector<double> seconds;
    for (const Report_position &p : positions) {
        seconds.push_back(seconds_of(p.when));
    }
    const std::vector<int> night = tracklets_of(seconds);
    for (std::size_t i = 0; i < positions.size(); ++i) {
        positions[i].night = night[i];
        out.nights = std::max<long>(out.nights, night[i] + 1);
    }
    std::sort(positions.begin(), positions.end(),
        [](const Report_position &a, const Report_position &b) {
            if (a.packed != b.packed) {
                return object_before(a.packed, b.packed);
            }
            return a.when.ns < b.when.ns;
        });
    std::size_t from = 0;
    while (from < positions.size()) {
        std::size_t to = from;
        while (to < positions.size() &&
            positions[to].packed == positions[from].packed &&
            positions[to].night == positions[from].night) {
            ++to;
        }
        const long count = static_cast<long>(to - from);
        const std::string name =
            unpack_designation(positions[from].packed)
            .value_or(positions[from].packed);
        if (count < options.least_per_night) {
            out.notes.push_back(name + ": " + std::to_string(count) +
                (count == 1 ? " position" : " positions") + " on night " +
                std::to_string(positions[from].night + 1) + ", under the " +
                std::to_string(options.least_per_night) + " a report needs; "
                "left out");
        } else if (options.most_per_night <= 0 ||
            count <= options.most_per_night) {
            out.kept.insert(out.kept.end(), positions.begin() +
                static_cast<long>(from), positions.begin() +
                static_cast<long>(to));
        } else {
            // Evenly through the track, both ends included.
            const long most = options.most_per_night;
            for (long k = 0; k < most; ++k) {
                const long at = most == 1 ? count / 2 :
                    std::lround(static_cast<double>(k) *
                    static_cast<double>(count - 1) /
                    static_cast<double>(most - 1));
                out.kept.push_back(positions[from +
                    static_cast<std::size_t>(at)]);
            }
            out.notes.push_back(name + ": " + std::to_string(most) +
                " of " + std::to_string(count) + " positions on night " +
                std::to_string(positions[from].night + 1) + " reported");
        }
        from = to;
    }
    return out;
}

// "G" for "Gaia G". Throws std::runtime_error for any other scale.
std::string
mpc_band(const std::string &scale)
{
    if (scale == "Gaia G") {
        return "G";
    }
    throw std::runtime_error("the brightness scale '" + scale + "' has no "
        "MPC band code that Objectica knows");
}

// The line from the site's longitude (east, 0 to 360), latitude and elevation
// rounded to 1 m, with `source` as its last words. Throws std::runtime_error
// when `source` is empty.
std::string
application_comment(const Site &site, const std::string &source)
{
    if (source.empty()) {
        throw std::runtime_error("the observatory file's report section "
            "has no position_source, which a code application's comment "
            "line states (as \"GPS\")");
    }
    double east = std::fmod(site.longitude_deg, 360.0);
    if (east < 0.0) {
        east += 360.0;
    }
    char altitude[32];
    std::snprintf(altitude, sizeof altitude, "%ld",
        std::lround(site.elevation_m));
    return "Long. " + sexagesimal(east) + " E, Lat. " +
        sexagesimal(site.latitude_deg) +
        (site.latitude_deg < 0.0 ? " S" : " N") + ", Alt. " + altitude +
        "m, " + source;
}

// Builds 1 block a rig, in the order the rigs first appear in `kept`: the
// header from the observatory file, then 1 record a position. An object here on
// more than 1 night gets a trkSub for each night.
Ades_file
build_ades(const std::vector<Report_position> &kept,
    const Observatory &observatory, const Report_options &options,
    bool application, const std::string &software)
{
    const Report_config &who = observatory.report;
    if (who.submitter.empty() || who.measurers.empty()) {
        throw std::runtime_error("the observatory file's report section "
            "names no submitter or no measurers; a report needs both");
    }
    const std::string code = who.mpc_code.empty() ? k_no_code :
        who.mpc_code;

    // Objects here on more than 1 night get a name for each tracklet.
    std::map<std::string, std::set<int>> nights_of;
    for (const Report_position &p : kept) {
        nights_of[p.packed].insert(p.night);
    }
    std::map<std::pair<std::string, int>, std::string> track_name;
    long tracks = 0;
    for (const Report_position &p : kept) {
        const auto key = std::make_pair(p.packed, p.night);
        if (nights_of[p.packed].size() > 1 && track_name.count(key) == 0) {
            char name[16];
            std::snprintf(name, sizeof name, "trk%04ld", ++tracks % 10000);
            track_name[key] = name;
        }
    }

    std::vector<std::string> rigs;
    for (const Report_position &p : kept) {
        if (std::find(rigs.begin(), rigs.end(), p.rig) == rigs.end()) {
            rigs.push_back(p.rig);
        }
    }
    Ades_file file;
    for (const std::string &rig_name : rigs) {
        const Rig *rig = find_rig(observatory, rig_name);
        if (rig_name.empty()) {
            throw std::runtime_error("some positions come from frames that "
                "matched no rig in the observatory file when they were "
                "measured; a report needs the rig, for its telescope");
        }
        if (rig == nullptr) {
            throw std::runtime_error("rig '" + rig_name + "' is not in the "
                "observatory file, so the report cannot describe its "
                "telescope");
        }
        const Telescope_facts &scope = rig->telescope;
        if (scope.design.empty() || scope.detector.empty() ||
            scope.mode.empty() || !scope.aperture_m) {
            throw std::runtime_error("rig '" + rig_name + "' has no "
                "telescope design, aperture_m, detector or mode in the "
                "observatory file; a report states all 4");
        }
        Ades_block block;
        Ades_group observatory_group;
        observatory_group.name = "observatory";
        observatory_group.children.emplace_back("mpcCode", code);
        if (!who.observatory_name.empty()) {
            observatory_group.children.emplace_back("name",
                who.observatory_name);
        }
        block.context.push_back(observatory_group);
        Ades_group submitter;
        submitter.name = "submitter";
        submitter.children.emplace_back("name", who.submitter);
        if (!who.institution.empty()) {
            submitter.children.emplace_back("institution", who.institution);
        }
        block.context.push_back(submitter);
        if (!who.observers.empty()) {
            Ades_group observers;
            observers.name = "observers";
            for (const std::string &name : who.observers) {
                observers.children.emplace_back("name", name);
            }
            block.context.push_back(observers);
        }
        Ades_group measurers;
        measurers.name = "measurers";
        for (const std::string &name : who.measurers) {
            measurers.children.emplace_back("name", name);
        }
        block.context.push_back(measurers);
        Ades_group telescope;
        telescope.name = "telescope";
        if (!scope.name.empty()) {
            telescope.children.emplace_back("name", scope.name);
        }
        telescope.children.emplace_back("design", scope.design);
        telescope.children.emplace_back("aperture",
            plain_number(*scope.aperture_m, 3));
        telescope.children.emplace_back("detector", scope.detector);
        if (scope.f_ratio) {
            telescope.children.emplace_back("fRatio",
                plain_number(*scope.f_ratio, 2));
        }
        block.context.push_back(telescope);
        if (!software.empty()) {
            Ades_group program;
            program.name = "software";
            program.children.emplace_back("astrometry", software);
            program.children.emplace_back("photometry", software);
            block.context.push_back(program);
        }
        if (application) {
            const Site *site = find_site(observatory, rig->site);
            if (site == nullptr) {
                throw std::runtime_error("rig '" + rig_name + "' names no "
                    "site in the observatory file, and a code application "
                    "states the site's position");
            }
            Ades_group comment;
            comment.name = "comment";
            comment.children.emplace_back("line",
                application_comment(*site, who.position_source));
            block.context.push_back(comment);
        }

        for (const Report_position &p : kept) {
            if (p.rig != rig_name) {
                continue;
            }
            Ades_record record;
            const auto add = [&](const char *name,
                const std::string &value) {
                record.fields.emplace_back(name, value);
            };
            if (const auto number = unpack_number(p.packed)) {
                add("permID", std::to_string(*number));
            } else if (const auto name = unpack_provisional(p.packed)) {
                add("provID", *name);
            } else {
                throw std::runtime_error("'" + p.packed + "' is not a "
                    "designation of a minor planet a report can carry");
            }
            const auto track = track_name.find({p.packed, p.night});
            if (track != track_name.end()) {
                add("trkSub", track->second);
            }
            add("mode", scope.mode);
            add("stn", code);
            add("obsTime", ades_time(p.when, options.time_decimals));
            if (rig->time.random_uncertainty_s &&
                *rig->time.random_uncertainty_s > 0.0) {
                add("rmsTime",
                    ades_uncertainty(*rig->time.random_uncertainty_s));
            }
            const double sigma_ra =
                std::max(p.sigma_ra_arcsec, k_least_sigma_arcsec);
            const double sigma_dec =
                std::max(p.sigma_dec_arcsec, k_least_sigma_arcsec);
            const std::string rms_ra = ades_uncertainty(sigma_ra);
            const std::string rms_dec = ades_uncertainty(sigma_dec);
            // The uncertainty of right ascension as an angle about the
            // pole, which is what its digits answer to.
            const double cosine =
                std::max(std::cos(p.dec_deg * k_deg), 1e-6);
            double ra = std::fmod(p.ra_deg, 360.0);
            if (ra < 0.0) {
                ra += 360.0;
            }
            std::string ra_text = ades_fixed(ra,
                ades_decimals(std::stod(rms_ra) / 3600.0 / cosine, 9));
            if (std::stod(ra_text) >= 360.0) {
                ra_text = ades_fixed(0.0, decimals_of(ra_text));
            }
            add("ra", ra_text);
            add("dec", ades_fixed(p.dec_deg,
                ades_decimals(std::stod(rms_dec) / 3600.0, 9)));
            add("rmsRA", rms_ra);
            add("rmsDec", rms_dec);
            add("astCat", p.catalog);
            if (std::isfinite(p.mag) && std::isfinite(p.sigma_mag) &&
                p.sigma_mag > 0.0 && !p.band.empty()) {
                const std::string rms_mag = ades_uncertainty(p.sigma_mag);
                add("mag", ades_fixed(p.mag, std::max(1,
                    ades_decimals(std::stod(rms_mag), 3))));
                add("rmsMag", rms_mag);
                add("band", mpc_band(p.band));
                add("photCat", p.catalog);
            }
            if (std::isfinite(p.seeing_arcsec) && p.seeing_arcsec >= 0.05) {
                add("seeing", ades_fixed(p.seeing_arcsec, 1));
            }
            if (std::isfinite(p.exposure_s) && p.exposure_s > 0.0) {
                add("exp", p.exposure_s >= 10.0 ?
                    ades_fixed(p.exposure_s, 0) :
                    plain_number(p.exposure_s, 2));
            }
            if (std::isfinite(p.rms_fit_arcsec) && p.rms_fit_arcsec > 0.0) {
                add("rmsFit", ades_fixed(p.rms_fit_arcsec, 2) == "0.00" ?
                    "0.01" : ades_fixed(p.rms_fit_arcsec, 2));
            }
            if (p.stars > 0 && p.stars < 1000000) {
                add("nStars", std::to_string(p.stars));
            }
            if (rig->time.systematic_uncertainty_s &&
                *rig->time.systematic_uncertainty_s > 0.0) {
                add("uncTime",
                    ades_uncertainty(*rig->time.systematic_uncertainty_s));
            }
            if (is_trailed_image(p)) {
                add("notes", "t");      // the MPC's "Trailed image"
            }
            block.records.push_back(std::move(record));
        }
        file.blocks.push_back(std::move(block));
    }
    return file;
}

// Checks each block's code and comment line, then each object's nights, then
// that at least 10 objects meet every rule. Errors and warnings come back
// together.
std::vector<Ades_finding>
check_application(const Ades_file &file,
    const std::vector<Report_position> &kept,
    std::vector<Application_object> *progress)
{
    std::vector<Ades_finding> out;
    const auto error = [&](const std::string &text) {
        out.push_back({true, text});
    };
    static const std::regex k_line(
        "Long\\. \\d{1,3} \\d{2} \\d{2}\\.\\d [EW], "
        "Lat\\. \\d{1,2} \\d{2} \\d{2}\\.\\d [NS], Alt\\. -?\\d+m, .+");
    for (const Ades_block &block : file.blocks) {
        const Ades_group *observatory = block.group("observatory");
        const std::string *code = observatory == nullptr ? nullptr :
            observatory->child("mpcCode");
        if (code == nullptr || *code != k_no_code) {
            error("a code application carries the code XXX, not '" +
                (code == nullptr ? std::string() : *code) + "'");
        }
        bool has_line = false;
        if (const Ades_group *comment = block.group("comment")) {
            for (const auto &line : comment->children) {
                has_line = has_line || std::regex_match(line.second, k_line);
            }
        }
        if (!has_line) {
            error("the header has no comment line with the site's "
                "position in the MPC's form");
        }
    }

    struct Night {
        long positions = 0;
        long magnitudes = 0;
        double seconds = 0.0;
    };
    struct Object {
        bool near_earth = true;
        bool numbered = true;
        double brightest_v = std::nan("");
        std::map<int, Night> nights;
    };
    std::map<std::string, Object> objects;
    for (const Report_position &p : kept) {
        Object &o = objects[p.packed];
        o.near_earth = o.near_earth && p.near_earth;
        o.numbered = o.numbered && p.numbered;
        if (std::isfinite(p.predicted_v) && !(o.brightest_v <=
            p.predicted_v)) {
            o.brightest_v = p.predicted_v;
        }
        Night &night = o.nights[p.night];
        ++night.positions;
        night.seconds = seconds_of(p.when);
        if (std::isfinite(p.mag) && std::isfinite(p.sigma_mag) &&
            p.sigma_mag > 0.0) {
            ++night.magnitudes;
        }
    }
    long qualifying = 0;
    for (const auto &entry : objects) {
        const Object &o = entry.second;
        const std::string name =
            unpack_designation(entry.first).value_or(entry.first);
        bool good = true;
        const auto fault = [&](const std::string &text) {
            error(name + " " + text);
            good = false;
        };
        if (!o.numbered) {
            fault("is not numbered; an application holds numbered objects "
                "only");
        }
        if (!o.near_earth) {
            fault("is not a near-Earth asteroid in the orbit file");
        }
        if (!std::isfinite(o.brightest_v)) {
            fault("has no predicted magnitude to judge 'fainter than 16' "
                "by");
        } else if (!(o.brightest_v > 16.0)) {
            char text[80];
            std::snprintf(text, sizeof text, "is predicted at V %.1f; every "
                "object must be fainter than 16", o.brightest_v);
            fault(text);
        }
        if (o.nights.size() < 2) {
            fault("is here on 1 night; every object must be observed on 2");
        }
        for (const auto &night : o.nights) {
            if (night.second.positions < 3) {
                fault("has " + std::to_string(night.second.positions) +
                    " positions on a night; 3 to 5 are asked for");
            } else if (night.second.positions > 5) {
                out.push_back({false, name + " has " +
                    std::to_string(night.second.positions) + " positions "
                    "on a night; the MPC asks for 3 to 5"});
            }
            if (night.second.magnitudes < 1) {
                fault("has no magnitude on a night; each object needs at "
                    "least 1 each night");
            }
        }
        if (o.nights.size() >= 2) {
            const double days = (o.nights.rbegin()->second.seconds -
                o.nights.begin()->second.seconds) / 86400.0;
            if (days > 7.5) {
                char text[96];
                std::snprintf(text, sizeof text, " has its nights %.0f "
                    "days apart; the MPC prefers less than a week", days);
                out.push_back({false, name + text});
            }
        }
        if (good) {
            ++qualifying;
        }
        if (progress != nullptr) {
            Application_object entry_out;
            entry_out.packed = entry.first;
            entry_out.numbered = o.numbered;
            entry_out.near_earth = o.near_earth;
            entry_out.predicted_v = o.brightest_v;
            bool nights_good = true;
            for (const auto &night : o.nights) {
                entry_out.positions.push_back(night.second.positions);
                nights_good = nights_good && night.second.positions >= 3 &&
                    night.second.magnitudes >= 1;
            }
            entry_out.qualifies = good;
            entry_out.needs_a_night = !good && o.numbered && o.near_earth &&
                o.brightest_v > 16.0 && o.nights.size() == 1 && nights_good;
            progress->push_back(entry_out);
        }
    }
    if (progress != nullptr) {
        // In the order the positions list the objects.
        std::stable_sort(progress->begin(), progress->end(),
            [](const Application_object &a, const Application_object &b) {
                return object_before(a.packed, b.packed) &&
                    a.packed != b.packed;
            });
    }
    if (qualifying < 10) {
        error(std::to_string(qualifying) + (qualifying == 1 ? " object "
            "meets" : " objects meet") + " the rules of a code "
            "application; at least 10 are needed");
    }
    return out;
}

}  // namespace objectica
