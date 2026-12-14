// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          earth_orientation.cpp
// Purpose:       Frame bias, precession, nutation, sidereal time and the
//                Earth-fixed to celestial rotation. Sources and accuracy
//                are stated in earth_orientation.hpp.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#include "earth_orientation.hpp"

#include <cmath>

namespace objectica {

namespace {

constexpr double k_arcsec_per_turn = 1296000.0;

// 1 term of the nutation series: the multipliers of l, l', F, D and Omega,
// then the amplitudes in microarcseconds.
struct Nutation_term {
    int l;
    int l_prime;
    int f;
    int d;
    int omega;
    double dpsi_sin;
    double dpsi_cos;
    double deps_cos;
    double deps_sin;
};

// IERS Conventions (2010), tables 5.3a (longitude: A_i with the sine,
// A"_i with the cosine) and 5.3b (obliquity: B_i with the cosine, B"_i
// with the sine), block j = 0: every lunisolar term with an amplitude of
// 1000 microarcseconds or more in either table, largest first.
constexpr Nutation_term k_nutation_terms[] = {
    {0, 0, 0, 0, 1, -17206424.18, 3338.60, 9205233.10, 1537.70},
    {0, 0, 2,-2, 2, -1317091.22, -1369.60, 573033.60, -458.70},
    {0, 0, 2, 0, 2, -227641.81, 279.60, 97846.10, 137.40},
    {0, 0, 0, 0, 2, 207455.40, -69.80, -89749.20, -29.10},
    {0, 1, 0, 0, 0, 147587.70, 1181.70, 7387.10, -192.40},
    {1, 0, 0, 0, 0, 71115.90, -87.20, -675.00, 35.80},
    {0, 1, 2,-2, 2, -51682.10, -52.40, 22438.60, -17.40},
    {0, 0, 2, 0, 1, -38730.20, 38.00, 20073.00, 31.80},
    {1, 0, 2, 0, 2, -30146.40, 81.60, 12902.60, 36.70},
    {0, 1,-2, 2,-2, -21582.90, 11.10, -9592.90, -13.20},
    {1, 0, 0,-2, 0, -15699.80, -16.80, -123.50, -8.20},
    {0, 0, 2,-2, 1, 12822.70, 18.10, -6898.20, 3.90},
    {1, 0,-2, 0,-2, -12345.70, 1.90, -5331.10, 0.40},
    {0, 0, 0, 2, 0, 6337.90, -15.00, -122.00, 2.90},
    {1, 0, 0, 0, 1, 6311.00, 2.70, -3322.80, -0.90},
    {1, 0,-2,-2,-2, 5964.50, 14.90, 2554.50, -6.60},
    {1, 0, 0, 0,-1, 5797.60, -18.90, 3142.90, 7.50},
    {1, 0, 2, 0, 1, -5161.30, 12.90, 2636.60, 7.80},
    {2, 0, 0,-2, 0, 4772.20, -1.80, 47.70, 2.50},
    {2, 0,-2, 0,-1, -4589.30, 3.10, -2423.60, -2.00},
    {0, 0, 2, 2, 2, -3856.60, 15.80, 1645.00, 6.80},
    {0, 2,-2, 2,-2, -3248.10, 0.00, -1387.00, 0.00},
    {2, 0, 2, 0, 2, -3104.60, 13.10, 1323.80, 5.90},
    {2, 0, 0, 0, 0, 2924.30, -7.40, -60.90, 1.30},
    {1, 0, 2,-2, 2, 2859.30, -0.10, -1233.80, -0.30},
    {0, 0, 2, 0, 0, 2588.70, -6.60, -55.00, 1.10},
    {0, 0, 2,-2, 0, -2178.30, 1.30, -16.70, -1.30},
    {1, 0,-2, 0,-1, -2044.10, 1.00, -1075.80, 0.30},
    {0, 2, 0, 0, 0, 1670.70, -1.00, 16.80, 1.00},
    {0, 2, 2,-2, 2, -1579.40, -1.60, 685.00, -0.50},
    {1, 0, 0,-2,-1, -1516.40, 1.10, -800.10, 0.10},
    {0, 1, 0, 0, 1, -1405.30, 7.90, 855.10, -4.50},
    {1, 0, 0,-2, 1, -1287.30, -3.70, 695.30, -1.40},
    {0, 1, 0, 0,-1, 1265.40, 6.30, 641.50, -2.60},
    {2, 0,-2, 0, 0, 1102.40, -1.40, 10.40, -0.20},
    {1, 0,-2,-2,-1, 1020.40, 2.50, 522.20, -1.50},
};

// Table 5.3a, block j = 1, term 1321: the amplitude of sin(Omega) in
// longitude changes by this many microarcseconds per century. It is the
// only rate of 1000 or more in either table.
constexpr double k_dpsi_sin_omega_rate = -17418.82;

constexpr double k_microarcsec = k_arcsec * 1.0e-6;

// An angle given in arcseconds, as radians within one turn of 0.
double
arcsec_to_radians(double arcsec)
{
    return std::fmod(arcsec, k_arcsec_per_turn) * k_arcsec;
}

// The angle in [0, 2 pi).
double
wrap_two_pi(double angle)
{
    double a = std::fmod(angle, k_two_pi);
    if (a < 0.0) {
        a += k_two_pi;
    }
    return a;
}

}  // namespace

// The mean obliquity of date in radians, a polynomial in t.
double
mean_obliquity(double t)
{
    const double arcsec = k_obliquity_j2000_arcsec + t * (-46.836769 +
        t * (-0.0001831 + t * (0.00200340 + t * (-0.000000576 +
        t * -0.0000000434))));
    return arcsec * k_arcsec;
}

// The frame bias rotation, from its 3 fixed angles.
Mat3
frame_bias_matrix()
{
    return multiply(rotation_x(-k_bias_eta0_arcsec * k_arcsec),
        multiply(rotation_y(k_bias_xi0_arcsec * k_arcsec),
        rotation_z(k_bias_d_alpha0_arcsec * k_arcsec)));
}

// The precession rotation from J2000.0 to the date, from the angles psi_A,
// omega_A and chi_A.
Mat3
precession_matrix(double t)
{
    // Equation 5.7, in arcseconds.
    const double psi_a = t * (5038.481507 + t * (-1.0790069 +
        t * (-0.00114045 + t * (0.000132851 + t * -0.0000000951))));
    const double omega_a = k_obliquity_j2000_arcsec + t * (-0.025754 +
        t * (0.0512623 + t * (-0.00772503 + t * (-0.000000467 +
        t * 0.0000003337))));
    const double chi_a = t * (10.556403 + t * (-2.3814292 +
        t * (-0.00121197 + t * (0.000170663 + t * -0.0000000560))));
    // P = R3(chi_A) R1(-omega_A) R3(-psi_A) R1(eps_0).
    return multiply(rotation_z(chi_a * k_arcsec),
        multiply(rotation_x(-omega_a * k_arcsec),
        multiply(rotation_z(-psi_a * k_arcsec),
        rotation_x(k_obliquity_j2000_arcsec * k_arcsec))));
}

// The arguments l, l', F, D and Omega at t, in radians within 1 turn of 0.
std::array<double, 5>
lunisolar_arguments(double t)
{
    // Equation 5.19, in arcseconds.
    const double l = 485868.249036 + t * (1717915923.2178 + t * (31.8792 +
        t * (0.051635 + t * -0.00024470)));
    const double l_prime = 1287104.79305 + t * (129596581.0481 +
        t * (-0.5532 + t * (0.000136 + t * -0.00001149)));
    const double f = 335779.526232 + t * (1739527262.8478 + t * (-12.7512 +
        t * (-0.001037 + t * 0.00000417)));
    const double d = 1072260.70369 + t * (1602961601.2090 + t * (-6.3706 +
        t * (0.006593 + t * -0.00003169)));
    const double omega = 450160.398036 + t * (-6962890.5431 + t * (7.4722 +
        t * (0.007702 + t * -0.00005939)));
    return {arcsec_to_radians(l), arcsec_to_radians(l_prime),
        arcsec_to_radians(f), arcsec_to_radians(d),
        arcsec_to_radians(omega)};
}

// Nutation in longitude and in obliquity, in radians: the sum of the terms
// above and the 1 term that grows with t.
Nutation
nutation(double t)
{
    const std::array<double, 5> a = lunisolar_arguments(t);
    double dpsi = 0.0;      // microarcseconds
    double deps = 0.0;
    for (const Nutation_term &term : k_nutation_terms) {
        const double phase = term.l * a[0] + term.l_prime * a[1] +
            term.f * a[2] + term.d * a[3] + term.omega * a[4];
        const double s = std::sin(phase);
        const double c = std::cos(phase);
        dpsi += term.dpsi_sin * s + term.dpsi_cos * c;
        deps += term.deps_cos * c + term.deps_sin * s;
    }
    dpsi += k_dpsi_sin_omega_rate * t * std::sin(a[4]);
    Nutation n;
    n.dpsi = dpsi * k_microarcsec;
    n.deps = deps * k_microarcsec;
    return n;
}

// The nutation rotation, from the mean obliquity of date and the nutation
// given.
Mat3
nutation_matrix(double t, const Nutation &n)
{
    // N = R1(-eps') R3(-dpsi) R1(eps), eps' the true obliquity.
    const double eps = mean_obliquity(t);
    return multiply(rotation_x(-(eps + n.deps)),
        multiply(rotation_z(-n.dpsi), rotation_x(eps)));
}

// The Earth rotation angle at a UT1 date, in radians.
double
earth_rotation_angle(Julian_date ut1)
{
    // Equation 2.11, in turns. D_U is days of UT1 from J2000.0; the
    // fraction of the Julian date is formed from the 2 parts so that the
    // whole days never enter the sum.
    const double d_u = (ut1.day - k_jd_j2000) + ut1.fraction;
    const double day_fraction = std::fmod(ut1.day, 1.0) + ut1.fraction;
    const double turns = 0.7790572732640 + 0.00273781191135448 * d_u +
        day_fraction;
    return wrap_two_pi(std::fmod(turns, 1.0) * k_two_pi);
}

// The Earth rotation angle plus a polynomial in t, in radians.
double
greenwich_mean_sidereal_time(Julian_date ut1, double t)
{
    // Equation 2.12: the polynomial is in arcseconds.
    const double precession = 0.014506 + t * (4612.156534 + t * (1.3915817 +
        t * (-0.00000044 + t * (-0.000029956 + t * -0.0000000368))));
    return wrap_two_pi(earth_rotation_angle(ut1) + precession * k_arcsec);
}

// Nutation in longitude times the cosine of the mean obliquity, plus the
// complementary terms, in radians.
double
equation_of_equinoxes(double t, const Nutation &n)
{
    const std::array<double, 5> a = lunisolar_arguments(t);
    const double f = a[2];
    const double d = a[3];
    const double omega = a[4];
    // Equation 2.14: the complementary terms, in arcseconds.
    const double complementary =
        0.00264096 * std::sin(omega) +
        0.00006352 * std::sin(2.0 * omega) +
        0.00001175 * std::sin(2.0 * f - 2.0 * d + 3.0 * omega) +
        0.00001121 * std::sin(2.0 * f - 2.0 * d + omega) -
        0.00000455 * std::sin(2.0 * f - 2.0 * d + 2.0 * omega) +
        0.00000202 * std::sin(2.0 * f + 3.0 * omega) +
        0.00000198 * std::sin(2.0 * f + omega) -
        0.00000172 * std::sin(3.0 * omega) -
        0.00000087 * t * std::sin(omega);
    return n.dpsi * std::cos(mean_obliquity(t)) + complementary * k_arcsec;
}

// Mean sidereal time plus the equation of the equinoxes, in radians.
double
greenwich_apparent_sidereal_time(Julian_date ut1, double t)
{
    return wrap_two_pi(greenwich_mean_sidereal_time(ut1, t) +
        equation_of_equinoxes(t, nutation(t)));
}

// The ITRS to GCRS rotation: polar motion, the turn by apparent sidereal time,
// then nutation, precession and frame bias undone.
Mat3
terrestrial_to_celestial(Julian_date tt, Julian_date ut1,
    const Polar_motion &pole)
{
    const double t = centuries_since_j2000(tt);
    const Nutation n = nutation(t);
    const double gast = wrap_two_pi(greenwich_mean_sidereal_time(ut1, t) +
        equation_of_equinoxes(t, n));
    // Equation 6.13 with s' = 0: W = R2(x_p) R1(y_p).
    const Mat3 wobble = multiply(rotation_y(pole.x), rotation_x(pole.y));
    // GCRS to the true equator and equinox of date: N P B.
    const Mat3 npb = multiply(nutation_matrix(t, n),
        multiply(precession_matrix(t), frame_bias_matrix()));
    return multiply(transpose(npb), multiply(rotation_z(-gast), wobble));
}

}  // namespace objectica
