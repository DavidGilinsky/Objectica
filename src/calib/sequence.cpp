// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/calib/sequence.cpp
// Purpose:       Implementation of frame description and sequence grouping.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "sequence.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <tuple>

namespace objectica {

namespace {

// The key's members as a tuple of references, in the order sequences sort by.
auto
tie_key(const Sequence_key &k)
{
    return std::tie(k.rig, k.night, k.field, k.filter, k.width, k.height,
        k.exposure_s, k.gain, k.offset, k.binning);
}

}  // namespace

// Orders keys by rig, night, field, filter, then size and settings.
bool
Sequence_key::operator<(const Sequence_key &other) const
{
    return tie_key(*this) < tie_key(other);
}

// True when every member is equal.
bool
Sequence_key::operator==(const Sequence_key &other) const
{
    return tie_key(*this) == tie_key(other);
}

// The field's label: the archive's object folder, else the header's object
// name without spaces and in upper case, else the pointing in degrees to 1
// decimal, else "unknown".
std::string
field_label(const Frame_meta &meta, const Path_facts &path_facts)
{
    if (!path_facts.object.empty()) {
        return path_facts.object;
    }
    if (meta.object) {
        std::string label;
        for (char c : *meta.object) {
            if (!std::isspace(static_cast<unsigned char>(c))) {
                label.push_back(static_cast<char>(
                    std::toupper(static_cast<unsigned char>(c))));
            }
        }
        if (!label.empty()) {
            return label;
        }
    }
    if (meta.ra_deg && meta.dec_deg) {
        char buf[40];
        std::snprintf(buf, sizeof buf, "RA%.1f%+.1f", *meta.ra_deg,
            *meta.dec_deg);
        return buf;
    }
    return "unknown";
}

// The date, as YYYY-MM-DD, of the instant moved to local mean time at this
// longitude (degrees, east positive) and back 12 hours.
std::string
night_of(Utc_time mid_exposure, double longitude_deg)
{
    // Local mean time, moved back 12 hours so the date rolls at local noon.
    const double shift_s = longitude_deg / 15.0 * 3600.0 - 12.0 * 3600.0;
    return format_utc(add_seconds(mid_exposure, shift_s), 0).substr(0, 10);
}

// Resolves the header, then the rig, site, timing, field, filter and night of
// one frame. The archive path's filter and night are used when it gives them;
// otherwise the night comes from the time and the site's longitude (the
// header's when no site is settled), and stays empty without both.
Sequence_frame
describe_frame(const std::string &path, const Header &header, long width,
    long height, const Dialect_table &table, const Observatory &obs)
{
    Sequence_frame f;
    f.path = path;
    f.width = width;
    f.height = height;
    f.meta = resolve_frame_meta(header, table);
    const Path_facts facts = read_archive_path(obs.archive, path);
    f.rig = identify_rig(obs, f.meta, width, height, facts);
    f.site = resolve_site(f.meta, obs, f.rig.settings);
    f.timing = resolve_timing(f.meta, f.rig.settings);
    f.field = field_label(f.meta, facts);
    f.filter = !facts.filter.empty() ? facts.filter :
        f.meta.filter.value_or("-");

    // The archive's night is the filing tool's decision and is kept. Without
    // one, the night follows from the time and the best longitude known.
    if (!facts.night.empty()) {
        f.night = facts.night;
    } else if (f.timing.mid_exposure || f.meta.date_obs) {
        const Utc_time t = f.timing.mid_exposure ? *f.timing.mid_exposure :
            *f.meta.date_obs;
        std::optional<double> longitude;
        if (f.site.site != nullptr) {
            longitude = f.site.site->longitude_deg;
        } else if (f.meta.site_long_deg) {
            longitude = f.meta.site_long_deg;
        }
        if (longitude) {
            f.night = night_of(t, *longitude);
        }
    }
    return f;
}

// Groups the light frames by key, sorts each group by mid-exposure time
// (frames without one last, ties by path), and counts frames with suspect or
// no timing and each distinct warning.
std::vector<Sequence>
build_sequences(std::vector<Sequence_frame> frames, int &skipped)
{
    skipped = 0;
    std::map<Sequence_key, Sequence> groups;
    for (Sequence_frame &f : frames) {
        if (f.meta.frame_type != Frame_type::Light) {
            ++skipped;
            continue;
        }
        Sequence_key key;
        key.rig = f.rig.name.empty() ? "unknown" : f.rig.name;
        key.night = f.night.empty() ? "unknown" : f.night;
        key.field = f.field;
        key.filter = f.filter;
        key.width = f.width;
        key.height = f.height;
        key.exposure_s = f.meta.exposure_s.value_or(0.0);
        key.gain = f.meta.gain.value_or(-1.0);
        key.offset = f.meta.offset.value_or(-1.0);
        key.binning = f.meta.binning.value_or(1.0);
        Sequence &seq = groups[key];
        seq.key = key;
        seq.frames.push_back(std::move(f));
    }

    std::vector<Sequence> out;
    for (auto &entry : groups) {
        Sequence &seq = entry.second;
        std::stable_sort(seq.frames.begin(), seq.frames.end(),
            [](const Sequence_frame &a, const Sequence_frame &b) {
                const bool ta = a.timing.mid_exposure.has_value();
                const bool tb = b.timing.mid_exposure.has_value();
                if (ta != tb) {
                    return ta;    // frames with a time come first
                }
                if (ta && a.timing.mid_exposure->ns !=
                    b.timing.mid_exposure->ns) {
                    return a.timing.mid_exposure->ns <
                        b.timing.mid_exposure->ns;
                }
                return a.path < b.path;
            });
        std::map<std::string, int> counts;
        for (const Sequence_frame &f : seq.frames) {
            if (!f.timing.mid_exposure) {
                ++seq.without_time;
            } else if (f.timing.suspect) {
                ++seq.timing_suspect;
            }
            for (const std::string &w : f.rig.warnings) {
                ++counts["rig: " + w];
            }
            for (const std::string &w : f.site.warnings) {
                ++counts["site: " + w];
            }
            for (const std::string &w : f.meta.warnings) {
                ++counts["header: " + w];
            }
        }
        seq.warnings.assign(counts.begin(), counts.end());
        out.push_back(std::move(seq));
    }
    return out;
}

}  // namespace objectica
