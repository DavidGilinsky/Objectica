// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          precise.hpp
// Purpose:       Stage 2 of predicting known objects: where an orbit puts a
//                body on the sky as seen from a site, with the planets'
//                pull allowed for. The motion comes from an Ephemeris, which
//                in the program is ASSIST and REBOUND over JPL's files
//                (assist_shim.h) and in tests may be a stand-in.
//
//                What is computed is the astrometric place: the direction,
//                on ICRF axes, from the observer at the time of observation
//                to the body at the earlier time its light left. That is
//                what the MPC's residuals and the first quantity of a JPL
//                Horizons observer table use. Left out, with what each costs
//                (ephemeris report, section 6.2): the bending of light by
//                the Sun, 0.004 arcsecond at 90 degrees from it, and stellar
//                aberration, which shifts the object and its reference
//                stars alike.
//
//                Measured (tests/precise_test.cpp and assist_test.cpp, with
//                JPL's de440.bsp and sb441-n16.bsp): see the "As built"
//                record for step 5 in docs/design-known-objects.md, and the
//                limits stated at each function below.
// Created:       2026-12-12
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <memory>
#include <string>
#include <vector>

#include "rotation.hpp"
#include "screening.hpp"
#include "site_position.hpp"
#include "time_scales.hpp"
#include "two_body.hpp"
#include "utc_time.hpp"

namespace objectica {

// Days of TDB from J2000.0 (JD 2451545.0 TDB), the clock every function
// here uses. As 1 double it resolves 0.16 microsecond at 10000 days.
double tdb_days_from_tt(Julian_date tt);

// Where the Sun and the Earth are, and how a small body moves among them.
// States are from the solar system barycenter, au and au per day, ICRF
// axes; times are days of TDB from J2000.0.
class Ephemeris {
public:
    virtual ~Ephemeris() = default;
    // Throw std::out_of_range for a time the source does not cover.
    virtual State sun(double t) const = 0;
    // The Earth's state at t.
    virtual State earth(double t) const = 0;
    // The Moon's state at t.
    virtual State moon(double t) const = 0;
    // A massless body carried from its state at t0 to each time, in the
    // order given, forward or back. Throws std::runtime_error when the
    // motion cannot be followed.
    virtual std::vector<State> propagate(const State &start, double t0,
        const std::vector<double> &times) const = 0;
    // What stands behind the answers, for a report to quote.
    virtual std::string description() const = 0;
};

// True when ASSIST and REBOUND were compiled in (OBJ_WITH_ASSIST).
bool assist_built_in();

// "REBOUND 4.6.0, ASSIST 1.2.0": the versions compiled in; empty without.
std::string assist_versions();

// JPL's planetary file and its file of 16 massive asteroids, read through
// ASSIST. Throws std::runtime_error when the program was built without
// ASSIST, or when either file is missing or not an SPK kernel.
std::unique_ptr<Ephemeris> open_assist_ephemeris(const std::string &planets,
    const std::string &asteroids);

// A body's state at one instant, the starting point of its motion.
struct Orbit_start {
    State barycentric;
    double t = 0.0;                 // days of TDB from J2000.0
};

// The starting point an orbit's elements give: the state on the ellipse at
// the elements' epoch (heliocentric_state), moved from the Sun's center to
// the barycenter with the ephemeris's Sun at that instant. The elements
// are osculating: they describe the true motion at the epoch only, which
// is why the motion is taken up from there by the ephemeris and not by the
// ellipse. An orbit file's rounding limits what follows: a mean anomaly
// given to 0.00001 degree is uncertain by half that, 0.02 arcsecond along
// the orbit seen from 1 au.
Orbit_start orbit_start(const Ephemeris &ephemeris, const Elements &elements);

// The observer for stage 2.
struct Precise_observer {
    double t = 0.0;                 // days of TDB from J2000.0
    Vec3 barycentric_au{};
    // False when the instant is later than the leap second table vouches
    // for.
    bool leap_seconds_confirmed = false;
};

// The observer at a UTC instant: the ephemeris's Earth, plus the site's
// place relative to the Earth's center (site_position.hpp) when a site is
// given; at the Earth's center when it is null. The orientation carries
// UT1 - UTC and the pole; left at zero they cost up to 419 m and 11 m,
// which is 0.012 arcsecond for a body 0.05 au away. Throws
// std::domain_error before 1972 and std::out_of_range outside the
// ephemeris.
Precise_observer precise_observer(const Ephemeris &ephemeris, Utc_time utc,
    const Geodetic *site, const Leap_table &leap_seconds,
    const Earth_orientation &orientation);

// The astrometric place of the body, its distances, phase angle and H, G
// magnitude (NaN h gives no magnitude; NaN g takes k_default_slope). The
// light-time is found in 3 passes, the last changing the body's place by
// under 1e-12 au. When arrived is not null it receives the body's state at
// the instant its light left, a starting point close in time for the next
// observation of the same object.
Sky_prediction predict_precise(const Ephemeris &ephemeris,
    const Orbit_start &start, const Precise_observer &observer, double h,
    double g, Orbit_start *arrived = nullptr);

}  // namespace objectica
