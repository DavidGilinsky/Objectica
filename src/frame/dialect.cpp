// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/frame/dialect.cpp
// Purpose:       Loading the dialect table and resolving a header through
//                it.
// Created:       2026-12-10
// Last Modified: 2026-12-10
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "dialect.hpp"

#include <cctype>
#include <cmath>
#include <fstream>
#include <sstream>
#include <stdexcept>

#include "angle.hpp"
#include "json.hpp"

namespace objectica {

namespace {

using Json = nlohmann::json;

std::string
lower(std::string s)
{
    for (char &c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::vector<Key_ref>
parse_key_refs(const Json &list, const std::string &field)
{
    if (!list.is_array()) {
        throw std::runtime_error("field '" + field + "' must be a list");
    }
    std::vector<Key_ref> refs;
    for (const Json &item : list) {
        Key_ref ref;
        if (item.is_string()) {
            ref.keyword = item.get<std::string>();
        } else if (item.is_object() && item.contains("keyword")) {
            ref.keyword = item.at("keyword").get<std::string>();
            ref.west_positive = item.value("west_positive", false);
        } else {
            throw std::runtime_error("field '" + field +
                "': each entry must be a keyword or {\"keyword\": ...}");
        }
        refs.push_back(ref);
    }
    return refs;
}

std::map<std::string, std::vector<Key_ref>>
parse_fields(const Json &obj)
{
    std::map<std::string, std::vector<Key_ref>> out;
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        out[it.key()] = parse_key_refs(it.value(), it.key());
    }
    return out;
}

std::map<std::string, std::string>
parse_frame_types(const Json &obj)
{
    std::map<std::string, std::string> out;
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        out[lower(it.key())] = it.value().get<std::string>();
    }
    return out;
}

Frame_type
frame_type_from_name(const std::string &name)
{
    static const std::pair<const char *, Frame_type> k_names[] = {
        {"light", Frame_type::Light},
        {"dark", Frame_type::Dark},
        {"flat", Frame_type::Flat},
        {"bias", Frame_type::Bias},
        {"flat_dark", Frame_type::FlatDark},
        {"master_dark", Frame_type::MasterDark},
        {"master_flat", Frame_type::MasterFlat},
        {"master_bias", Frame_type::MasterBias},
    };
    for (const auto &entry : k_names) {
        if (name == entry.first) {
            return entry.second;
        }
    }
    return Frame_type::Unknown;
}

// Picks the dialect and gives lookups that fall back to the defaults.
class Resolver {
public:
    Resolver(const Header &header, const Dialect_table &table,
        Frame_meta &meta)
        : header_(header), table_(table), meta_(meta)
    {
        for (const Dialect &d : table.dialects) {
            for (const auto &m : d.match) {
                const auto value = header.text(m.first);
                if (value && value->compare(0, m.second.size(), m.second)
                    == 0) {
                    dialect_ = &d;
                    break;
                }
            }
            if (dialect_ != nullptr) {
                break;
            }
        }
        meta.dialect = dialect_ != nullptr ? dialect_->name : "unknown";
    }

    const std::vector<Key_ref> &
    refs(const std::string &field) const
    {
        static const std::vector<Key_ref> k_none;
        if (dialect_ != nullptr) {
            const auto it = dialect_->fields.find(field);
            if (it != dialect_->fields.end()) {
                return it->second;
            }
        }
        const auto it = table_.default_fields.find(field);
        return it != table_.default_fields.end() ? it->second : k_none;
    }

    // First keyword of the field that is present with a value.
    const Key_ref *
    first_present(const std::string &field) const
    {
        for (const Key_ref &ref : refs(field)) {
            if (header_.text(ref.keyword)) {
                return &ref;
            }
        }
        return nullptr;
    }

    std::optional<std::string>
    text(const std::string &field)
    {
        const Key_ref *ref = first_present(field);
        if (ref == nullptr) {
            return std::nullopt;
        }
        meta_.sources[field] = ref->keyword;
        return header_.text(ref->keyword);
    }

    std::optional<double>
    number(const std::string &field)
    {
        const Key_ref *ref = first_present(field);
        if (ref == nullptr) {
            return std::nullopt;
        }
        const auto value = header_.number(ref->keyword);
        if (!value) {
            meta_.warnings.push_back(ref->keyword + " = '" +
                *header_.text(ref->keyword) + "' is not a number");
            return std::nullopt;
        }
        meta_.sources[field] = ref->keyword;
        return value;
    }

    std::optional<Utc_time>
    time(const std::string &field)
    {
        const Key_ref *ref = first_present(field);
        if (ref == nullptr) {
            return std::nullopt;
        }
        const std::string raw = *header_.text(ref->keyword);
        const auto value = parse_utc(raw);
        if (!value) {
            meta_.warnings.push_back(ref->keyword + " = '" + raw +
                "' is not a date and time");
            return std::nullopt;
        }
        meta_.sources[field] = ref->keyword;
        return value;
    }

    // An angle in degrees. `hours_if_sexagesimal` is for right ascension,
    // which programs write in hours when they use 3 fields and in degrees
    // when they use a plain number. Every keyword of the field that is
    // present is read; the first wins, and any that differs from it by more
    // than `tolerance_deg` is reported.
    std::optional<double>
    angle(const std::string &field, bool hours_if_sexagesimal,
        double tolerance_deg)
    {
        std::optional<double> chosen;
        std::string chosen_key;
        for (const Key_ref &ref : refs(field)) {
            const auto raw = header_.text(ref.keyword);
            if (!raw) {
                continue;
            }
            const auto parsed = parse_angle(*raw);
            if (!parsed) {
                meta_.warnings.push_back(ref.keyword + " = '" + *raw +
                    "' is not an angle");
                continue;
            }
            double deg = parsed->value;
            if (hours_if_sexagesimal && parsed->sexagesimal) {
                deg *= 15.0;
            }
            if (ref.west_positive) {
                deg = -deg;
            }
            if (!chosen) {
                chosen = deg;
                chosen_key = ref.keyword;
                meta_.sources[field] = ref.keyword;
            } else if (std::fabs(deg - *chosen) > tolerance_deg) {
                std::ostringstream w;
                w.precision(8);
                w << field << ": " << chosen_key << " gives " << *chosen
                  << " but " << ref.keyword << " gives " << deg;
                meta_.warnings.push_back(w.str());
            }
        }
        return chosen;
    }

    Frame_type
    frame_type()
    {
        const auto raw = text("frame_type");
        if (!raw) {
            return Frame_type::Unknown;
        }
        const std::string key = lower(*raw);
        if (dialect_ != nullptr) {
            const auto it = dialect_->frame_types.find(key);
            if (it != dialect_->frame_types.end()) {
                return frame_type_from_name(it->second);
            }
        }
        const auto it = table_.default_frame_types.find(key);
        if (it != table_.default_frame_types.end()) {
            return frame_type_from_name(it->second);
        }
        meta_.warnings.push_back("frame type '" + *raw +
            "' is not in the dialect table");
        return Frame_type::Unknown;
    }

private:
    const Header &header_;
    const Dialect_table &table_;
    Frame_meta &meta_;
    const Dialect *dialect_ = nullptr;
};

}  // namespace

Dialect_table
parse_dialect_table(const std::string &json_text)
{
    Json root;
    try {
        root = Json::parse(json_text);
    } catch (const Json::parse_error &e) {
        throw std::runtime_error(std::string("dialect table: ") + e.what());
    }
    Dialect_table table;
    try {
        table.default_fields = parse_fields(root.at("default_fields"));
        table.default_frame_types =
            parse_frame_types(root.at("default_frame_types"));
        for (const Json &d : root.at("dialects")) {
            Dialect dialect;
            dialect.name = d.at("name").get<std::string>();
            for (const Json &m : d.at("match")) {
                dialect.match.emplace_back(
                    m.at("keyword").get<std::string>(),
                    m.at("prefix").get<std::string>());
            }
            if (d.contains("fields")) {
                dialect.fields = parse_fields(d.at("fields"));
            }
            if (d.contains("frame_types")) {
                dialect.frame_types = parse_frame_types(d.at("frame_types"));
            }
            table.dialects.push_back(std::move(dialect));
        }
    } catch (const Json::exception &e) {
        throw std::runtime_error(std::string("dialect table: ") + e.what());
    }
    return table;
}

Dialect_table
load_dialect_table(const std::string &path)
{
    std::ifstream in(path);
    if (!in) {
        throw std::runtime_error(path + ": cannot open dialect table");
    }
    std::ostringstream text;
    text << in.rdbuf();
    try {
        return parse_dialect_table(text.str());
    } catch (const std::runtime_error &e) {
        throw std::runtime_error(path + ": " + e.what());
    }
}

const char *
frame_type_name(Frame_type type)
{
    switch (type) {
    case Frame_type::Light:
        return "light";
    case Frame_type::Dark:
        return "dark";
    case Frame_type::Flat:
        return "flat";
    case Frame_type::Bias:
        return "bias";
    case Frame_type::FlatDark:
        return "flat_dark";
    case Frame_type::MasterDark:
        return "master_dark";
    case Frame_type::MasterFlat:
        return "master_flat";
    case Frame_type::MasterBias:
        return "master_bias";
    case Frame_type::Unknown:
        break;
    }
    return "unknown";
}

Frame_meta
resolve_frame_meta(const Header &header, const Dialect_table &table)
{
    Frame_meta meta;
    Resolver r(header, table, meta);

    meta.frame_type = r.frame_type();
    meta.exposure_s = r.number("exposure_s");
    meta.date_obs = r.time("date_obs");
    meta.date_avg = r.time("date_avg");
    meta.instrument = r.text("instrument");
    meta.telescope = r.text("telescope");
    meta.object = r.text("object");
    meta.filter = r.text("filter");
    meta.gain = r.number("gain");
    meta.electrons_per_adu = r.number("electrons_per_adu");
    meta.offset = r.number("offset");
    meta.ccd_temp_c = r.number("ccd_temp_c");
    meta.focal_length_mm = r.number("focal_length_mm");
    meta.pixel_size_um = r.number("pixel_size_um");
    meta.binning = r.number("binning");

    // Pointing keywords disagree by design (commanded against reported), so
    // only a gross difference is worth a warning. Site keywords should agree
    // to about an arcsecond.
    meta.ra_deg = r.angle("ra", true, 0.5);
    meta.dec_deg = r.angle("dec", false, 0.5);
    meta.site_lat_deg = r.angle("site_lat", false, 0.001);
    meta.site_long_deg = r.angle("site_long", false, 0.001);
    meta.site_elev_m = r.number("site_elev_m");
    // Elevation is checked across keywords here because it is a plain number
    // and so does not pass through angle().
    {
        std::optional<double> first;
        std::string first_key;
        for (const Key_ref &ref : r.refs("site_elev_m")) {
            const auto v = header.number(ref.keyword);
            if (!v) {
                continue;
            }
            if (!first) {
                first = v;
                first_key = ref.keyword;
            } else if (std::fabs(*v - *first) > 5.0) {
                std::ostringstream w;
                w << "site_elev_m: " << first_key << " gives " << *first
                  << " but " << ref.keyword << " gives " << *v;
                meta.warnings.push_back(w.str());
            }
        }
    }

    meta.bayer_pattern = r.text("bayer_pattern");
    if (const auto v = r.number("bayer_x_offset")) {
        meta.bayer_x_offset = static_cast<int>(std::lround(*v));
    }
    if (const auto v = r.number("bayer_y_offset")) {
        meta.bayer_y_offset = static_cast<int>(std::lround(*v));
    }
    if (const auto v = r.text("row_order")) {
        meta.bottom_up = lower(*v) == "bottom-up";
    }
    meta.pier_side = r.text("pier_side");
    meta.has_wcs = header.has("CTYPE1") && header.has("CRVAL1");
    return meta;
}

std::optional<double>
pixel_scale_arcsec(const Frame_meta &meta)
{
    if (!meta.focal_length_mm || !meta.pixel_size_um || !meta.binning ||
        *meta.focal_length_mm <= 0.0) {
        return std::nullopt;
    }
    // 206.265 arcseconds per (micron / millimeter).
    return 206.265 * *meta.pixel_size_um * *meta.binning /
        *meta.focal_length_mm;
}

}  // namespace objectica
