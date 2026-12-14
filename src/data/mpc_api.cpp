// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/data/mpc_api.cpp
// Purpose:       Reading, asking for and keeping orbits from the Minor
//                Planet Center's API. See mpc_api.hpp.
// Created:       2026-12-12
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include "mpc_api.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <thread>

#include "designation.hpp"
#include "json.hpp"

namespace objectica {

namespace {

using Json = nlohmann::json;

constexpr double k_deg = 3.14159265358979323846 / 180.0;
constexpr const char *k_default_url = "https://data.minorplanetcenter.net/api";

// The number under that key, or NaN when the key is absent or holds no number.
double
number_or_nan(const Json &object, const char *key)
{
    if (!object.contains(key) || !object.at(key).is_number()) {
        return std::nan("");
    }
    return object.at(key).get<double>();
}

// The text under that key, or "" when the key is absent or holds no text.
std::string
text_or_empty(const Json &object, const char *key)
{
    if (!object.contains(key) || !object.at(key).is_string()) {
        return std::string();
    }
    return object.at(key).get<std::string>();
}

// The whole file, or none when it cannot be opened.
std::optional<std::string>
read_text(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

// Seconds on the steady clock, for spacing requests.
double
steady_seconds()
{
    return std::chrono::duration<double>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

}  // namespace

// Reads the first orbit of the answer: angles to radians, the epoch to a Julian
// date, the mean motion from the semimajor axis and the Gaussian constant.
// Throws std::runtime_error when the answer is refused or a part it needs is
// missing.
Mpc_orbit
parse_mpc_orbit(const std::string &response_text)
{
    Mpc_orbit out;
    try {
        const Json root = Json::parse(response_text);
        // The answer is a list: what was found, then a status number.
        if (!root.is_array() || root.empty() || !root.at(0).is_object() ||
            !root.at(0).contains("mpc_orb")) {
            throw std::runtime_error("not an answer of the orbits API");
        }
        const Json &list = root.at(0).at("mpc_orb");
        if (!list.is_array() || list.empty()) {
            throw std::runtime_error("the MPC has no orbit under that "
                "designation");
        }
        const Json &orb = list.at(0);
        const Json &system = orb.at("system_data");
        if (text_or_empty(system, "refsys") != "Ecliptic") {
            throw std::runtime_error("the orbit's reference system is '" +
                text_or_empty(system, "refsys") + "', not Ecliptic");
        }
        const Json &epoch = orb.at("epoch_data");
        const std::string scale = text_or_empty(epoch, "timesystem");
        if (text_or_empty(epoch, "timeform") != "MJD" ||
            (scale != "TDT" && scale != "TT")) {
            throw std::runtime_error("the orbit's epoch is not a modified "
                "Julian date in TT");
        }
        if (orb.contains("non_grav_booleans") &&
            orb.at("non_grav_booleans").value("non_gravs", false)) {
            throw std::runtime_error("the orbit has non-gravitational "
                "terms, which are not applied here");
        }
        const Json &kep = orb.at("KEP");
        const Json &names = kep.at("coefficient_names");
        const Json &values = kep.at("coefficient_values");
        const char *k_wanted[] = {"a", "e", "i", "node", "argperi",
            "mean_anomaly"};
        if (names.size() != 6 || values.size() != 6) {
            throw std::runtime_error("the Keplerian set does not hold 6 "
                "elements");
        }
        double v[6];
        for (int k = 0; k < 6; ++k) {
            if (names.at(k).get<std::string>() != k_wanted[k] ||
                !values.at(k).is_number()) {
                throw std::runtime_error(std::string("the Keplerian set's "
                    "element ") + std::to_string(k + 1) + " is not " +
                    k_wanted[k]);
            }
            v[k] = values.at(k).get<double>();
        }
        if (!(v[0] > 0.0) || !(v[1] >= 0.0) || !(v[1] < 1.0)) {
            throw std::runtime_error("the orbit is not an ellipse");
        }
        out.elements.epoch_jd_tt = epoch.at("epoch").get<double>() +
            2400000.5;
        out.elements.semimajor_axis_au = v[0];
        out.elements.eccentricity = v[1];
        out.elements.inclination = v[2] * k_deg;
        out.elements.ascending_node = v[3] * k_deg;
        out.elements.arg_perihelion = v[4] * k_deg;
        out.elements.mean_anomaly = v[5] * k_deg;
        out.elements.mean_motion = k_gauss / (v[0] * std::sqrt(v[0]));

        const Json &names_of = orb.at("designation_data");
        out.packed = text_or_empty(names_of, "packed_permid");
        if (out.packed.empty()) {
            out.packed = text_or_empty(names_of,
                "packed_primary_provisional_designation");
        }
        if (out.packed.empty()) {
            throw std::runtime_error("the orbit names no object");
        }
        if (orb.contains("magnitude_data")) {
            out.h = number_or_nan(orb.at("magnitude_data"), "H");
            out.g = number_or_nan(orb.at("magnitude_data"), "G");
        } else {
            out.h = out.g = std::nan("");
        }
        if (orb.contains("orbit_fit_statistics")) {
            const double u =
                number_or_nan(orb.at("orbit_fit_statistics"), "U_param");
            out.u = std::isfinite(u) ? static_cast<int>(u) : -1;
        }
        if (orb.contains("CAR") &&
            orb.at("CAR").contains("coefficient_uncertainties")) {
            const Json &s = orb.at("CAR").at("coefficient_uncertainties");
            double sum = 0.0;
            for (std::size_t k = 0; k < 3 && k < s.size(); ++k) {
                if (s.at(k).is_number()) {
                    sum += s.at(k).get<double>() * s.at(k).get<double>();
                }
            }
            out.sigma_position_au = std::sqrt(sum);
        }
        if (orb.contains("software_data")) {
            out.fitted = text_or_empty(orb.at("software_data"),
                "fitting_datetime");
        }
    } catch (const Json::exception &e) {
        throw std::runtime_error(std::string("the answer cannot be read: ") +
            e.what());
    }
    return out;
}

// Keeps a reference to the doorway and a copy of the settings.
Mpc_orbits::Mpc_orbits(Http &http, Mpc_orbit_settings settings)
    : http_(http), settings_(std::move(settings))
{
}

// Returns the kept answer when it is young enough. Otherwise asks the API,
// after waiting out pause_s since the last request, and keeps the answer on
// disk only when it reads as the orbit asked for.
std::optional<Mpc_orbit>
Mpc_orbits::get(const std::string &packed, std::string &note)
{
    note.clear();
    const std::string path = settings_.dir + "/" + packed + ".json";
    // What is kept, and how old it is.
    std::optional<Mpc_orbit> kept;
    double age_days = 0.0;
    if (const auto text = read_text(path)) {
        try {
            Mpc_orbit orbit = parse_mpc_orbit(*text);
            if (orbit.packed == packed) {
                kept = orbit;
                std::error_code ec;
                const auto written =
                    std::filesystem::last_write_time(path, ec);
                if (!ec) {
                    age_days = std::chrono::duration<double>(
                        std::filesystem::file_time_type::clock::now() -
                        written).count() / 86400.0;
                }
            }
        } catch (const std::runtime_error &) {
            // A kept answer that no longer reads is as good as none.
        }
    }
    if (kept && age_days <= settings_.max_age_days) {
        ++from_cache_;
        return kept;
    }
    const auto old = [&](const std::string &why) {
        if (kept) {
            char days[32];
            std::snprintf(days, sizeof days, "%.0f", age_days);
            note = why + "; the answer kept is " + days + " days old";
            ++from_cache_;
        } else {
            note = why;
        }
        return kept;
    };
    if (!settings_.online) {
        return old("the MPC's API is not turned on");
    }
    const auto name = unpack_designation(packed);
    if (!name) {
        return old("'" + packed + "' is not a designation to ask by");
    }
    const double wait = last_request_ + settings_.pause_s - steady_seconds();
    if (last_request_ > 0.0 && wait > 0.0) {
        std::this_thread::sleep_for(std::chrono::duration<double>(wait));
    }
    last_request_ = steady_seconds();
    const Json body = {{"desig", *name}};
    const Http_response answer = http_.send_json("GET",
        (settings_.url.empty() ? k_default_url : settings_.url) + "/get-orb",
        body.dump(), settings_.timeout_s);
    if (answer.status != 200) {
        ++failed_;
        return old(answer.status == 0 ? "the MPC's API did not answer: " +
            answer.error : "the MPC's API answered with status " +
            std::to_string(answer.status));
    }
    Mpc_orbit orbit;
    try {
        orbit = parse_mpc_orbit(answer.body);
    } catch (const std::runtime_error &e) {
        ++failed_;
        return old(e.what());
    }
    if (orbit.packed != packed) {
        ++failed_;
        return old("the MPC answered with the orbit of '" + orbit.packed +
            "'");
    }
    // Kept only once it has read as the orbit asked for.
    std::error_code ec;
    std::filesystem::create_directories(settings_.dir, ec);
    {
        std::ofstream out(path + ".part", std::ios::binary);
        out << answer.body;
    }
    std::filesystem::rename(path + ".part", path, ec);
    ++fetched_;
    return orbit;
}

}  // namespace objectica
