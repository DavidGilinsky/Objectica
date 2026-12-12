// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          screening.hpp
// Purpose:       Stage 1 of predicting known objects: every orbit of the file
//                advanced as a fixed ellipse to a frame's time and tested against
//                the field, widened by a margin for what two-body motion and the
//                approximate Earth leave out. The result says which objects to
//                look for; positions from it are good to arcseconds at best and
//                arcminutes at worst, and are never compared with a measurement.
//                The margin's drift figures are a model's (ephemeris research
//                report, section 9), not measured on real objects; what was
//                measured against JPL Horizons is in the design document,
//                section 4.1.
// Created:       2026-12-11
// Last Modified: 2026-12-12
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <limits>
#include <vector>

#include "orbit_file.hpp"
#include "rotation.hpp"
#include "site_position.hpp"
#include "time_scales.hpp"
#include "two_body.hpp"
#include "utc_time.hpp"

namespace objectica {

// Where the camera is and when.
struct Observer {
    double jd_tt = 0.0;
    Vec3 heliocentric_au{};         // from the Sun's center, ICRF axes
    // How far the position above may be from the truth, au.
    double position_error_au = 0.0;
};

// The observer at a UTC instant from the approximate Earth of
// earth_approx.hpp: at the site when one is given, at the Earth's center
// when it is null, in which case the Earth's radius is added to the stated
// error. Throws std::domain_error before 1972 or outside the approximate
// Earth's span.
Observer approximate_observer(Utc_time utc, const Geodetic *site,
    const Leap_table &leap_seconds);

// Where an object is seen and how bright.
struct Sky_prediction {
    double ra_deg = 0.0;            // astrometric: light-time allowed for,
    double dec_deg = 0.0;           // no aberration, ICRF axes
    double delta_au = 0.0;          // from the observer, when the light left
    double r_au = 0.0;              // from the Sun, when the light left
    double phase_deg = 0.0;         // Sun-object-observer angle
    double light_time_days = 0.0;
    // Predicted V magnitude; NaN when the orbit gives no absolute magnitude.
    double v_mag = std::numeric_limits<double>::quiet_NaN();
};

// The slope parameter taken when an orbit states none, the MPC's default.
constexpr double k_default_slope = 0.15;

// The H, G magnitude: V = H + 5 log10(r delta) - 2.5 log10((1 - G) phi1 +
// G phi2), phi_i = exp(-A_i tan(phase / 2)^B_i), the formula JPL Horizons
// prints for its APmag (ephemeris research report, section 10.1). The 4
// constants of phi are Bowell et al. 1989's as commonly given and are in no
// saved source; the test holds the result to Horizons' printed magnitudes.
// Distances in au, phase in radians. Past 90 degrees of phase the model
// itself can be off by over 1 magnitude.
double hg_magnitude(double h, double g, double r_au, double delta_au,
    double phase_rad);

// The astrometric place of a body on a fixed ellipse, seen by the observer.
// Light-time is iterated 3 times. A NaN h gives a NaN magnitude; a NaN g is
// taken as k_default_slope.
Sky_prediction predict_two_body(const Elements &elements, double h, double g,
    const Observer &observer);

// The angle between 2 directions on the sky, degrees.
double sky_separation_deg(double ra1_deg, double dec1_deg, double ra2_deg,
    double dec2_deg);

// The motion on the sky between 2 places of 1 object `minutes` apart (the
// second earlier when negative, never 0): the rate in arcseconds per
// minute, and the direction of travel as a position angle, degrees east of
// north.
void sky_motion(const Sky_prediction &first, const Sky_prediction &second,
    double minutes, double &rate_arcsec_per_min, double &pa_deg);

// How far two-body motion strays from motion with the planets, arcseconds
// seen from the Earth, after a span of days from the orbit's epoch: the
// largest value among 300 random orbits of a model, interpolated between
// its 3 spans (30, 100 and 500 days) and continued beyond them. A model's
// figure, not a measurement; the near-Earth one under-samples close passes.
double two_body_drift_arcsec(double span_days, bool near_earth);

struct Screen_field {
    double ra_deg = 0.0;
    double dec_deg = 0.0;
    double radius_deg = 0.0;        // a circle holding the whole frame
};

struct Screen_options {
    // Objects predicted fainter than this V are left out; NaN keeps all.
    // An object with no absolute magnitude is always kept.
    double faintest_v = std::numeric_limits<double>::quiet_NaN();
    // The margin is this many times the model's drift, plus the observer's
    // position error seen from the object's distance.
    double drift_factor = 3.0;
    // Near-Earth objects this far beyond the field are kept as well, for
    // stage 2 to settle: a close pass can move one much further than the
    // model says.
    double near_earth_reach_deg = 2.0;
    // No margin is taken wider than this. An orbit whose epoch is years
    // from the frame would otherwise claim the whole sky, since the model
    // grows without bound; such an object is tested with this margin and
    // marked, and two-body motion cannot say more about it.
    double largest_margin_deg = 0.5;
    unsigned threads = 0;           // 0: one per core
};

enum class Screen_status {
    InField,            // predicted inside the circle
    InMargin,           // outside it, by less than the object's margin
    NearEarthReach      // a near-Earth object kept for its reach alone
};

struct Screen_candidate {
    long index = 0;                 // into the catalog's records
    Sky_prediction at;
    double from_center_deg = 0.0;
    double margin_arcsec = 0.0;
    // True when the rule asked for more than Screen_options allows.
    bool margin_capped = false;
    double span_days = 0.0;         // frame time less the orbit's epoch
    // Motion on the sky, from the 2 observers; NaN when only 1 was given.
    double rate_arcsec_per_min = std::numeric_limits<double>::quiet_NaN();
    double motion_pa_deg = std::numeric_limits<double>::quiet_NaN();
    Screen_status status = Screen_status::InField;
};

// Every orbit of the catalog that may be in the field at the observer's
// time, brightest first and those of unknown brightness last. A second
// observer, some minutes later, gives each candidate its motion; null
// leaves it out.
std::vector<Screen_candidate> screen_two_body(const Orbit_catalog &catalog,
    const Observer &observer, const Observer *later,
    const Screen_field &field, const Screen_options &options);

}  // namespace objectica
