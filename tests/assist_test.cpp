// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          assist_test.cpp
// Purpose:       Tests of the ASSIST doorway and of stage 2 against JPL
//                Horizons. Without ASSIST in the build nothing is tested.
//                With it, the refusals are tested always; the rest needs
//                JPL's de440.bsp and sb441-n16.bsp (766 MB), and runs only
//                when OBJ_TEST_JPL names the folder that holds them, so CI
//                stays self-contained. The reference values are rows of
//                saved Horizons tables (tests/precise_reference.hpp), which
//                share no code with Objectica, ASSIST or REBOUND.
// Created:       2026-12-12
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include <signal.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "precise.hpp"
#include "precise_reference.hpp"
#include "screening.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

constexpr double k_deg = 3.14159265358979323846 / 180.0;
constexpr double k_j2000 = 2451545.0;

// Limits, each with what was measured on 2026-12-12 beside it.
constexpr double k_earth_limit_m = 1.0;         // measured 0.030
constexpr double k_carried_limit_m = 10.0;      // measured 1.97 after 194 d
constexpr double k_closure_limit_m = 0.1;       // measured 0.0046
constexpr double k_place_limit_arcsec = 0.001;  // measured 0.000017
constexpr double k_delta_limit_au = 1.0e-9;     // measured 4.3e-11 (6 m)
// Horizons prints the light-time to 1e-8 minute, which is 1.2e-9 au of
// path; measured 6.2e-10.
constexpr double k_light_limit_au = 2.0e-9;
// Horizons' r is to where the Sun was when its light left for the body
// ("light-time aberrated", in the saved table's own notes); Objectica's is
// to the Sun at the instant the light left the body. Measured 4.8e-9 au
// apart, and 1.1e-11 when the Sun is taken Horizons' way
// (evidence/m3/assist/horizons_columns_probe.txt).
constexpr double k_r_limit_au = 1.0e-8;
// Horizons' angle "includes stellar aberration on the down-leg", up to
// 20.5 arcseconds, which is 0.0057 degree; measured 0.0018.
constexpr double k_phase_limit_deg = 0.006;
// Horizons' rates are of the apparent place in the equator of date, not of
// the astrometric place, so they agree only loosely: measured 0.24
// arcsecond per hour on a motion of 89.
constexpr double k_rate_limit = 0.5;

// The length of a vector.
double
length(const Vec3 &v)
{
    return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

// Meters between a state's position and the position in the first 3 numbers of
// a reference row.
double
apart_m(const State &s, const double row[6])
{
    return k_au_m * length({s.position[0] - row[0], s.position[1] - row[1],
        s.position[2] - row[2]});
}

// A reference row of 6 numbers as a state: position, then velocity.
State
state_of(const double row[6])
{
    State s;
    s.position = {row[0], row[1], row[2]};
    s.velocity = {row[3], row[4], row[5]};
    return s;
}

// A SIGINT handler that does nothing, for test_carried to find again after an
// integration.
void
handler_for_test(int)
{
}

// Opening a file that is missing, or one that is not an SPK kernel (written
// into the folder work and removed), throws with a message saying which.
void
test_refusals(const std::string &work)
{
    const std::string junk = work + "/assist_test_not_a_kernel.bsp";
    {
        std::ofstream out(junk, std::ios::binary);
        out << "This is not one of JPL's files, though it is long enough.";
    }
    for (int which = 0; which < 2; ++which) {
        bool threw = false;
        std::string message;
        try {
            open_assist_ephemeris(which == 0 ? "/no/such/file.bsp" : junk,
                junk);
        } catch (const std::runtime_error &e) {
            threw = true;
            message = e.what();
        }
        test::check(threw, which == 0 ? "a missing file is refused" :
            "a file that is not a kernel is refused");
        test::check(message.find(which == 0 ? "cannot be opened" :
            "not an SPK kernel") != std::string::npos,
            "and the message says why");
    }
    std::remove(junk.c_str());
}

// The Earth from JPL's files is within k_earth_limit_m of each saved Horizons
// state, and a time far outside the files is refused both for the Earth and for
// carrying a body.
void
test_earth(const Ephemeris &jpl)
{
    double worst = 0.0;
    for (const auto &row : precise_reference::k_earth) {
        worst = std::max(worst,
            apart_m(jpl.earth(row.jd_tdb - k_j2000), row.state));
    }
    std::printf("Earth against Horizons, 4 dates: %.3f m\n", worst);
    test::check(worst < k_earth_limit_m, "the Earth is where Horizons has it");

    bool threw = false;
    try {
        jpl.earth(1.0e7);
    } catch (const std::out_of_range &) {
        threw = true;
    }
    test::check(threw, "a time outside the files is refused");
    threw = false;
    try {
        jpl.propagate(state_of(precise_reference::k_eros[0].state),
            precise_reference::k_eros[0].jd_tdb - k_j2000, {1.0e7});
    } catch (const std::runtime_error &) {
        threw = true;
    }
    test::check(threw, "and so is carrying a body there");
}

// Eros carried from Horizons' first state to its 3 later ones lands within
// k_carried_limit_m and returns to its start within k_closure_limit_m. The
// SIGINT handler installed before is back afterwards, and 4 threads integrating
// at once get the same bits as 1.
void
test_carried(const Ephemeris &jpl)
{
    const auto &rows = precise_reference::k_eros;
    const double t0 = rows[0].jd_tdb - k_j2000;
    const std::vector<double> times = {rows[1].jd_tdb - k_j2000,
        rows[2].jd_tdb - k_j2000, rows[3].jd_tdb - k_j2000, t0};

    // REBOUND takes the SIGINT handler while it integrates; the one found
    // must be back afterwards.
    struct sigaction mine {};
    mine.sa_handler = handler_for_test;
    struct sigaction saved {};
    sigaction(SIGINT, &mine, &saved);

    const std::vector<State> out =
        jpl.propagate(state_of(rows[0].state), t0, times);

    struct sigaction after {};
    sigaction(SIGINT, nullptr, &after);
    test::check(after.sa_handler == handler_for_test,
        "the program's SIGINT handler is put back");
    sigaction(SIGINT, &saved, nullptr);

    double worst = 0.0;
    for (int i = 0; i < 3; ++i) {
        worst = std::max(worst, apart_m(out[i], rows[i + 1].state));
    }
    const double closure = apart_m(out[3], rows[0].state);
    std::printf("Eros carried 186 to 194 days from Horizons' state: %.2f m "
        "from Horizons'; run back to the start: %.4f m\n", worst, closure);
    test::check(worst < k_carried_limit_m,
        "Eros carried 194 days is where Horizons has it");
    test::check(closure < k_closure_limit_m,
        "and run back it returns to its start");

    // 4 threads at once must each get the answer 1 thread gets.
    std::vector<std::vector<State>> each(4);
    std::vector<std::thread> pool;
    for (int k = 0; k < 4; ++k) {
        pool.emplace_back([&, k] {
            each[k] = jpl.propagate(state_of(rows[0].state), t0, times);
        });
    }
    for (std::thread &t : pool) {
        t.join();
    }
    bool same = true;
    for (int k = 0; k < 4; ++k) {
        for (int i = 0; i < 4; ++i) {
            same = same && each[k][i].position == out[i].position &&
                each[k][i].velocity == out[i].velocity;
        }
    }
    test::check(same, "integrations from several threads agree to the bit");
}

// Eros predicted from the reference site at each saved instant agrees with
// Horizons in place, distances, light-time, phase angle, magnitude and motion
// on the sky (from 2 predictions 1 minute apart), within the limits above. From
// the Earth's center the place must be more than 1 arcsecond off.
void
test_from_site(const Ephemeris &jpl)
{
    const Leap_table leap = Leap_table::built_in();
    Geodetic site;
    site.east_longitude = precise_reference::k_site_east_longitude_deg * k_deg;
    site.latitude = precise_reference::k_site_latitude_deg * k_deg;
    site.height_m = precise_reference::k_site_height_km * 1000.0;
    Orbit_start start;
    start.barycentric = state_of(precise_reference::k_eros[0].state);
    start.t = precise_reference::k_eros[0].jd_tdb - k_j2000;

    double worst_place = 0.0;
    double worst_center = 0.0;
    double worst_delta = 0.0;
    double worst_r = 0.0;
    double worst_light = 0.0;
    double worst_phase = 0.0;
    double worst_mag = 0.0;
    double worst_rate = 0.0;
    for (const auto &row : precise_reference::k_eros_site) {
        const Utc_time utc = *parse_utc(row.utc);
        Earth_orientation eop;
        eop.ut1_minus_utc = row.ut1_minus_utc;
        const Precise_observer obs =
            precise_observer(jpl, utc, &site, leap, eop);
        const Sky_prediction p = predict_precise(jpl, start, obs,
            precise_reference::k_eros_h, precise_reference::k_eros_g);
        worst_place = std::max(worst_place, 3600.0 * sky_separation_deg(
            p.ra_deg, p.dec_deg, row.ra_deg, row.dec_deg));
        worst_delta = std::max(worst_delta,
            std::fabs(p.delta_au - row.delta_au));
        worst_r = std::max(worst_r, std::fabs(p.r_au - row.r_au));
        worst_light = std::max(worst_light, k_light_au_per_day *
            std::fabs(p.light_time_days - row.light_minutes / 1440.0));
        worst_phase = std::max(worst_phase,
            std::fabs(p.phase_deg - row.sto_deg));
        worst_mag = std::max(worst_mag, std::fabs(p.v_mag - row.v_mag));

        // From the Earth's center the place must differ: the site matters.
        const Precise_observer center =
            precise_observer(jpl, utc, nullptr, leap, eop);
        const Sky_prediction c = predict_precise(jpl, start, center,
            precise_reference::k_eros_h, precise_reference::k_eros_g);
        worst_center = std::max(worst_center, 3600.0 * sky_separation_deg(
            c.ra_deg, c.dec_deg, row.ra_deg, row.dec_deg));

        // Motion on the sky from 2 places a minute apart.
        Utc_time before = utc;
        before.ns -= 30LL * 1000000000LL;
        Utc_time later = utc;
        later.ns += 30LL * 1000000000LL;
        const Sky_prediction a = predict_precise(jpl, start,
            precise_observer(jpl, before, &site, leap, eop),
            precise_reference::k_eros_h, precise_reference::k_eros_g);
        const Sky_prediction b = predict_precise(jpl, start,
            precise_observer(jpl, later, &site, leap, eop),
            precise_reference::k_eros_h, precise_reference::k_eros_g);
        const double dra = (b.ra_deg - a.ra_deg) * 3600.0 * 60.0 *
            std::cos(p.dec_deg * k_deg);
        const double ddec = (b.dec_deg - a.dec_deg) * 3600.0 * 60.0;
        worst_rate = std::max(worst_rate, std::fabs(dra - row.dra_cosd));
        worst_rate = std::max(worst_rate, std::fabs(ddec - row.ddec));
    }
    std::printf("Eros from the survey site against Horizons, 5 instants: "
        "place %.6f arcsec (from the Earth's center %.2f), distance %.2e "
        "au, from the Sun %.2e au, light-time %.2e au of path, phase %.5f "
        "deg, magnitude %.4f, motion %.5f arcsec/hour\n",
        worst_place, worst_center, worst_delta, worst_r, worst_light,
        worst_phase, worst_mag, worst_rate);
    test::check(worst_place < k_place_limit_arcsec,
        "Eros from the site is where Horizons has it");
    test::check(worst_center > 1.0,
        "and from the Earth's center it is not");
    test::check(worst_delta < k_delta_limit_au,
        "the distance from the observer agrees");
    test::check(worst_r < k_r_limit_au, "the distance from the Sun agrees");
    test::check(worst_light < k_light_limit_au, "the light-time agrees");
    test::check(worst_phase < k_phase_limit_deg, "the phase angle agrees");
    // Horizons prints the magnitude to 0.001; measured 0.0005.
    test::check(worst_mag < 0.001, "the magnitude agrees");
    test::check(worst_rate < k_rate_limit, "the motion on the sky agrees");
}

}  // namespace

// Runs the refusals with argv[1] as the folder for a scratch file (the current
// one by default), and the tests against JPL's de440.bsp and sb441-n16.bsp when
// OBJ_TEST_JPL names their folder. Skips everything in a build without ASSIST.
int
main(int argc, char **argv)
{
    if (!assist_built_in()) {
        std::printf("skipped: this build has no ASSIST\n");
        return test::test_result();
    }
    test_refusals(argc > 1 ? argv[1] : ".");
    const char *dir = std::getenv("OBJ_TEST_JPL");
    if (dir == nullptr || *dir == '\0') {
        std::printf("the tests against JPL's files are skipped: "
            "OBJ_TEST_JPL does not name their folder\n");
        return test::test_result();
    }
    const std::string folder = dir;
    const std::unique_ptr<Ephemeris> jpl = open_assist_ephemeris(
        folder + "/de440.bsp", folder + "/sb441-n16.bsp");
    std::printf("%s\n", jpl->description().c_str());
    test_earth(*jpl);
    test_carried(*jpl);
    test_from_site(*jpl);
    return test::test_result();
}
