// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/frame/observatory.cpp
// Purpose:       Loading the observatory file, matching frames to rigs, and
//                applying each rig's time rule and site check.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.4.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "observatory.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <stdexcept>

#include "json.hpp"

namespace objectica {

namespace {

using Json = nlohmann::json;

// The list of strings under `key`; empty when the key is absent.
std::vector<std::string>
string_list(const Json &obj, const char *key)
{
    std::vector<std::string> out;
    if (obj.contains(key)) {
        for (const Json &item : obj.at(key)) {
            out.push_back(item.get<std::string>());
        }
    }
    return out;
}

// The number under `key`; nothing when the key is absent or null.
std::optional<double>
optional_number(const Json &obj, const char *key)
{
    if (obj.contains(key) && !obj.at(key).is_null()) {
        return obj.at(key).get<double>();
    }
    return std::nullopt;
}

// Reads a rig's "time" section; what it leaves out takes the default of
// Time_rule. Throws std::runtime_error for an unknown source or clock, or a
// negative midpoint_gap_tolerance_s.
Time_rule
parse_time_rule(const Json &obj)
{
    Time_rule rule;
    const std::string source = obj.value("source", "start_plus_half");
    if (source == "start_plus_half") {
        rule.source = Time_source::StartPlusHalf;
    } else if (source == "program_midpoint") {
        rule.source = Time_source::ProgramMidpoint;
    } else {
        throw std::runtime_error("time source '" + source +
            "' must be start_plus_half or program_midpoint");
    }
    const std::string clock = obj.value("clock", "unknown");
    if (clock == "unknown") {
        rule.clock = Clock_kind::Unknown;
    } else if (clock == "network") {
        rule.clock = Clock_kind::Network;
    } else if (clock == "gps") {
        rule.clock = Clock_kind::Gps;
    } else if (clock == "gps_pps") {
        rule.clock = Clock_kind::GpsPps;
    } else {
        throw std::runtime_error("clock '" + clock +
            "' must be unknown, network, gps or gps_pps");
    }
    rule.delay_s = obj.value("delay_s", 0.0);
    rule.random_uncertainty_s = optional_number(obj, "random_uncertainty_s");
    rule.systematic_uncertainty_s =
        optional_number(obj, "systematic_uncertainty_s");
    rule.usual_midpoint_gap_s = optional_number(obj, "usual_midpoint_gap_s");
    rule.midpoint_gap_tolerance_s =
        obj.value("midpoint_gap_tolerance_s", 0.2);
    if (rule.midpoint_gap_tolerance_s < 0.0) {
        throw std::runtime_error("midpoint_gap_tolerance_s is negative");
    }
    return rule;
}

// True when `value` is set and contains at least 1 of `parts` as a substring.
bool
contains_any(const std::optional<std::string> &value,
    const std::vector<std::string> &parts)
{
    if (!value) {
        return false;
    }
    for (const std::string &part : parts) {
        if (value->find(part) != std::string::npos) {
            return true;
        }
    }
    return false;
}

// Seconds with a sign and 3 decimals, as "+0.250 s".
std::string
seconds_text(double v)
{
    char buf[48];
    std::snprintf(buf, sizeof buf, "%+.3f s", v);
    return buf;
}

}  // namespace

// Reads the observatory file's JSON; every section is optional. Throws
// std::runtime_error for text that is not JSON, a value out of range, a site
// defined twice or a rig that names an undefined site.
Observatory
parse_observatory(const std::string &json_text)
{
    Json root;
    try {
        root = Json::parse(json_text);
    } catch (const Json::parse_error &e) {
        throw std::runtime_error(std::string("observatory: ") + e.what());
    }
    Observatory obs;
    try {
        obs.wbpp_log_dirs = string_list(root, "wbpp_log_dirs");
        if (root.contains("archive")) {
            const Json &a = root.at("archive");
            obs.archive.roots = string_list(a, "roots");
            obs.archive.levels = string_list(a, "levels");
            if (obs.archive.roots.empty() != obs.archive.levels.empty()) {
                throw std::runtime_error(
                    "archive needs both roots and levels, or neither");
            }
        }
        if (root.contains("data")) {
            const Json &d = root.at("data");
            obs.data.dir = d.value("dir", std::string());
            obs.data.jpl_contact = d.value("jpl_contact", std::string());
            if (d.contains("sources")) {
                for (const auto &item : d.at("sources").items()) {
                    obs.data.sources.emplace_back(item.key(),
                        item.value().get<std::string>());
                }
            }
        }
        if (root.contains("mpc")) {
            const Json &m = root.at("mpc");
            obs.mpc.online = m.value("online", false);
            obs.mpc.url = m.value("url", std::string());
            obs.mpc.orbit_max_age_days =
                optional_number(m, "orbit_max_age_days");
            obs.mpc.contact = m.value("contact", std::string());
            obs.mpc.submit_test_root =
                m.value("submit_test_root", std::string());
            obs.mpc.submit_live_root =
                m.value("submit_live_root", std::string());
            obs.mpc.submission_status_url =
                m.value("submission_status_url", std::string());
            if (obs.mpc.orbit_max_age_days &&
                !(*obs.mpc.orbit_max_age_days >= 0.0)) {
                throw std::runtime_error(
                    "mpc: orbit_max_age_days must not be negative");
            }
        }
        if (root.contains("nina")) {
            const Json &n = root.at("nina");
            obs.nina.template_path = n.value("template", std::string());
            obs.nina.sequence_folder =
                n.value("sequence_folder", std::string());
            obs.nina.time_zone = n.value("time_zone", std::string());
            obs.nina.preparation_minutes =
                optional_number(n, "preparation_minutes");
            obs.nina.api = n.value("api", std::string());
            if (obs.nina.preparation_minutes &&
                !(*obs.nina.preparation_minutes >= 0.0)) {
                throw std::runtime_error(
                    "nina: preparation_minutes must not be negative");
            }
        }
        if (root.contains("database")) {
            const Json &d = root.at("database");
            obs.database.present = true;
            obs.database.host = d.value("host", std::string());
            obs.database.port = d.value("port", 0);
            obs.database.socket = d.value("socket", std::string());
            obs.database.name = d.value("name", std::string());
            obs.database.user = d.value("user", std::string());
            obs.database.password_file =
                d.value("password_file", std::string());
            if (obs.database.port < 0 || obs.database.port > 65535) {
                throw std::runtime_error(
                    "database: port must be from 0 to 65535");
            }
        }
        if (root.contains("report")) {
            const Json &r = root.at("report");
            obs.report.mpc_code = r.value("mpc_code", std::string());
            obs.report.observatory_name =
                r.value("observatory_name", std::string());
            obs.report.submitter = r.value("submitter", std::string());
            obs.report.institution = r.value("institution", std::string());
            obs.report.observers = string_list(r, "observers");
            obs.report.measurers = string_list(r, "measurers");
            obs.report.position_source =
                r.value("position_source", std::string());
        }
        if (root.contains("catalog")) {
            const Json &c = root.at("catalog");
            obs.catalog.online = c.value("online", false);
            obs.catalog.url = c.value("url", std::string());
            obs.catalog.cache_dir = c.value("cache_dir", std::string());
            obs.catalog.margin_deg = optional_number(c, "margin_deg");
            obs.catalog.fetch_faintest =
                optional_number(c, "fetch_faintest");
            obs.catalog.timeout_s = optional_number(c, "timeout_s");
            obs.catalog.source = c.value("source", std::string());
            obs.catalog.grappa3e_dir =
                c.value("grappa3e_dir", std::string());
            if (!obs.catalog.source.empty() &&
                obs.catalog.source != "gaia" &&
                obs.catalog.source != "grappa3e") {
                throw std::runtime_error("catalog: source is '" +
                    obs.catalog.source + "'; it must be \"gaia\" or "
                    "\"grappa3e\"");
            }
            if ((obs.catalog.margin_deg && *obs.catalog.margin_deg < 0.0) ||
                (obs.catalog.timeout_s && !(*obs.catalog.timeout_s > 0.0))) {
                throw std::runtime_error(
                    "catalog: margin_deg must not be negative and "
                    "timeout_s must be above 0");
            }
        }
        if (root.contains("sites")) {
            for (const Json &s : root.at("sites")) {
                Site site;
                site.name = s.at("name").get<std::string>();
                site.latitude_deg = s.at("latitude_deg").get<double>();
                site.longitude_deg = s.at("longitude_deg").get<double>();
                site.elevation_m = s.at("elevation_m").get<double>();
                site.match_tolerance_deg =
                    s.value("match_tolerance_deg", 0.05);
                if (std::fabs(site.latitude_deg) > 90.0 ||
                    std::fabs(site.longitude_deg) > 180.0) {
                    throw std::runtime_error("site '" + site.name +
                        "': latitude must be within 90 and longitude within "
                        "180 degrees, east positive");
                }
                if (find_site(obs, site.name) != nullptr) {
                    throw std::runtime_error("site '" + site.name +
                        "' is defined twice");
                }
                obs.sites.push_back(site);
            }
        }
        if (root.contains("rigs")) {
            for (const Json &r : root.at("rigs")) {
                Rig rig;
                rig.name = r.at("name").get<std::string>();
                rig.site = r.value("site", "");
                if (!rig.site.empty() &&
                    find_site(obs, rig.site) == nullptr) {
                    throw std::runtime_error("rig '" + rig.name +
                        "' names site '" + rig.site +
                        "', which is not defined");
                }
                if (r.contains("match")) {
                    const Json &m = r.at("match");
                    rig.instrument_any = string_list(m, "instrument_any");
                    rig.telescope_any = string_list(m, "telescope_any");
                    if (m.contains("width")) {
                        rig.width = m.at("width").get<long>();
                    }
                    if (m.contains("height")) {
                        rig.height = m.at("height").get<long>();
                    }
                    rig.focal_min_mm = optional_number(m, "focal_min_mm");
                    rig.focal_max_mm = optional_number(m, "focal_max_mm");
                }
                if (r.contains("time")) {
                    try {
                        rig.time = parse_time_rule(r.at("time"));
                    } catch (const std::runtime_error &e) {
                        throw std::runtime_error("rig '" + rig.name + "': " +
                            e.what());
                    }
                }
                if (r.contains("telescope")) {
                    const Json &t = r.at("telescope");
                    rig.telescope.name = t.value("name", std::string());
                    rig.telescope.design = t.value("design", std::string());
                    rig.telescope.detector =
                        t.value("detector", std::string());
                    rig.telescope.mode = t.value("mode", std::string());
                    rig.telescope.aperture_m =
                        optional_number(t, "aperture_m");
                    rig.telescope.f_ratio = optional_number(t, "f_ratio");
                    if ((rig.telescope.aperture_m &&
                        !(*rig.telescope.aperture_m > 0.0)) ||
                        (rig.telescope.f_ratio &&
                        !(*rig.telescope.f_ratio > 0.0))) {
                        throw std::runtime_error("rig '" + rig.name +
                            "': telescope aperture_m and f_ratio must be "
                            "above 0");
                    }
                }
                obs.rigs.push_back(std::move(rig));
            }
        }
    } catch (const Json::exception &e) {
        throw std::runtime_error(std::string("observatory: ") + e.what());
    }
    return obs;
}

// Reads the observatory file at `path`. Throws std::runtime_error naming the
// path when the file cannot be opened or its text is refused.
Observatory
load_observatory(const std::string &path)
{
    std::ifstream in(path);
    if (!in) {
        throw std::runtime_error(path + ": cannot open observatory file");
    }
    std::ostringstream text;
    text << in.rdbuf();
    try {
        return parse_observatory(text.str());
    } catch (const std::runtime_error &e) {
        throw std::runtime_error(path + ": " + e.what());
    }
}

// The site of this name, or null.
const Site *
find_site(const Observatory &obs, const std::string &name)
{
    for (const Site &s : obs.sites) {
        if (s.name == name) {
            return &s;
        }
    }
    return nullptr;
}

// The rig of this name, or null.
const Rig *
find_rig(const Observatory &obs, const std::string &name)
{
    for (const Rig &r : obs.rigs) {
        if (r.name == name) {
            return &r;
        }
    }
    return nullptr;
}

// Matches the folders between a root and the file name to the layout's levels,
// in order, and returns what the longest root that fits captured, so a root
// inside another (lights/MPC inside lights) is read as itself and its name
// is not taken for a level. Folders below the last level are not looked at.
Path_facts
read_archive_path(const Archive_layout &layout, const std::string &path)
{
    Path_facts none;
    std::vector<std::string> roots = layout.roots;
    std::stable_sort(roots.begin(), roots.end(), [](const std::string &a,
        const std::string &b) {
        return a.size() > b.size();
    });
    for (std::string root : roots) {
        while (root.size() > 1 && root.back() == '/') {
            root.pop_back();
        }
        if (path.size() <= root.size() + 1 ||
            path.compare(0, root.size(), root) != 0 ||
            path[root.size()] != '/') {
            continue;
        }
        // Folder names between the root and the file name.
        std::vector<std::string> folders;
        std::string current;
        for (std::size_t i = root.size() + 1; i < path.size(); ++i) {
            if (path[i] == '/') {
                folders.push_back(current);
                current.clear();
            } else {
                current.push_back(path[i]);
            }
        }
        if (folders.size() < layout.levels.size()) {
            continue;
        }
        Path_facts facts;
        bool fits = true;
        for (std::size_t i = 0; i < layout.levels.size() && fits; ++i) {
            const std::string &level = layout.levels[i];
            const std::string &name = folders[i];
            if (level == "{rig}") {
                facts.rig = name;
            } else if (level == "{object}") {
                facts.object = name;
            } else if (level == "{night}") {
                facts.night = name;
            } else if (level == "{filter}") {
                facts.filter = name;
            } else if (level != "{}") {
                fits = level == name;
            }
        }
        if (fits) {
            facts.in_archive = true;
            return facts;
        }
    }
    return none;
}

// Names the frame's rig from the archive path when that gives one, otherwise
// from the match rules, with a warning where the 2 differ or the archive's
// name has no entry.
Rig_identity
identify_rig(const Observatory &obs, const Frame_meta &meta, long width,
    long height, const Path_facts &path_facts)
{
    Rig_identity id;
    const Rig *matched = match_rig(obs, meta, width, height);
    if (!path_facts.rig.empty()) {
        id.name = path_facts.rig;
        id.source = Rig_source::ArchivePath;
        id.settings = find_rig(obs, id.name);
        if (id.settings == nullptr) {
            id.warnings.push_back("the archive files this frame under rig '" +
                id.name + "', which has no entry in the observatory file");
        }
        if (matched != nullptr && matched->name != id.name) {
            id.warnings.push_back("the archive says rig '" + id.name +
                "' but the match rules say '" + matched->name +
                "'; the archive's name is used");
        }
        return id;
    }
    if (matched != nullptr) {
        id.name = matched->name;
        id.source = Rig_source::MatchRules;
        id.settings = matched;
    }
    return id;
}

// The source in words for display: "archive path", "match rules" or "none".
const char *
rig_source_name(Rig_source source)
{
    switch (source) {
    case Rig_source::ArchivePath:
        return "archive path";
    case Rig_source::MatchRules:
        return "match rules";
    case Rig_source::None:
        break;
    }
    return "none";
}

// The first rig whose set conditions (instrument, telescope, width, height,
// focal length range in mm) all hold for the frame, or null.
const Rig *
match_rig(const Observatory &obs, const Frame_meta &meta, long width,
    long height)
{
    for (const Rig &rig : obs.rigs) {
        int conditions = 0;
        bool ok = true;
        if (!rig.instrument_any.empty()) {
            ++conditions;
            ok = ok && contains_any(meta.instrument, rig.instrument_any);
        }
        if (!rig.telescope_any.empty()) {
            ++conditions;
            ok = ok && contains_any(meta.telescope, rig.telescope_any);
        }
        if (rig.width) {
            ++conditions;
            ok = ok && *rig.width == width;
        }
        if (rig.height) {
            ++conditions;
            ok = ok && *rig.height == height;
        }
        if (rig.focal_min_mm) {
            ++conditions;
            ok = ok && meta.focal_length_mm &&
                *meta.focal_length_mm >= *rig.focal_min_mm;
        }
        if (rig.focal_max_mm) {
            ++conditions;
            ok = ok && meta.focal_length_mm &&
                *meta.focal_length_mm <= *rig.focal_max_mm;
        }
        if (conditions > 0 && ok) {
            return &rig;
        }
    }
    return nullptr;
}

// Applies the rig's time rule (the default rule for a null rig) to give the
// mid-exposure time, with the rule's delay added, and lists every reason the
// time is suspect.
Frame_timing
resolve_timing(const Frame_meta &meta, const Rig *rig)
{
    Frame_timing out;
    // A reference, not a copy: copying the rule makes GCC 13 warn, wrongly,
    // that its optional members may be uninitialized.
    static const Time_rule k_default_rule;
    const Time_rule &rule = rig != nullptr ? rig->time : k_default_rule;

    std::optional<Utc_time> start_plus_half;
    if (meta.date_obs && meta.exposure_s && *meta.exposure_s > 0.0) {
        start_plus_half =
            add_seconds(*meta.date_obs, *meta.exposure_s / 2.0);
    }
    if (start_plus_half && meta.date_avg) {
        out.midpoint_gap_s =
            seconds_between(*start_plus_half, *meta.date_avg);
    }

    std::optional<Utc_time> base;
    if (rule.source == Time_source::ProgramMidpoint) {
        out.rule = "program midpoint (DATE-AVG)";
        base = meta.date_avg;
        if (!base) {
            out.reasons.push_back(
                "the rule needs DATE-AVG, which the header lacks");
        }
    } else {
        out.rule = "start plus half the exposure";
        base = start_plus_half;
        if (!base) {
            out.reasons.push_back("the rule needs DATE-OBS and a positive "
                "exposure, which the header lacks");
        }
    }
    if (rule.delay_s != 0.0) {
        out.rule += ", delay " + seconds_text(rule.delay_s);
    }
    if (base) {
        out.mid_exposure = add_seconds(*base, rule.delay_s);
    }

    if (rig == nullptr) {
        out.rule += " (no rig matched; default rule)";
        out.reasons.push_back(
            "no rig matched, so no time rule has been stated for this frame");
    }
    if (rule.usual_midpoint_gap_s && out.midpoint_gap_s) {
        const double off = *out.midpoint_gap_s - *rule.usual_midpoint_gap_s;
        if (std::fabs(off) > rule.midpoint_gap_tolerance_s) {
            out.reasons.push_back("the 2 midpoints differ by " +
                seconds_text(*out.midpoint_gap_s) + ", usual for this rig " +
                seconds_text(*rule.usual_midpoint_gap_s));
        }
    }
    out.suspect = !out.reasons.empty();
    return out;
}

// Decides the frame's site from the header's position and the rig's site, with
// notes and warnings. A header elevation more than 10 m from the chosen site's
// is a warning; the configured value stands.
Site_result
resolve_site(const Frame_meta &meta, const Observatory &obs, const Rig *rig)
{
    Site_result out;
    const Site *rig_site =
        rig != nullptr && !rig->site.empty() ? find_site(obs, rig->site)
                                             : nullptr;
    const bool has_position = meta.site_lat_deg && meta.site_long_deg;

    if (has_position) {
        // Which configured site, if any, the header's position falls on.
        const Site *at = nullptr;
        for (const Site &s : obs.sites) {
            if (std::fabs(*meta.site_lat_deg - s.latitude_deg) <=
                s.match_tolerance_deg &&
                std::fabs(*meta.site_long_deg - s.longitude_deg) <=
                s.match_tolerance_deg) {
                at = &s;
                break;
            }
        }
        if (rig_site != nullptr && at == rig_site) {
            out.site = rig_site;
            out.notes.push_back("header position agrees with the rig's site");
        } else if (rig_site != nullptr) {
            out.warnings.push_back("header position is not at the rig's "
                "site '" + rig_site->name + "'" +
                (at != nullptr ? "; it is at '" + at->name + "'" : "") +
                "; site left unknown");
        } else if (at != nullptr) {
            out.site = at;
            out.notes.push_back("site taken from the header position");
        } else {
            out.warnings.push_back(
                "header position matches no configured site");
        }
        // Elevation is compared only once the site is settled.
        if (out.site != nullptr && meta.site_elev_m &&
            std::fabs(*meta.site_elev_m - out.site->elevation_m) > 10.0) {
            char buf[120];
            std::snprintf(buf, sizeof buf, "header elevation %.1f m differs "
                "from the configured %.1f m; the configured value is used",
                *meta.site_elev_m, out.site->elevation_m);
            out.warnings.push_back(buf);
        }
    } else if (rig_site != nullptr) {
        out.site = rig_site;
        out.notes.push_back(
            "header has no position; the rig's site is taken on trust");
    } else {
        out.warnings.push_back(
            "header has no position and the rig has no fixed site");
    }
    return out;
}

// The clock kind as the observatory file writes it: "network", "gps",
// "gps_pps" or "unknown".
const char *
clock_kind_name(Clock_kind kind)
{
    switch (kind) {
    case Clock_kind::Network:
        return "network";
    case Clock_kind::Gps:
        return "gps";
    case Clock_kind::GpsPps:
        return "gps_pps";
    case Clock_kind::Unknown:
        break;
    }
    return "unknown";
}

}  // namespace objectica
