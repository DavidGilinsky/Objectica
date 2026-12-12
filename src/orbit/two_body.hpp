// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          two_body.hpp
// Purpose:       Motion on a fixed ellipse about the Sun: Kepler's equation and
//                the heliocentric position of a body from its elements, in the
//                star catalog's axes. Formulas are those of JPL's page
//                "Approximate Positions of the Planets" (saved as
//                evidence/m3/screening/jpl_approx_pos.html), with the obliquity
//                JPL Horizons states for its ecliptic. The planets' pull is left
//                out, so the result drifts from the truth with time; how far is
//                in screening.hpp. Measured against positions computed in
//                50-digit arithmetic (tests/two_body_reference.hpp, 40
//                ellipses, eccentricity up to 0.99): within 2.8e-15 of the
//                semimajor axis when dates are counted from the epoch, and
//                within 6.8e-13 with full Julian dates, whose own rounding
//                (4.7e-10 day, 40 microseconds) then sets the limit. The
//                velocity is the time derivative of the same formulas,
//                derived here and held to a central difference of the
//                position within 5.8e-11 of the orbital speed.
// Created:       2026-12-11
// Last Modified: 2026-12-12
// Version:       0.2.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include "orbit_file.hpp"
#include "rotation.hpp"

namespace objectica {

// The IAU 1976 obliquity of the ecliptic at J2000, arcseconds (not the IAU
// 2006 value earth_orientation.hpp uses for the Earth's axis). Horizons
// defines its J2000 ecliptic by it ("IAU76 obliquity of 84381.448
// arcseconds wrt ICRF X-Y plane", in each saved Horizons elements file),
// and the MPC's elements are taken to be on the same plane.
constexpr double k_obliquity_iau76_arcsec = 84381.448;

// The astronomical unit in meters (IAU 2012 Resolution B2, an exact
// definition).
constexpr double k_au_m = 149597870700.0;

// The speed of light in au per day: 299792458 m/s over k_au_m, times
// 86400 s.
constexpr double k_light_au_per_day = 299792458.0 * 86400.0 / k_au_m;

// The Gaussian gravitational constant, radians per day for a massless body
// 1 au from the Sun: its square is the Sun's gravitational parameter in
// au^3 per day^2. The MPC's page on the uncertainty parameter U quotes it
// as ko, and the orbit file's mean motion is k / a^1.5 rounded to 8
// decimals of a degree (MPC report, section 2.3, checked on 3 records).
constexpr double k_gauss = 0.01720209895;

// The elements of an ellipse. Angles in radians on the ecliptic and equinox
// of J2000, mean motion in radians per day, the epoch a Julian date in TT.
struct Elements {
    double epoch_jd_tt = 0.0;
    double mean_anomaly = 0.0;      // at the epoch
    double arg_perihelion = 0.0;
    double ascending_node = 0.0;
    double inclination = 0.0;
    double eccentricity = 0.0;      // 0 up to but not 1
    double mean_motion = 0.0;
    double semimajor_axis_au = 0.0;
};

// The elements an orbit file record holds.
Elements elements_of(const Orbit_record &record);

// The eccentric anomaly E solving E - e sin E = M, radians, within pi of M.
// Throws std::domain_error unless 0 <= e < 1 and both are finite.
double eccentric_anomaly(double mean_anomaly, double eccentricity);

// A vector on the ecliptic and equinox of J2000 turned to the equator
// (ICRF axes), by the obliquity above.
Vec3 ecliptic_to_equatorial(const Vec3 &ecliptic);

// Where the body is at a Julian date (TT), from the Sun's center, in au on
// ICRF axes. Throws std::domain_error for elements that are not an ellipse.
Vec3 heliocentric_position(const Elements &elements, double jd_tt);

// Position (au) and velocity (au per day) of a body, on ICRF axes. From
// whose center is for whoever fills it to say.
struct State {
    Vec3 position{};
    Vec3 velocity{};
};

// Position and velocity on the ellipse at a Julian date (TT), from the
// Sun's center. The place is heliocentric_position's. The speed along the
// ellipse is taken from the semimajor axis and k_gauss, not from the
// elements' mean motion: an orbit file rounds the mean motion to 8
// decimals of a degree, and a state handed to an integrator must have the
// energy its semimajor axis implies. Throws std::domain_error for elements
// that are not an ellipse.
State heliocentric_state(const Elements &elements, double jd_tt);

}  // namespace objectica
