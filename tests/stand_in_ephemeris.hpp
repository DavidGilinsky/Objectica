// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          stand_in_ephemeris.hpp
// Purpose:       A stand-in for JPL's files in tests: a solar system of a
//                drifting Sun alone, an approximate Earth about it, and a
//                body moved by Runge-Kutta steps. It shares no code with
//                ASSIST, so stage 2 and what is built on it can be tested
//                with no data files.
// Created:       2026-12-12
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

#include "earth_approx.hpp"
#include "precise.hpp"

namespace test {

using namespace objectica;

constexpr double k_deg = 3.14159265358979323846 / 180.0;
constexpr double k_j2000 = 2451545.0;

// Elements from a (au), e, the 4 angles in degrees (stored in radians) and
// the epoch as a Julian date in TT. The mean motion, radians a day, comes
// from the semimajor axis and the Gaussian constant.
inline Elements
make_elements(double a, double e, double incl_deg, double node_deg,
    double peri_deg, double mean_deg, double epoch)
{
    Elements el;
    el.epoch_jd_tt = epoch;
    el.semimajor_axis_au = a;
    el.eccentricity = e;
    el.inclination = incl_deg * k_deg;
    el.ascending_node = node_deg * k_deg;
    el.arg_perihelion = peri_deg * k_deg;
    el.mean_anomaly = mean_deg * k_deg;
    el.mean_motion = k_gauss / (a * std::sqrt(a));
    return el;
}

// The length of a vector.
inline double
length(const Vec3 &v)
{
    return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

// The vector a - b.
inline Vec3
difference(const Vec3 &a, const Vec3 &b)
{
    return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}

// A solar system of the Sun alone, which drifts in a straight line from
// the barycenter so that a mistake between the 2 origins shows. The Earth
// is the approximate one of earth_approx.hpp about that Sun. A body is
// moved by fourth-order Runge-Kutta steps of 0.02 day under the Sun's
// attraction.
class Stand_in : public Ephemeris {
public:
    // The Sun at t days from J2000: on a straight line from near the
    // barycenter, at a constant velocity. Positions are in au, velocities in au
    // a day.
    State
    sun(double t) const override
    {
        State s;
        s.position = {0.004 + 1.0e-6 * t, -0.002 + 2.0e-6 * t,
            0.001 - 1.5e-6 * t};
        s.velocity = {1.0e-6, 2.0e-6, -1.5e-6};
        return s;
    }

    // The Earth at t days from J2000: the Sun's place with the approximate
    // Earth's added, and the Sun's velocity. Refuses a t of 20000 days or more
    // from J2000.
    State
    earth(double t) const override
    {
        if (!(std::fabs(t) < 20000.0)) {
            throw std::out_of_range("stand-in: outside its span");
        }
        State s = sun(t);
        const Vec3 e = approximate_earth(k_j2000 + t);
        for (int k = 0; k < 3; ++k) {
            s.position[k] += e[k];
        }
        return s;
    }

    // A Moon on a circle about the Earth in the plane z = 0 of these
    // axes: 0.00257 au out, once round in 27.3 days, toward +x at t = 0.
    State
    moon(double t) const override
    {
        State s = earth(t);
        const double turn = 2.0 * 3.14159265358979323846 * t / 27.3;
        s.position[0] += 0.00257 * std::cos(turn);
        s.position[1] += 0.00257 * std::sin(turn);
        return s;
    }

    // The body's state at each of `times` (days from J2000), stepped on
    // from the state `start` at t0 and from each time to the next, by
    // steps of 0.02 day at most.
    std::vector<State>
    propagate(const State &start, double t0,
        const std::vector<double> &times) const override
    {
        std::vector<State> out;
        State s = start;
        double t = t0;
        for (double goal : times) {
            // Outside the span it claims, the stand-in refuses as JPL's
            // files do; a goal that is not a number would never be met.
            if (!(std::fabs(goal) < 20000.0)) {
                throw std::runtime_error("stand-in: outside its span");
            }
            while (t != goal) {
                double h = goal - t;
                if (std::fabs(h) > 0.02) {
                    h = h > 0.0 ? 0.02 : -0.02;
                }
                s = step(s, t, h);
                t = std::fabs(goal - (t + h)) < 1e-13 ? goal : t + h;
            }
            out.push_back(s);
        }
        return out;
    }

    // What this ephemeris calls itself.
    std::string
    description() const override
    {
        return "a stand-in";
    }

private:
    struct Rate {
        Vec3 v;
        Vec3 a;
    };

    // The rates of change of a state at t: its velocity, and the acceleration
    // toward the Sun where the Sun is at t.
    Rate
    rate(const State &s, double t) const
    {
        const Vec3 d = difference(s.position, sun(t).position);
        const double r = length(d);
        const double f = -k_gauss * k_gauss / (r * r * r);
        return {s.velocity, {f * d[0], f * d[1], f * d[2]}};
    }

    // The state moved on by h days at the rates k.
    static State
    advanced(const State &s, const Rate &k, double h)
    {
        State out = s;
        for (int i = 0; i < 3; ++i) {
            out.position[i] += h * k.v[i];
            out.velocity[i] += h * k.a[i];
        }
        return out;
    }

    // 1 fourth-order Runge-Kutta step of h days from the state s at t.
    State
    step(const State &s, double t, double h) const
    {
        const Rate k1 = rate(s, t);
        const Rate k2 = rate(advanced(s, k1, 0.5 * h), t + 0.5 * h);
        const Rate k3 = rate(advanced(s, k2, 0.5 * h), t + 0.5 * h);
        const Rate k4 = rate(advanced(s, k3, h), t + h);
        State out = s;
        for (int i = 0; i < 3; ++i) {
            out.position[i] += h / 6.0 *
                (k1.v[i] + 2.0 * k2.v[i] + 2.0 * k3.v[i] + k4.v[i]);
            out.velocity[i] += h / 6.0 *
                (k1.a[i] + 2.0 * k2.a[i] + 2.0 * k3.a[i] + k4.a[i]);
        }
        return out;
    }
};

}  // namespace test
