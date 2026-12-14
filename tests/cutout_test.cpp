// ---------------------------------------------------------------------------
// Author:        David Gilinsky
// File:          tests/cutout_test.cpp
// Purpose:       Tests of the picture cut from a frame: which way up it is
//                turned, which frame pixel each picture pixel shows, and
//                how brightness is stretched.
// Created:       2026-12-14
// Last Modified: 2026-12-14
// Version:       0.1.0
// License:       GPL-3.0-or-later
// ---------------------------------------------------------------------------
//
// Frames here are held in memory and their pixels follow a rule, so what a
// picture pixel must show is known.

#include <cmath>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

#include "cutout.hpp"
#include "test_util.hpp"

using namespace objectica;

namespace {

// A frame in memory whose pixel (x, y) holds rule(x, y).
class Rule_frame : public Row_source {
public:
    // A frame of this size following `rule`.
    Rule_frame(long width, long height,
        std::function<float(long, long)> rule)
        : width_(width), height_(height), rule_(std::move(rule))
    {
    }
    // The frame's width in pixels.
    long
    width() const override
    {
        return width_;
    }
    // The frame's height in pixels.
    long
    height() const override
    {
        return height_;
    }
    // Fills `out` with `count` rows from `first_row`.
    void
    read_rows(long first_row, long count, float *out) override
    {
        for (long y = 0; y < count; ++y) {
            for (long x = 0; x < width_; ++x) {
                out[y * width_ + x] = rule_(x, first_row + y);
            }
        }
    }

private:
    long width_;
    long height_;
    std::function<float(long, long)> rule_;
};

// True when calling `f` throws std::invalid_argument.
template <typename F>
bool
refused(F f)
{
    try {
        f();
    } catch (const std::invalid_argument &) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

// For a frame whose y axis points `rotation` degrees east of north,
// mirrored or not, the turn chosen puts east on the picture's left and
// north at its top, as nearly as quarter turns allow; and it does so for
// every quarter and for 20 degrees either side of each.
void
test_orientation()
{
    const double pi = 3.14159265358979323846;
    for (int mirrored = 0; mirrored < 2; ++mirrored) {
        for (int quarter = 0; quarter < 4; ++quarter) {
            for (const double off : {0.0, 20.0, -20.0, 40.0}) {
                const double t = (90.0 * quarter + off) * pi / 180.0;
                // A step in y goes (east, north) = (sin t, cos t); a step
                // in x is a quarter turn from it, to the west unless the
                // frame is mirrored.
                const double east_y = std::sin(t);
                const double north_y = std::cos(t);
                const double east_x = (mirrored != 0 ? 1.0 : -1.0) *
                    std::cos(t);
                const double north_x = (mirrored != 0 ? -1.0 : 1.0) *
                    std::sin(t);
                const Orientation o = orientation_north_up(east_x, north_x,
                    east_y, north_y);
                const std::string label = "turn: quarter " +
                    std::to_string(quarter) + ", off " +
                    std::to_string(static_cast<int>(off)) +
                    (mirrored != 0 ? ", mirrored" : "");
                // 1 picture pixel to the right is the frame step (xx, xy),
                // and 1 down is (yx, yy).
                const double east_of_right = east_x * o.xx + east_y * o.xy;
                const double north_of_down = north_x * o.yx + north_y * o.yy;
                const double limit = -std::cos(45.0 * pi / 180.0) - 1e-9;
                test::check(east_of_right <= limit + 0.31,
                    label + ": right is west within 45 degrees");
                test::check(north_of_down <= limit + 0.31,
                    label + ": down is south within 45 degrees");
                test::check(std::abs(o.xx) + std::abs(o.xy) == 1 &&
                    std::abs(o.yx) + std::abs(o.yy) == 1 &&
                    std::abs(o.xx) + std::abs(o.yx) == 1,
                    label + ": a quarter turn or mirror, nothing else");
                if (off == 0.0) {
                    test::check(std::fabs(east_of_right + 1.0) < 1e-9 &&
                        std::fabs(north_of_down + 1.0) < 1e-9,
                        label + ": exactly west and south");
                }
            }
        }
    }
    // A frame turned half a turn gets the opposite turn.
    const Orientation a = orientation_north_up(-1.0, 0.0, 0.0, -1.0);
    const Orientation b = orientation_north_up(1.0, 0.0, 0.0, 1.0);
    test::check(a.xx == -b.xx && a.yy == -b.yy && a.xy == 0 && b.xy == 0,
        "turn: half a turn of the frame is half a turn of the picture");
}

// Every one of the 8 turns: the center cell shows at the picture's middle
// pixel, and frame to picture and picture to cell undo each other.
void
test_geometry()
{
    const int turns[8][4] = {{1, 0, 0, 1}, {-1, 0, 0, 1}, {1, 0, 0, -1},
        {-1, 0, 0, -1}, {0, 1, 1, 0}, {0, -1, 1, 0}, {0, 1, -1, 0},
        {0, -1, -1, 0}};
    for (const auto &t : turns) {
        for (const bool mosaic : {false, true}) {
            Orientation o;
            o.xx = t[0];
            o.xy = t[1];
            o.yx = t[2];
            o.yy = t[3];
            const Cutout_geometry g =
                cutout_geometry(1000.3, 700.8, 64, mosaic, o);
            const std::string label = std::string("geometry ") +
                (mosaic ? "mosaic" : "plain") + " turn " +
                std::to_string(t[0]) + std::to_string(t[1]) +
                std::to_string(t[2]) + std::to_string(t[3]);
            test::check_eq(g.step, mosaic ? 2 : 1, label + ": step");
            test::check_eq(g.center_cell_x, mosaic ? 500L : 1000L,
                label + ": center cell x");
            test::check_eq(g.center_cell_y, mosaic ? 350L : 701L,
                label + ": center cell y");
            long cx = 0;
            long cy = 0;
            g.to_cell(32, 32, cx, cy);
            test::check(cx == g.center_cell_x && cy == g.center_cell_y,
                label + ": the middle pixel shows the center cell");
            bool round_trip = true;
            for (int j = 0; j < 64; j += 7) {
                for (int i = 0; i < 64; i += 5) {
                    g.to_cell(i, j, cx, cy);
                    // The cell's center, in frame pixels.
                    const double fx = cx * g.step + (g.step - 1) / 2.0;
                    const double fy = cy * g.step + (g.step - 1) / 2.0;
                    double px = 0.0;
                    double py = 0.0;
                    g.to_picture(fx, fy, px, py);
                    round_trip = round_trip && std::fabs(px - i) < 1e-9 &&
                        std::fabs(py - j) < 1e-9;
                }
            }
            test::check(round_trip,
                label + ": frame to picture undoes picture to cell");
        }
    }
    const Cutout_geometry g = cutout_geometry(10.0, 10.0, 16, false, {});
    test::check(g.inside(0.0, 0.0) && g.inside(15.4, 15.4) &&
        g.inside(-0.5, 3.0), "inside: within half a pixel of a center");
    test::check(!g.inside(15.5, 3.0) && !g.inside(3.0, -0.6) &&
        !g.inside(16.0, 16.0), "inside: beyond the edge is out");
    test::check(refused([] {
        cutout_geometry(5.0, 5.0, 7, false, {});
    }), "a size under 8 is refused");
    test::check(refused([] {
        cutout_geometry(5.0, 5.0, 2049, false, {});
    }), "a size over 2048 is refused");
}

// On a plain frame a picture pixel is 1 frame pixel, at the place the
// geometry says, whichever way the picture is turned; and brightness runs
// from 2 noise units below the sky (black) to `stretch` above (white).
void
test_plain_picture()
{
    // The sky is 1000 with a spread the median distance of which is 10
    // (so the noise is 14.826), and 3 marked pixels.
    Rule_frame frame(400, 300, [](long x, long y) {
        if (x == 200 && y == 150) {
            return 5000.0f;         // far above white
        }
        if (x == 203 && y == 150) {
            return 100.0f;          // far below black
        }
        if (x == 200 && y == 155) {
            return 1000.0f;         // the sky itself
        }
        return (x + y) % 2 == 0 ? 990.0f : 1010.0f;
    });
    const Cutout_geometry g = cutout_geometry(200.0, 150.0, 32, false, {});
    const Cutout cut = cut_picture(frame, nullptr, g, 8.0);
    test::check_eq(cut.pixels.size(), std::size_t(32 * 32), "plain: size");
    test::check_eq(cut.covered, 1.0, "plain: all on the frame");
    test::check(std::fabs(cut.sky - 1000.0) <= 10.0, "plain: the sky");
    test::check(std::fabs(cut.noise - 14.826) < 0.01, "plain: the noise");
    const auto at = [&cut](int x, int y) {
        return static_cast<int>(cut.pixels[static_cast<std::size_t>(y) * 32 +
            x]);
    };
    test::check_eq(at(16, 16), 255, "plain: far above white is white");
    test::check_eq(at(19, 16), 0, "plain: far below black is black");
    // The sky is 2 units above black in a span of 10: 0.2 of the way,
    // whichever of 990 and 1010 the median fell on.
    const double black = cut.sky - 2.0 * cut.noise;
    const double span = 10.0 * cut.noise;
    test::check_eq(at(16, 21),
        static_cast<int>(std::lround(255.0 * (1000.0 - black) / span)),
        "plain: the sky's own gray");
    test::check(at(0, 0) != at(1, 0),
        "plain: neighbors of 990 and 1010 differ");

    // Turned half a turn, the picture is the same picture end for end,
    // about its middle pixel.
    Orientation half;
    half.xx = -1;
    half.yy = -1;
    const Cutout turned = cut_picture(frame, nullptr,
        cutout_geometry(200.0, 150.0, 32, false, half), 8.0);
    bool same = true;
    for (int y = 1; y < 32; ++y) {
        for (int x = 1; x < 32; ++x) {
            same = same && turned.pixels[static_cast<std::size_t>(y) * 32 +
                x] == cut.pixels[static_cast<std::size_t>(32 - y) * 32 +
                (32 - x)];
        }
    }
    test::check(same, "plain: half a turn shows the same pixels reversed");
    // A quarter turn exchanges rows and columns.
    Orientation quarter;
    quarter.xx = 0;
    quarter.xy = 1;
    quarter.yx = 1;
    quarter.yy = 0;
    const Cutout swapped = cut_picture(frame, nullptr,
        cutout_geometry(200.0, 150.0, 32, false, quarter), 8.0);
    test::check_eq(static_cast<int>(swapped.pixels[19 * 32 + 16]), 0,
        "plain: a quarter turn puts the pixel 3 to the right 3 below");

    test::check(refused([&] {
        cut_picture(frame, nullptr, g, 0.0);
    }), "a stretch of 0 is refused");
}

// On a color mosaic a picture pixel is the mean of a cell's 2 green
// pixels: the red and blue ones, far brighter here, do not show.
void
test_mosaic_picture()
{
    const auto layout = make_cfa_layout("RGGB", 0, 0, false, 200);
    test::check(layout.has_value(), "mosaic: the layout is made");
    if (!layout) {
        return;
    }
    // Greens hold 100 or 110 by cell, red 9000 and blue 5000; 1 cell has
    // greens of 300 and 500.
    Rule_frame frame(300, 200, [](long x, long y) {
        const bool red = x % 2 == 0 && y % 2 == 0;
        const bool blue = x % 2 == 1 && y % 2 == 1;
        if (red) {
            return 9000.0f;
        }
        if (blue) {
            return 5000.0f;
        }
        if (x / 2 == 80 && y / 2 == 50) {
            return x % 2 == 1 ? 300.0f : 500.0f;
        }
        return (x / 2 + y / 2) % 2 == 0 ? 100.0f : 110.0f;
    });
    const Cutout_geometry g =
        cutout_geometry(160.5, 100.5, 16, true, {});
    const Cutout cut = cut_picture(frame, &*layout, g, 10.0);
    test::check(cut.sky >= 100.0 && cut.sky <= 110.0,
        "mosaic: the sky is the greens', not the red or blue");
    test::check_eq(static_cast<int>(cut.pixels[8 * 16 + 8]), 255,
        "mosaic: the bright cell is at the middle");
    // Its neighbors are ordinary sky, so nothing of the 9000 leaked in.
    test::check(cut.pixels[8 * 16 + 7] < 200 && cut.pixels[7 * 16 + 8] < 200,
        "mosaic: its neighbors are sky");
    test::check_eq(g.center_cell_x, 80L, "mosaic: the center cell");
}

// A picture that hangs over the frame's corner is black where there is no
// frame, and says how much of it is on the frame.
void
test_off_frame()
{
    Rule_frame frame(100, 80, [](long x, long y) {
        return 500.0f + static_cast<float>((x * 3 + y * 5) % 40);
    });
    const Cutout cut = cut_picture(frame, nullptr,
        cutout_geometry(2.0, 3.0, 16, false, {}), 10.0);
    // The picture's first column shows frame x 2 - 8 = -6: columns 0 to 5
    // and rows 0 to 4 are off the frame.
    test::check_eq(static_cast<int>(cut.pixels[10 * 16 + 5]), 0,
        "off frame: left of the frame is black");
    test::check_eq(static_cast<int>(cut.pixels[4 * 16 + 10]), 0,
        "off frame: above the frame is black");
    test::check(cut.pixels[10 * 16 + 10] > 0, "off frame: the frame shows");
    test::check(std::fabs(cut.covered - (10.0 * 11.0) / 256.0) < 1e-12,
        "off frame: the share on the frame");
    const Cutout none = cut_picture(frame, nullptr,
        cutout_geometry(5000.0, 5000.0, 16, false, {}), 10.0);
    test::check_eq(none.covered, 0.0, "off frame: nothing on the frame");
    bool all_black = true;
    for (const unsigned char p : none.pixels) {
        all_black = all_black && p == 0;
    }
    test::check(all_black, "off frame: all black");
}

}  // namespace

// Runs the tests of orientation, geometry and the pictures themselves.
int
main()
{
    test_orientation();
    test_geometry();
    test_plain_picture();
    test_mosaic_picture();
    test_off_frame();
    return test::test_result();
}
