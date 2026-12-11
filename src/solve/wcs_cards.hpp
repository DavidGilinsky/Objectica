// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          wcs_cards.hpp
// Purpose:       A plate solution as FITS header cards, in the standard
//                keywords other software reads (tangent plane with SIP
//                distortion), and back from a header.
// Created:       2026-12-11
// Last Modified: 2026-12-11
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <optional>
#include <string>
#include <vector>

#include "fits_file.hpp"
#include "projection.hpp"
#include "solve.hpp"

namespace objectica {

// The projection alone. FITS counts pixels from 1 and Objectica from 0, so
// CRPIX is 1 more than the reference pixel here.
std::vector<Card> wcs_cards(const Sky_wcs &wcs);

// The projection and what is to be known of how it was reached: the
// catalog by its MPC name, the date the star positions were moved to, the
// star counts, the scatter and the order.
std::vector<Card> solution_cards(const Plate_solution &solution,
    const std::string &catalog_name, double epoch_year);

// True for every keyword a plate solution is written in, by this or by
// other software: all of them go before a new solution is written, so no
// part of an old one is left to contradict it.
bool is_solution_key(const std::string &key);

// The projection a header holds, if it is one this code can read: a
// tangent plane with a CD matrix in degrees, with or without SIP.
std::optional<Sky_wcs> wcs_from_header(const Header &header);

}  // namespace objectica
