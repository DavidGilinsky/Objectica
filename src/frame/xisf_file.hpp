// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/frame/xisf_file.hpp
// Purpose:       Reading XISF, PixInsight's image format, far enough to use
//                the master frames PixInsight writes: one uncompressed
//                single-channel image stored as an attachment.
// Created:       2026-12-10
// Last Modified: 2026-12-10
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
#pragma once

#include <string>

#include "fits_file.hpp"

namespace objectica {

// Reads the first image of a monolithic XISF 1.0 file. The FITS keywords
// PixInsight embeds become the header. Supported: 1 channel; samples UInt8,
// UInt16, UInt32, Float32 or Float64; little-endian; stored uncompressed as
// an attachment. Anything else stops with a std::runtime_error that names
// the file and the feature, since reading it wrongly would be worse.
//
// adu_scale is set so that pixel times adu_scale is in 16-bit camera units:
// 1 for UInt16, and for floating point 65535 divided by the upper bound the
// file declares (PixInsight's 0 to 1 range gives 65535).
Fits_frame read_xisf(const std::string &path, bool with_pixels);

}  // namespace objectica
