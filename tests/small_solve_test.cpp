// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/small_solve_test.cpp
// Purpose:       Tests the small symmetric solver: a known system, the
//                inverse, and refusal of a matrix that is not positive
//                definite.
// Created:       2026-12-10
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#include <cmath>
#include <vector>

#include "small_solve.hpp"
#include "test_util.hpp"

// Runs the small solver's tests: a 3 x 3 system of known solution, its
// inverse, and a matrix that is not positive definite.
int
main()
{
    using namespace objectica;
    // A = [[4, 2, 0], [2, 5, 1], [0, 1, 3]], x = (1, -2, 3), b = A x.
    const std::vector<double> a = {4, 2, 0, 2, 5, 1, 0, 1, 3};
    std::vector<double> b = {0, -5, 7};
    std::vector<double> l = a;
    test::check(cholesky_factor(l, 3), "a positive definite matrix factors");
    cholesky_solve(l, 3, b);
    test::check(std::fabs(b[0] - 1.0) < 1e-12 &&
        std::fabs(b[1] + 2.0) < 1e-12 && std::fabs(b[2] - 3.0) < 1e-12,
        "the known solution comes back");

    std::vector<double> inverse;
    test::check(invert_spd(a, 3, inverse), "the inverse is found");
    double worst = 0.0;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            double sum = 0.0;
            for (int k = 0; k < 3; ++k) {
                sum += a[static_cast<std::size_t>(i * 3 + k)] *
                    inverse[static_cast<std::size_t>(k * 3 + j)];
            }
            worst = std::max(worst, std::fabs(sum - (i == j ? 1.0 : 0.0)));
        }
    }
    test::check(worst < 1e-12, "matrix times inverse is the identity");

    std::vector<double> indefinite = {1, 2, 2, 1};
    test::check(!cholesky_factor(indefinite, 2),
        "a matrix that is not positive definite is refused");
    std::vector<double> untouched = {42.0};
    test::check(!invert_spd({1, 2, 2, 1}, 2, untouched) &&
        untouched.size() == 1, "and its inverse is not written");
    return test::test_result();
}
