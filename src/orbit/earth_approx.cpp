// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          earth_approx.cpp
// Purpose:       JPL's approximate elements of the Earth-Moon barycenter and
//                their rates, evaluated as an ellipse. See earth_approx.hpp.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "earth_approx.hpp"

#include <stdexcept>

#include "two_body.hpp"

namespace objectica {

namespace {

constexpr double k_degree = 3.14159265358979323846 / 180.0;

// Table 1 of the saved page, row "EM Bary": the value at J2000 and its
// change per Julian century. Units as the table gives them: au, none,
// degrees. evidence/m3/screening/scripts/check_sources.py holds each
// number to the saved page.
constexpr double k_a0 = 1.00000261;
constexpr double k_a_rate = 0.00000562;
constexpr double k_e0 = 0.01671123;
constexpr double k_e_rate = -0.00004392;
constexpr double k_i0 = -0.00001531;
constexpr double k_i_rate = -0.01294668;
constexpr double k_l0 = 100.46457166;           // mean longitude
constexpr double k_l_rate = 35999.37244981;
constexpr double k_peri0 = 102.93768193;        // longitude of perihelion
constexpr double k_peri_rate = 0.32327364;
constexpr double k_node0 = 0.0;
constexpr double k_node_rate = 0.0;

constexpr double k_jd_1800 = 2378496.5;
constexpr double k_jd_2060 = 2473459.5;

}  // namespace

// The elements above advanced to the date and evaluated as an ellipse: au from
// the Sun on ICRF axes. Throws std::domain_error outside 1800 to 2060.
Vec3
approximate_earth(double jd_tt)
{
    if (!(jd_tt >= k_jd_1800) || !(jd_tt <= k_jd_2060)) {
        throw std::domain_error("approximate_earth: the date is outside "
            "1800 to 2060, where these elements hold");
    }
    const double t = (jd_tt - 2451545.0) / 36525.0;
    const double peri = k_peri0 + k_peri_rate * t;
    const double node = k_node0 + k_node_rate * t;
    Elements el;
    // The elements are restated at the date itself, so no time passes
    // between epoch and date and the mean motion is not needed.
    el.epoch_jd_tt = jd_tt;
    el.semimajor_axis_au = k_a0 + k_a_rate * t;
    el.eccentricity = k_e0 + k_e_rate * t;
    el.inclination = (k_i0 + k_i_rate * t) * k_degree;
    el.ascending_node = node * k_degree;
    el.arg_perihelion = (peri - node) * k_degree;
    el.mean_anomaly = (k_l0 + k_l_rate * t - peri) * k_degree;
    el.mean_motion = 0.0;
    return heliocentric_position(el, jd_tt);
}

}  // namespace objectica
