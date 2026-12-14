// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          rotation.hpp
// Purpose:       3-vectors and 3x3 rotation matrices, with the 3 elementary
//                rotations as USNO Circular 179 defines them (page xiii,
//                R1, R2, R3): each turns the axes, not the vector, by a
//                positive angle counterclockwise seen from the positive
//                end of the axis. Angles are in radians.
// Created:       2026-12-11
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <array>
#include <cmath>

namespace objectica {

using Vec3 = std::array<double, 3>;
using Mat3 = std::array<Vec3, 3>;   // m[row][column]

// R1: the axes turned about x by `angle`.
inline Mat3
rotation_x(double angle)
{
    const double s = std::sin(angle);
    const double c = std::cos(angle);
    return {{{1.0, 0.0, 0.0}, {0.0, c, s}, {0.0, -s, c}}};
}

// R2: the axes turned about y by `angle`.
inline Mat3
rotation_y(double angle)
{
    const double s = std::sin(angle);
    const double c = std::cos(angle);
    return {{{c, 0.0, -s}, {0.0, 1.0, 0.0}, {s, 0.0, c}}};
}

// R3: the axes turned about z by `angle`.
inline Mat3
rotation_z(double angle)
{
    const double s = std::sin(angle);
    const double c = std::cos(angle);
    return {{{c, s, 0.0}, {-s, c, 0.0}, {0.0, 0.0, 1.0}}};
}

// a x b: the rotation b applied first, then a.
inline Mat3
multiply(const Mat3 &a, const Mat3 &b)
{
    Mat3 out{};
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            double sum = 0.0;
            for (int k = 0; k < 3; ++k) {
                sum += a[i][k] * b[k][j];
            }
            out[i][j] = sum;
        }
    }
    return out;
}

// The inverse of a rotation.
inline Mat3
transpose(const Mat3 &m)
{
    Mat3 out{};
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            out[i][j] = m[j][i];
        }
    }
    return out;
}

// The matrix m applied to the vector v.
inline Vec3
rotate(const Mat3 &m, const Vec3 &v)
{
    Vec3 out{};
    for (int i = 0; i < 3; ++i) {
        out[i] = m[i][0] * v[0] + m[i][1] * v[1] + m[i][2] * v[2];
    }
    return out;
}

// The length of v.
inline double
norm(const Vec3 &v)
{
    return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

}  // namespace objectica
