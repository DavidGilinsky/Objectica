// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          catalog_rows.hpp
// Purpose:       Catalog rows as comma-separated text: reading what a Gaia
//                query service returns, and writing and reading the same
//                columns for the cache on disk.
// Created:       2026-12-10
// Last Modified: 2026-12-10
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------

#pragma once

#include <string>
#include <vector>

#include "reference_catalog.hpp"

namespace objectica {

// The Gaia columns Objectica asks for, in the order it writes them. These
// are the column names of Gaia DR3's gaia_source table.
extern const char *const k_gaia_columns;

// Parse a table whose first line names its columns. Columns are found by
// name, so their order and any extra columns do not matter; an empty field
// or "null" becomes not-a-number. Throws std::runtime_error when a needed
// column is absent or a row is malformed, naming the line.
std::vector<Catalog_row> parse_catalog_csv(const std::string &text);

// The same columns as text, every number written so that it reads back
// unchanged.
std::string write_catalog_csv(const std::vector<Catalog_row> &rows);

}  // namespace objectica
