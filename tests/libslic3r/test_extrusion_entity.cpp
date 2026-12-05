#include <catch2/catch_test_macros.hpp>

#include "libslic3r/ExtrusionEntity.hpp"
#include "libslic3r/Point.hpp"
#include "libslic3r/Polyline.hpp"
#include "libslic3r/libslic3r.h"

#include <algorithm>

using namespace Slic3r;

// The seam splits the path it lands on in two, which both still are the path G-code reads the wave overhang wall
// speeds and the brick layer lift from.
TEST_CASE("Splitting a loop at a point keeps the flags of the path it splits", "[ExtrusionEntity]")
{
    const coord_t side = scaled<coord_t>(10.);
    ExtrusionPath flagged(erPerimeter, 0.05, 0.45f, 0.2f);
    flagged.polyline                      = Polyline3(Polyline{ Point(0, 0), Point(side, 0), Point(side, side) });
    flagged.wave_overhang_perimeter       = true;
    flagged.wave_overhang_floor_perimeter = true;
    flagged.wave_overhang_floor_distance  = 2;
    flagged.z_offset                      = 0.5f;
    ExtrusionPath plain(erPerimeter, 0.05, 0.45f, 0.2f);
    plain.polyline = Polyline3(Polyline{ Point(side, side), Point(0, side), Point(0, 0) });

    ExtrusionLoop loop(ExtrusionPaths{ flagged, plain });
    // Halfway along the first side, inside the flagged path.
    loop.split_at(Point(side / 2, 0), false);

    REQUIRE(loop.paths.size() == 3);
    const auto halves = std::count_if(loop.paths.begin(), loop.paths.end(), [](const ExtrusionPath &path) {
        return path.wave_overhang_perimeter && path.wave_overhang_floor_perimeter && path.wave_overhang_floor_distance == 2 &&
               path.z_offset == 0.5f;
    });
    CHECK(halves == 2);
}
