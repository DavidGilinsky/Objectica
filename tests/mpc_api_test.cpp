// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/mpc_api_test.cpp
// Purpose:       Tests of orbits from the Minor Planet Center's API: reading
//                an answer, what is asked and when, and what is kept.
// Created:       2026-12-12
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// The network is never touched: a stand-in doorway records each request
// and answers with text written here. The answer has the layout of the
// MPC's (saved under evidence/m3/mpcapi/) with an invented orbit.
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "mpc_api.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

constexpr double k_deg = 3.14159265358979323846 / 180.0;

// An answer for 1 object. `kep` is a, e, i, node, argperi, mean anomaly.
std::string
answer(const std::string &packed_permid, const std::string &kep,
    const std::string &refsys = "Ecliptic",
    const std::string &timesystem = "TDT", bool non_gravs = false)
{
    return std::string("[{\"mpc_orb\": [{") +
        "\"CAR\": {\"coefficient_names\": [\"x\",\"y\",\"z\",\"vx\",\"vy\","
        "\"vz\"], \"coefficient_uncertainties\": [3e-8, 4e-8, 12e-8, 1e-10, "
        "1e-10, 1e-10], \"coefficient_values\": [1,0,0,0,0.017,0]}, "
        "\"KEP\": {\"coefficient_names\": [\"a\",\"e\",\"i\",\"node\","
        "\"argperi\",\"mean_anomaly\"], \"coefficient_values\": " + kep +
        "}, \"designation_data\": {\"packed_permid\": \"" + packed_permid +
        "\", \"packed_primary_provisional_designation\": \"K14Aa0A\"}, "
        "\"epoch_data\": {\"epoch\": 61200.0, \"timeform\": \"MJD\", "
        "\"timesystem\": \"" + timesystem + "\"}, \"magnitude_data\": "
        "{\"G\": 0.15, \"H\": 17.25}, \"non_grav_booleans\": "
        "{\"non_gravs\": " + (non_gravs ? "true" : "false") + "}, "
        "\"orbit_fit_statistics\": {\"U_param\": 2}, \"software_data\": "
        "{\"fitting_datetime\": \"2026-10-08T16:24:31+00:00\"}, "
        "\"system_data\": {\"refsys\": \"" + refsys + "\", \"refframe\": "
        "\"ICRF\"}}]}, 200]";
}

const char *k_kep = "[2.5, 0.125, 10.0, 80.0, 250.0, 33.0]";

class Stand_in : public Http {
public:
    struct Request {
        std::string method;
        std::string url;
        std::string body;
    };
    std::vector<Request> requests;
    Http_response next;

    // Not used by the orbits client: answers with an empty response.
    Http_response
    post_form(const std::string &, const Form_fields &, double) override
    {
        return Http_response();
    }

    // Records the method, address and body of the request and answers with
    // `next`.
    Http_response
    send_json(const std::string &method, const std::string &url,
        const std::string &body, double) override
    {
        requests.push_back({method, url, body});
        return next;
    }
};

// The message of the std::runtime_error that f throws, or an empty string
// when it throws none.
template <typename F>
std::string
refusal(F &&f)
{
    try {
        f();
    } catch (const std::runtime_error &e) {
        return e.what();
    }
    return std::string();
}

// An answer for 1 object must give its packed designation, epoch as a Julian
// date, elements with angles in radians, mean motion from the semimajor
// axis, H, G, U, the position uncertainty and the fitting time. Answers with
// no orbit, another reference system or time scale, non-gravitational
// terms, an orbit that is no ellipse, or text that is no answer are refused.
void
test_parse()
{
    const Mpc_orbit o = parse_mpc_orbit(answer("01036", k_kep));
    test::check_eq(o.packed, std::string("01036"), "the packed number");
    test::check(o.elements.epoch_jd_tt == 2461200.5,
        "the epoch as a Julian date");
    test::check(o.elements.semimajor_axis_au == 2.5 &&
        o.elements.eccentricity == 0.125, "a and e as given");
    test::check(std::fabs(o.elements.inclination - 10.0 * k_deg) < 1e-15 &&
        std::fabs(o.elements.ascending_node - 80.0 * k_deg) < 1e-15 &&
        std::fabs(o.elements.arg_perihelion - 250.0 * k_deg) < 1e-15 &&
        std::fabs(o.elements.mean_anomaly - 33.0 * k_deg) < 1e-15,
        "the angles in radians");
    // Kepler's third law with the Gaussian constant: 0.01720209895 /
    // 2.5^1.5 radians a day, worked with 30-digit arithmetic.
    test::check(std::fabs(o.elements.mean_motion - 0.00435182505740727) <
        1e-15,
        "the mean motion from the semimajor axis");
    test::check(o.h == 17.25 && o.g == 0.15 && o.u == 2,
        "H, G and the uncertainty parameter");
    test::check(std::fabs(o.sigma_position_au - 13e-8) < 1e-20,
        "the position uncertainty, root sum of squares");
    test::check_eq(o.fitted, std::string("2026-10-08T16:24:31+00:00"),
        "when it was fitted");
    // An unnumbered object goes by its provisional designation.
    test::check_eq(parse_mpc_orbit(answer("", k_kep)).packed,
        std::string("K14Aa0A"), "an unnumbered object's designation");

    const struct {
        const char *what;
        std::string text;
        const char *words;
    } bad[] = {
        {"no orbit found", "[{\"mpc_orb\": [], \"rwo\": []}, 200]",
            "no orbit under that designation"},
        {"an equatorial orbit", answer("01036", k_kep, "Equatorial"),
            "not Ecliptic"},
        {"an epoch in UTC", answer("01036", k_kep, "Ecliptic", "UTC"),
            "not a modified Julian date in TT"},
        {"non-gravitational terms", answer("01036", k_kep, "Ecliptic",
            "TDT", true), "non-gravitational"},
        {"a hyperbola", answer("01036",
            "[2.5, 1.125, 10.0, 80.0, 250.0, 33.0]"), "not an ellipse"},
        {"5 elements", answer("01036", "[2.5, 0.125, 10.0, 80.0, 250.0]"),
            "does not hold 6"},
        {"a page that is no answer", "<html>Sorry</html>",
            "cannot be read"},
        {"another JSON", "{\"error\": \"busy\"}", "not an answer"},
    };
    for (const auto &b : bad) {
        const std::string why =
            refusal([&] { parse_mpc_orbit(b.text); });
        test::check(why.find(b.words) != std::string::npos,
            std::string(b.what) + " is refused (" + why + ")");
    }
    test::check(parse_mpc_orbit(answer("01036", k_kep, "Ecliptic",
        "TT")).packed == "01036", "TT is TDT by its newer name");
}

// The client with a stand-in doorway, keeping answers under `root`: nothing
// is asked unless turned on, an orbit is asked for by GET with the unpacked
// designation and then served from what was kept, another object's orbit
// and failures are refused with a note, an old answer is renewed or used
// with its age, a set address replaces the MPC's, and requests are kept
// apart by the pause.
void
test_client(const std::string &root)
{
    const std::string dir = root + "/mpc_api_test_orbits";
    std::filesystem::remove_all(dir);
    Stand_in net;
    Mpc_orbit_settings settings;
    settings.dir = dir;
    settings.pause_s = 0.0;
    std::string note;

    // Not turned on: nothing is asked, and nothing comes back.
    {
        Mpc_orbits orbits(net, settings);
        test::check(!orbits.get("01036", note).has_value() &&
            net.requests.empty() &&
            note.find("not turned on") != std::string::npos,
            "off by default: no request leaves");
    }
    settings.online = true;
    net.next.status = 200;
    net.next.body = answer("01036", k_kep);
    {
        Mpc_orbits orbits(net, settings);
        const auto got = orbits.get("01036", note);
        test::check(got.has_value() && got->elements.semimajor_axis_au ==
            2.5 && note.empty() && orbits.fetched() == 1,
            "turned on, the orbit is fetched");
        test::check(net.requests.size() == 1 &&
            net.requests[0].method == "GET" && net.requests[0].url ==
            "https://data.minorplanetcenter.net/api/get-orb" &&
            net.requests[0].body == "{\"desig\":\"1036\"}",
            "asked by GET with the unpacked designation as JSON");
        // Again: from what was kept, with no request.
        const auto again = orbits.get("01036", note);
        test::check(again.has_value() && net.requests.size() == 1 &&
            orbits.from_cache() == 1 && note.empty(),
            "the answer kept serves the next call");
    }
    // An unnumbered object is asked for by its unpacked designation.
    {
        Mpc_orbits orbits(net, settings);
        net.next.body = answer("", k_kep);
        test::check(orbits.get("K14Aa0A", note).has_value() &&
            net.requests.back().body == "{\"desig\":\"2014 AA360\"}",
            "a provisional designation is asked for unpacked");
    }
    // The MPC answering with another object's orbit is not believed, and
    // nothing of it is kept.
    {
        Mpc_orbits orbits(net, settings);
        net.next.body = answer("00433", k_kep);
        test::check(!orbits.get("02000", note).has_value() &&
            note.find("orbit of '00433'") != std::string::npos &&
            orbits.failed() == 1 &&
            !std::filesystem::exists(dir + "/02000.json"),
            "another object's orbit is refused and not kept");
        net.next.body = "[{\"mpc_orb\": []}, 200]";
        test::check(!orbits.get("02000", note).has_value() &&
            note.find("no orbit under that designation") !=
            std::string::npos, "an object the MPC does not know");
        net.next.status = 503;
        test::check(!orbits.get("02000", note).has_value() &&
            note.find("status 503") != std::string::npos,
            "a server error is said");
        net.next.status = 0;
        net.next.error = "no route";
        test::check(!orbits.get("02000", note).has_value() &&
            note.find("did not answer: no route") != std::string::npos,
            "no answer at all is said");
    }
    // A file kept under 1 object's name that holds another's orbit (put
    // there by hand, say) is not that object's orbit.
    {
        std::ofstream wrong(dir + "/06000.json");
        wrong << answer("00433", k_kep);
        wrong.close();
        Mpc_orbit_settings off = settings;
        off.online = false;
        Mpc_orbits orbits(net, off);
        test::check(!orbits.get("06000", note).has_value(),
            "a kept file holding another object's orbit is not used");
    }
    // An old answer: fetched again when that works, used with a note when
    // it does not, and used when the API is off.
    {
        const auto month_ago =
            std::filesystem::file_time_type::clock::now() -
            std::chrono::hours(24 * 40);
        std::filesystem::last_write_time(dir + "/01036.json", month_ago);
        const std::size_t before = net.requests.size();
        Mpc_orbits failing(net, settings);
        net.next.status = 0;
        const auto old = failing.get("01036", note);
        test::check(old.has_value() && net.requests.size() == before + 1 &&
            note.find("40 days old") != std::string::npos,
            "an old answer serves, with its age, when the API fails");
        Mpc_orbit_settings off = settings;
        off.online = false;
        Mpc_orbits offline(net, off);
        test::check(offline.get("01036", note).has_value() &&
            net.requests.size() == before + 1 &&
            note.find("40 days old") != std::string::npos,
            "and when the API is off");
        net.next.status = 200;
        net.next.body = answer("01036",
            "[2.75, 0.125, 10.0, 80.0, 250.0, 33.0]");
        Mpc_orbits fresh(net, settings);
        const auto renewed = fresh.get("01036", note);
        test::check(renewed.has_value() &&
            renewed->elements.semimajor_axis_au == 2.75 && note.empty() &&
            net.requests.size() == before + 2,
            "and is replaced when the API answers");
        Mpc_orbits after(net, settings);
        test::check(after.get("01036", note)->elements.semimajor_axis_au ==
            2.75 && net.requests.size() == before + 2,
            "the new answer is the one kept");
    }
    // A set address is used in place of the MPC's.
    {
        Mpc_orbit_settings elsewhere = settings;
        elsewhere.url = "http://127.0.0.1:1/api";
        Mpc_orbits orbits(net, elsewhere);
        net.next.body = answer("03000", k_kep);
        orbits.get("03000", note);
        test::check_eq(net.requests.back().url,
            std::string("http://127.0.0.1:1/api/get-orb"),
            "another address when one is set");
    }
    // 2 requests are kept apart by the pause.
    {
        Mpc_orbit_settings slow = settings;
        slow.pause_s = 0.3;
        Mpc_orbits orbits(net, slow);
        net.next.body = answer("04000", k_kep);
        const auto start = std::chrono::steady_clock::now();
        orbits.get("04000", note);
        net.next.body = answer("05000", k_kep);
        orbits.get("05000", note);
        const double took = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - start).count();
        test::check(took >= 0.29, "requests are kept apart");
    }
    std::filesystem::remove_all(dir);
}

}  // namespace

// Runs the parsing and client tests; the first argument, if given, is the
// folder for kept answers (default the current folder).
int
main(int argc, char **argv)
{
    test_parse();
    test_client(argc > 1 ? argv[1] : ".");
    return test::test_result();
}
