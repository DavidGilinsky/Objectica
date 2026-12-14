// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          two_body.cpp
// Purpose:       Kepler's equation by Newton's method kept inside a bracket, and
//                the position on the ellipse turned to ICRF axes. See
//                two_body.hpp for sources and measured accuracy.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.2.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "two_body.hpp"

#include <cmath>
#include <stdexcept>
#include <string>

namespace objectica {

namespace {

constexpr double k_pi = 3.14159265358979323846;
constexpr double k_arcsec = k_pi / (180.0 * 3600.0);

}  // namespace

// The record's epoch and elements, copied unchanged.
Elements
elements_of(const Orbit_record &record)
{
    Elements e;
    e.epoch_jd_tt = record.epoch_jd_tt;
    e.mean_anomaly = record.mean_anomaly;
    e.arg_perihelion = record.arg_perihelion;
    e.ascending_node = record.ascending_node;
    e.inclination = record.inclination;
    e.eccentricity = record.eccentricity;
    e.mean_motion = record.mean_motion;
    e.semimajor_axis_au = record.semimajor_axis_au;
    return e;
}

// Solves Kepler's equation by Newton's method kept inside a bracket, in at
// most 80 steps. Radians. Throws std::domain_error unless the eccentricity is
// 0 or more and under 1 and the mean anomaly is finite.
double
eccentric_anomaly(double mean_anomaly, double eccentricity)
{
    if (!std::isfinite(mean_anomaly) || !(eccentricity >= 0.0) ||
        !(eccentricity < 1.0)) {
        throw std::domain_error("eccentric_anomaly: the eccentricity must "
            "be 0 or more and under 1, and the mean anomaly finite");
    }
    // Work in -pi to pi and on the positive half, where the root lies
    // between M and pi: E - e sin E - M is not positive at M and not
    // negative at pi.
    const double turns = std::floor(mean_anomaly / (2.0 * k_pi) + 0.5);
    const double m = mean_anomaly - turns * 2.0 * k_pi;
    const double target = std::fabs(m);
    double low = target;
    double high = k_pi;
    // JPL's starting value, E0 = M + e sin M.
    double e_now = target + eccentricity * std::sin(target);
    for (int i = 0; i < 80; ++i) {
        const double f = e_now - eccentricity * std::sin(e_now) - target;
        if (f > 0.0) {
            high = e_now;
        } else {
            low = e_now;
        }
        double next = e_now - f / (1.0 - eccentricity * std::cos(e_now));
        // A Newton step that leaves the bracket is replaced by its middle.
        if (!(next >= low) || !(next <= high)) {
            next = 0.5 * (low + high);
        }
        const double step = std::fabs(next - e_now);
        e_now = next;
        if (step <= 1e-15 * std::max(1.0, e_now)) {
            break;
        }
    }
    const double signed_e = m < 0.0 ? -e_now : e_now;
    return signed_e + turns * 2.0 * k_pi;
}

// The vector turned about the x axis by k_obliquity_iau76_arcsec.
Vec3
ecliptic_to_equatorial(const Vec3 &ecliptic)
{
    static const double k_sin = std::sin(k_obliquity_iau76_arcsec * k_arcsec);
    static const double k_cos = std::cos(k_obliquity_iau76_arcsec * k_arcsec);
    return {ecliptic[0], k_cos * ecliptic[1] - k_sin * ecliptic[2],
        k_sin * ecliptic[1] + k_cos * ecliptic[2]};
}

namespace {

// The place and velocity in the orbit's plane (x toward perihelion) turned
// to the ecliptic and then the equator.
Vec3
plane_to_equatorial(const Elements &el, double xp, double yp)
{
    const double cw = std::cos(el.arg_perihelion);
    const double sw = std::sin(el.arg_perihelion);
    const double cn = std::cos(el.ascending_node);
    const double sn = std::sin(el.ascending_node);
    const double ci = std::cos(el.inclination);
    const double si = std::sin(el.inclination);
    // To the ecliptic: Rz(-node) Rx(-inclination) Rz(-perihelion), written
    // out as on JPL's page.
    const Vec3 ecliptic = {
        (cw * cn - sw * sn * ci) * xp + (-sw * cn - cw * sn * ci) * yp,
        (cw * sn + sw * cn * ci) * xp + (-sw * sn + cw * cn * ci) * yp,
        sw * si * xp + cw * si * yp};
    return ecliptic_to_equatorial(ecliptic);
}

// Throws std::domain_error naming `who` unless the semimajor axis is above 0
// and the eccentricity is 0 or more and under 1.
void
require_ellipse(const Elements &el, const char *who)
{
    if (!(el.semimajor_axis_au > 0.0) || !(el.eccentricity >= 0.0) ||
        !(el.eccentricity < 1.0)) {
        throw std::domain_error(std::string(who) + ": not an ellipse");
    }
}

}  // namespace

// The place on the ellipse at jd_tt, with the mean anomaly advanced from the
// epoch by the elements' mean motion.
Vec3
heliocentric_position(const Elements &el, double jd_tt)
{
    require_ellipse(el, "heliocentric_position");
    const double mean = el.mean_anomaly +
        el.mean_motion * (jd_tt - el.epoch_jd_tt);
    const double ecc = eccentric_anomaly(mean, el.eccentricity);
    // In the orbit's plane, x toward perihelion.
    const double xp = el.semimajor_axis_au * (std::cos(ecc) - el.eccentricity);
    const double yp = el.semimajor_axis_au *
        std::sqrt(1.0 - el.eccentricity * el.eccentricity) * std::sin(ecc);
    return plane_to_equatorial(el, xp, yp);
}

// The place as heliocentric_position gives it, and the velocity from the rate
// of the eccentric anomaly that the semimajor axis and k_gauss give.
State
heliocentric_state(const Elements &el, double jd_tt)
{
    require_ellipse(el, "heliocentric_state");
    const double a = el.semimajor_axis_au;
    const double e = el.eccentricity;
    const double mean = el.mean_anomaly +
        el.mean_motion * (jd_tt - el.epoch_jd_tt);
    const double ecc = eccentric_anomaly(mean, e);
    const double root = std::sqrt(1.0 - e * e);
    State out;
    out.position = plane_to_equatorial(el, a * (std::cos(ecc) - e),
        a * root * std::sin(ecc));
    // Kepler's equation differentiated: dE/dt = n / (1 - e cos E), with n
    // the mean motion the semimajor axis implies.
    const double n = k_gauss / (a * std::sqrt(a));
    const double ecc_rate = n / (1.0 - e * std::cos(ecc));
    out.velocity = plane_to_equatorial(el, -a * std::sin(ecc) * ecc_rate,
        a * root * std::cos(ecc) * ecc_rate);
    return out;
}

}  // namespace objectica
