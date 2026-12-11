// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/core/small_solve.hpp
// Purpose:       Solving and inverting the small symmetric systems that least
//                squares fits produce (a dozen unknowns at most), by
//                Cholesky factorization. No library is needed at this size.
// Created:       2026-12-10
// Last Modified: 2026-12-10
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <cmath>
#include <vector>

namespace objectica {

// Factors the symmetric positive definite n x n matrix `a` (row-major, n * n
// values) in place into L, lower triangle, with a = L L^T. False when the
// matrix is not positive definite.
inline bool
cholesky_factor(std::vector<double> &a, int n)
{
    for (int j = 0; j < n; ++j) {
        double d = a[static_cast<std::size_t>(j * n + j)];
        for (int k = 0; k < j; ++k) {
            const double l = a[static_cast<std::size_t>(j * n + k)];
            d -= l * l;
        }
        if (!(d > 0.0) || !std::isfinite(d)) {
            return false;
        }
        d = std::sqrt(d);
        a[static_cast<std::size_t>(j * n + j)] = d;
        for (int i = j + 1; i < n; ++i) {
            double s = a[static_cast<std::size_t>(i * n + j)];
            for (int k = 0; k < j; ++k) {
                s -= a[static_cast<std::size_t>(i * n + k)] *
                    a[static_cast<std::size_t>(j * n + k)];
            }
            a[static_cast<std::size_t>(i * n + j)] = s / d;
        }
    }
    return true;
}

// Solves L L^T x = b given the factor from cholesky_factor. `b` becomes x.
inline void
cholesky_solve(const std::vector<double> &l, int n, std::vector<double> &b)
{
    for (int i = 0; i < n; ++i) {
        double s = b[static_cast<std::size_t>(i)];
        for (int k = 0; k < i; ++k) {
            s -= l[static_cast<std::size_t>(i * n + k)] *
                b[static_cast<std::size_t>(k)];
        }
        b[static_cast<std::size_t>(i)] =
            s / l[static_cast<std::size_t>(i * n + i)];
    }
    for (int i = n - 1; i >= 0; --i) {
        double s = b[static_cast<std::size_t>(i)];
        for (int k = i + 1; k < n; ++k) {
            s -= l[static_cast<std::size_t>(k * n + i)] *
                b[static_cast<std::size_t>(k)];
        }
        b[static_cast<std::size_t>(i)] =
            s / l[static_cast<std::size_t>(i * n + i)];
    }
}

// The inverse of the symmetric positive definite matrix `a`. False, with
// `inverse` untouched, when it is not positive definite.
inline bool
invert_spd(std::vector<double> a, int n, std::vector<double> &inverse)
{
    if (!cholesky_factor(a, n)) {
        return false;
    }
    std::vector<double> out(static_cast<std::size_t>(n * n), 0.0);
    std::vector<double> column(static_cast<std::size_t>(n));
    for (int j = 0; j < n; ++j) {
        for (int i = 0; i < n; ++i) {
            column[static_cast<std::size_t>(i)] = i == j ? 1.0 : 0.0;
        }
        cholesky_solve(a, n, column);
        for (int i = 0; i < n; ++i) {
            out[static_cast<std::size_t>(i * n + j)] =
                column[static_cast<std::size_t>(i)];
        }
    }
    inverse.swap(out);
    return true;
}

}  // namespace objectica
