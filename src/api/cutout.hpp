// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          src/api/cutout.hpp
// Purpose:       A small picture cut from a frame around a place, for a
//                person to look at, and the arithmetic between the frame's
//                pixels and the picture's.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// A picture is for looking, never for measuring.
//
// What a picture pixel is. On a color mosaic it is 1 cell of 2 by 2 frame
// pixels, shown as the mean of the cell's 2 green pixels, so the picture
// has half the frame's resolution, as the detection image has. On a frame
// with no mosaic it is 1 frame pixel.
//
// Which way up. A picture is turned so that north is as near up, and east
// as near left, as quarter turns and a mirror can bring them: 1 of the 8
// ways a square can be laid on itself, chosen from the plate solution. No
// pixel is resampled. A frame taken after the mount changed sides, stored
// half a turn from the frames before it, so comes out the same way up as
// they do. What is left over, up to 45 degrees for a camera mounted at an
// odd angle and whatever small rotation there is between frames, is not
// taken out.
//
// Where it is cut. The picture is centered on the cell (or pixel) that
// holds the place asked for, moved by whole cells only. 2 frames of 1
// field cut around the same place on the sky therefore line up to within
// 1 picture pixel.
//
// Brightness. The sky level is the median of the picture's own values and
// the noise is 1.4826 times the median distance from it (which a few
// stars do not move). Black is 2 noise units below the sky and white is
// `stretch` units above it, linear between. Every frame of a blink so gets
// the same look, whatever its own sky was. Parts of the picture that fall
// outside the frame are black.
//
// Units: frame positions in frame pixels with (0, 0) the center of the
// first stored pixel; picture positions in picture pixels with (0, 0) the
// center of the top left pixel, x to the right and y down.
#pragma once

#include <vector>

#include "bayer.hpp"
#include "fits_file.hpp"

namespace objectica {

// 1 of the 8 ways to lay a square on itself: a step of (dx, dy) cells on
// the frame is a step of (xx dx + xy dy, yx dx + yy dy) pixels on the
// picture. Each row and column holds a single 1 or -1.
struct Orientation {
    int xx = 1;
    int xy = 0;
    int yx = 0;
    int yy = 1;
};

// The orientation that brings north nearest up and east nearest left on
// the picture, given what a step of 1 frame pixel in x and in y is on the
// sky: (east_x, north_x) for the step in x and (east_y, north_y) for the
// step in y, in any 1 unit.
Orientation orientation_north_up(double east_x, double north_x,
    double east_y, double north_y);

// How a picture sits on its frame.
struct Cutout_geometry {
    int size = 0;           // the picture is size by size pixels
    int step = 1;           // frame pixels to a picture pixel: 2 on a mosaic
    long center_cell_x = 0; // the cell (or pixel) at the picture's center
    long center_cell_y = 0;
    Orientation turn;
    // The picture position of a frame position; fractions are kept.
    void to_picture(double frame_x, double frame_y, double &x,
        double &y) const;
    // The frame cell a picture pixel shows.
    void to_cell(int picture_x, int picture_y, long &cell_x,
        long &cell_y) const;
    // True when a picture position is inside the picture, taking pixel
    // centers to reach half a pixel each way.
    bool inside(double x, double y) const;
};

// The geometry of a picture `size` pixels square centered on a frame
// position and turned by `turn`. `mosaic` says whether the frame is a
// color mosaic. Throws std::invalid_argument for a size under 8 or over
// 2048.
Cutout_geometry cutout_geometry(double center_x, double center_y, int size,
    bool mosaic, const Orientation &turn);

// A picture.
struct Cutout {
    Cutout_geometry geometry;
    std::vector<unsigned char> pixels;  // size x size, first row at the top
    double sky = 0.0;       // camera units, of the picture's own values
    double noise = 0.0;     // camera units; 0 for a picture with no spread
    double covered = 0.0;   // the share of the picture that is on the frame
};

// Cuts the picture from a frame read row by row. `layout` is the frame's
// color mosaic, or null for none; a mosaic with other than 2 green pixels
// to a cell is shown as the mean of all 4. `stretch` is how many noise
// units above the sky white is. Throws std::invalid_argument for a stretch
// that is not above 0.
Cutout cut_picture(Row_source &frame, const Cfa_layout *layout,
    const Cutout_geometry &geometry, double stretch);

}  // namespace objectica
