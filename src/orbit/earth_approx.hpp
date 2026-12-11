// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          earth_approx.hpp
// Purpose:       The Earth's place about the Sun to screening accuracy, with no
//                data file: JPL's approximate elements of the Earth-Moon
//                barycenter (E. M. Standish, table 1 of "Approximate Positions of
//                the Planets", saved as evidence/m3/screening/jpl_approx_pos.html),
//                which JPL states valid for 1800 to 2050. The barycenter stands
//                in for the Earth, up to 4671 km from it. Measured against JPL
//                Horizons' Earth at 3653 dates from 1990 to 2060
//                (evidence/m3/screening/earth_approx_error.txt): never more than
//                0.000135 au (20222 km) away, median 0.000047 au. Seen from an
//                object 1 au off that is 28 arcseconds, so this serves to find
//                which objects to look for and never to judge a measurement.
// Created:       2026-12-11
// Last Modified: 2026-12-11
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include "rotation.hpp"

namespace objectica {

// The largest distance measured between approximate_earth() and Horizons'
// Earth over 1990 to 2060, rounded up, in au. What a prediction made from
// it may be off by is this over the object's distance.
constexpr double k_approx_earth_error_au = 1.5e-4;

// The Earth's center from the Sun's, au on ICRF axes, at a Julian date in
// TT (the source asks for TDB; the 2 never differ by more than 0.002 s, in
// which the Earth moves 60 m). Throws std::domain_error outside 1800 to
// 2060, where it has not been measured.
Vec3 approximate_earth(double jd_tt);

}  // namespace objectica
