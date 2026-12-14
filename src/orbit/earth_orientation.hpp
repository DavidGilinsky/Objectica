// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          earth_orientation.hpp
// Purpose:       The orientation of the Earth in space: frame bias,
//                precession (IAU 2006), nutation (the largest terms of
//                IAU 2000A), the Earth rotation angle and sidereal time,
//                and from them the rotation that takes a vector fixed to
//                the Earth (ITRS) to the axes of the star catalog (GCRS,
//                which ICRS positions share). The equinox-based method of
//                USNO Circular 179 (Kaplan 2005), whose equation numbers
//                are cited at each function. Angles are in radians unless
//                a name says otherwise.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include "rotation.hpp"
#include "time_scales.hpp"

namespace objectica {

// ---- Model, validity and accuracy ----
//
// What the functions below add up to, and how far to trust it. "Tested
// span" means 1990 to 2060, over which each quantity was compared with
// ERFA, the open copy of the IAU's reference library; the comparisons and
// the largest differences found are in tests/earth_orientation_test.cpp
// and tests/site_position_test.cpp.
//
//   Frame bias      Circular 179, section 3.5: 3 fixed angles.
//   Precession      Circular 179, equations 5.7 and 5.10 (the P03 solution
//                   of Capitaine et al. 2003, IAU 2006), complete.
//   Nutation        The 36 lunisolar terms of 1 milliarcsecond or more of
//                   the IERS Conventions (2010) tables 5.3a and 5.3b, and
//                   the 1 term that grows by more than that per century.
//                   The 1320 terms left out come to at most 0.010" in
//                   longitude and 0.004" in obliquity over the tested span.
//   Rotation        Circular 179, equations 2.11 to 2.14.
//   Polar motion    Circular 179, equation 6.13, with s' taken as 0 (it is
//                   under 0.0001" until 2100).
//
// With UT1 - UTC and the pole's position given, a point on the Earth's
// surface is placed in space within 0.11 m of where ERFA's full models
// put it (the largest difference in 7586 instants of the tested span).
// Left at 0 they cost up to 419 m (UT1 - UTC of 0.9 s, at the equator) and
// about 11 m (pole 0.35" away). For scale, 0.01" in the direction of an
// object 0.05 au away is 363 m.

constexpr double k_pi = 3.14159265358979323846;
constexpr double k_two_pi = 2.0 * k_pi;
// Radians in 1 arcsecond.
constexpr double k_arcsec = k_pi / 648000.0;

// Mean obliquity of the ecliptic at J2000.0, in arcseconds (IAU 2006).
// Circular 179, equation 5.12.
constexpr double k_obliquity_j2000_arcsec = 84381.406;

// Frame bias: the offsets of the ICRS pole and origin from the mean pole
// and equinox of J2000.0, in arcseconds. Circular 179, section 3.5, from
// the IERS Conventions (2003).
constexpr double k_bias_d_alpha0_arcsec = -0.0146;
constexpr double k_bias_xi0_arcsec = -0.0166170;
constexpr double k_bias_eta0_arcsec = -0.0068192;

// Nutation in longitude and in obliquity.
struct Nutation {
    double dpsi = 0.0;
    double deps = 0.0;
};

// The position of the Earth's rotation pole on its surface, from IERS
// Bulletin A: x toward Greenwich, y toward 90 degrees west.
struct Polar_motion {
    double x = 0.0;
    double y = 0.0;
};

// In all of these `t` is Julian centuries of TT from J2000.0, as
// centuries_since_j2000 gives. (The source asks for TDB and notes TT does
// as well: the difference changes precession by a few 1e-9 arcsecond.)

// Mean obliquity of the ecliptic of date. Equation 5.12.
double mean_obliquity(double t);

// GCRS to the mean equator and equinox of J2000.0. Section 3.5: the
// rotations R1(-eta0) R2(xi0) R3(d_alpha0) that equation 3.4 approximates.
Mat3 frame_bias_matrix();

// Mean equator and equinox of J2000.0 to those of date. Equations 5.7
// and 5.10.
Mat3 precession_matrix(double t);

// The 5 lunisolar arguments l, l', F, D and Omega. Equation 5.19.
std::array<double, 5> lunisolar_arguments(double t);

// Nutation in longitude and in obliquity at t, in radians: the sum of the
// terms listed under "Nutation" above.
Nutation nutation(double t);

// Mean equator and equinox of date to the true ones. Equation 5.21.
Mat3 nutation_matrix(double t, const Nutation &n);

// The Earth rotation angle, in [0, 2 pi). Equation 2.11.
double earth_rotation_angle(Julian_date ut1);

// Greenwich mean sidereal time, in [0, 2 pi). Equation 2.12.
double greenwich_mean_sidereal_time(Julian_date ut1, double t);

// The equation of the equinoxes: apparent minus mean sidereal time.
// Equation 2.14, all 9 of its complementary terms.
double equation_of_equinoxes(double t, const Nutation &n);

// Greenwich apparent sidereal time, in [0, 2 pi). Equation 2.13.
double greenwich_apparent_sidereal_time(Julian_date ut1, double t);

// The rotation taking ITRS vectors to GCRS at one instant, given in TT
// and in UT1. Equation 6.16, the equinox-based form:
// B^T P^T N^T R3(-GAST) W.
Mat3 terrestrial_to_celestial(Julian_date tt, Julian_date ut1,
    const Polar_motion &pole);

}  // namespace objectica
