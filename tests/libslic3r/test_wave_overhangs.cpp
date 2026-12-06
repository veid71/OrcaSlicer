#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cstddef>
#include <tuple>
#include <vector>

#include "libslic3r/ExPolygon.hpp"
#include "libslic3r/ExtrusionEntity.hpp"
#include "libslic3r/Flow.hpp"
#include "libslic3r/Polygon.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/WaveOverhangs/WaveOverhangs.hpp"
#include "libslic3r/libslic3r.h"

using namespace Slic3r;

namespace {

Polygon rectangle(double x0, double y0, double x1, double y1)
{
    return Polygon({ Point::new_scale(x0, y0), Point::new_scale(x1, y0), Point::new_scale(x1, y1), Point::new_scale(x0, y1) });
}

// Wave overhangs of `area` over `lower`: 2 perimeters, no extra shells, 0.1 mm perimeter
// overlap, 0.7 mm minimum wave width, 0.4 mm wave lines, waves used instead of bridges.
std::vector<ExtrusionPaths> generate_waves(const ExPolygons &area, const Polygons &lower, WaveOverhangPattern pattern, double line_spacing)
{
    const Flow flow(0.45f, 0.2f, 0.4f);
    return std::get<0>(WaveOverhangs::generate(area, lower, 2, 0, 0.1, 0.7, pattern, line_spacing, 0.4, flow, scale_(0.0125), 0, 0.01, true));
}

size_t path_count(const std::vector<ExtrusionPaths> &regions)
{
    size_t count = 0;
    for (const ExtrusionPaths &region : regions)
        count += region.size();
    return count;
}

} // namespace

TEST_CASE("Wave overhangs cover a plate with a grid of holes over air", "[WaveOverhangs]")
{
    // A 10 x 10 grid of 1 mm holes at a 1.5 mm pitch leaves 0.5 mm webs, narrower than the
    // 0.7 mm minimum wave width, so every web is a narrow split candidate. Supported only
    // along a 0.8 mm rim on every side.
    const WaveOverhangPattern pattern = GENERATE(WaveOverhangPattern::Monotonic, WaveOverhangPattern::ZigZag, WaveOverhangPattern::Smart);
    const int    holes_per_side = 10;
    const double pitch          = 1.5;
    const double hole           = 1.;
    const double width          = holes_per_side * pitch + 2.;

    ExPolygon plate(rectangle(-4., -4., width + 4., width + 4.));
    for (int i = 0; i < holes_per_side; ++i)
        for (int j = 0; j < holes_per_side; ++j) {
            Polygon h = rectangle(1. + i * pitch, 1. + j * pitch, 1. + i * pitch + hole, 1. + j * pitch + hole);
            h.reverse();
            plate.holes.emplace_back(std::move(h));
        }
    const Polygons lower{ rectangle(-5., -5., width + 5., 0.8), rectangle(-5., -5., 0.8, width + 5.),
                          rectangle(width - 0.8, -5., width + 5., width + 5.), rectangle(-5., width - 0.8, width + 5., width + 5.) };

    const std::vector<ExtrusionPaths> regions = generate_waves({ plate }, lower, pattern, 0.35);
    REQUIRE(regions.size() == 1);
    CHECK(path_count(regions) > 0);
    for (const ExtrusionPath &path : regions.front())
        CHECK(path.wave_overhang);
}

TEST_CASE("Zig-zag waves join thousands of fronts into one path", "[WaveOverhangs]")
{
    // A 150 mm strip anchored at one end at a 0.02 mm line spacing makes 150 / 0.02 = 7500
    // fronts, each within connector reach of the next, so they join into a single path.
    // Joining them used to recurse once per front.
    const ExPolygon strip(rectangle(-6., 0., 150., 10.));
    const Polygons  lower{ rectangle(-10., -10., 0., 20.) };

    const std::vector<ExtrusionPaths> regions = generate_waves({ strip }, lower, WaveOverhangPattern::ZigZag, 0.02);
    REQUIRE(regions.size() == 1);
    REQUIRE(regions.front().size() == 1);
    CHECK(regions.front().front().polyline.size() > 7000);
}

TEST_CASE("Wave overhangs with extra shells still cover the overhang", "[WaveOverhangs]")
{
    // With extra shells the wave cover is the overhang shrunk inward, while the seeds lie on the overhang's supported
    // edge outside it. Clipping the seeds against the shrunk cover used to leave none, and so no waves and no shells.
    const ExPolygon strip(rectangle(-6., 0., 30., 10.));
    const Polygons  lower{ rectangle(-10., -10., 0., 20.) };
    const Flow      flow(0.45f, 0.2f, 0.4f);
    const int       shells = GENERATE(0, 1, 2);
    const auto      regions = std::get<0>(WaveOverhangs::generate({ strip }, lower, 2, shells, 0.1, 0.7, WaveOverhangPattern::Smart, 0.35, 0.4,
                                                                    flow, scale_(0.0125), 0, 0.01, true));
    CAPTURE(shells);
    CHECK(path_count(regions) > 0);
}
