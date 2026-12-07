#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "libslic3r/PrintLogStats.hpp"

#include <nlohmann/json.hpp>

#include <string>
#include <utility>
#include <vector>

using namespace Slic3r;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using nlohmann::json;

namespace {

// A print the printer completed: sliced with `printer`, estimated at `estimate` s, printing for `real` s.
json logged_print(const std::string &printer, double estimate, double real, const std::string &result = "success",
                  const std::string &end_state = "complete")
{
    return json{{"printer", printer}, {"print_time_s", estimate}, {"printing_s", real}, {"result", result}, {"end_state", end_state}};
}

} // namespace

TEST_CASE("No time correction is fitted to fewer than three prints", "[PrintLogStats]")
{
    const std::vector<std::pair<double, double>> two{{3600., 3960.}, {7200., 7920.}};
    CHECK_FALSE(fit_print_time_correction(two).valid());
    CHECK_FALSE(fit_print_time_correction({}).valid());
}

TEST_CASE("Prints on a line give that line as the time correction", "[PrintLogStats]")
{
    // real = 1.1 * estimate + 300
    std::vector<std::pair<double, double>> pts;
    for (double estimate : {1800., 3600., 7200., 14400.})
        pts.emplace_back(estimate, 1.1 * estimate + 300.);
    const PrintTimeCorrection fit = fit_print_time_correction(pts);
    REQUIRE(fit.valid());
    CHECK(fit.prints == 4);
    CHECK_THAT(fit.a, WithinRel(1.1, 1e-9));
    CHECK_THAT(fit.b, WithinAbs(300., 1e-6));
    CHECK_THAT(fit.corrected(10000.), WithinAbs(11300., 1e-6));
    // At the average estimate of 6750 s the prints take 1.1 * 6750 + 300 = 7725 s.
    CHECK_THAT(fit.typical_change, WithinRel(7725. / 6750. - 1., 1e-9));
}

TEST_CASE("The time correction slope is clamped and its offset kept non-negative", "[PrintLogStats]")
{
    // real = 0.3 * estimate + 3000: the slope is raised to 0.5, and the offset refitted to the mean of real - 0.5 * estimate.
    const std::vector<std::pair<double, double>> shallow{{2000., 3600.}, {4000., 4200.}, {6000., 4800.}};
    const PrintTimeCorrection                    fit = fit_print_time_correction(shallow);
    REQUIRE(fit.valid());
    CHECK_THAT(fit.a, WithinAbs(0.5, 1e-9));
    CHECK_THAT(fit.b, WithinAbs((2600. + 2200. + 1800.) / 3., 1e-6));

    // real = 2.2 * estimate - 400: the slope is lowered to 2, which would need a negative offset, so the line goes
    // through the origin instead, with the slope sum(estimate * real) / sum(estimate^2).
    const std::vector<std::pair<double, double>> steep{{1000., 1800.}, {1500., 2900.}, {2000., 4000.}};
    const PrintTimeCorrection                    through_origin = fit_print_time_correction(steep);
    REQUIRE(through_origin.valid());
    CHECK(through_origin.b == 0.);
    CHECK_THAT(through_origin.a, WithinRel(14.15 / 7.25, 1e-9));
}

TEST_CASE("Prints far off the others are left out of the time correction", "[PrintLogStats]")
{
    std::vector<std::pair<double, double>> pts;
    for (double estimate : {3600., 5400., 7200., 10800., 14400.})
        pts.emplace_back(estimate, 1.1 * estimate);
    // Paused overnight: three times the estimate.
    pts.emplace_back(7200., 21600.);
    // Within twice the estimate, but far off the line the other prints make.
    pts.emplace_back(9000., 17100.);

    const PrintTimeCorrection fit = fit_print_time_correction(pts);
    REQUIRE(fit.valid());
    CHECK(fit.prints == 5);
    CHECK_THAT(fit.a, WithinRel(1.1, 1e-6));
    CHECK_THAT(fit.b, WithinAbs(0., 1e-3));
}

TEST_CASE("A time correction that does not predict the prints is not used", "[PrintLogStats]")
{
    // Same estimate, real times scattered by up to 45%.
    const std::vector<std::pair<double, double>> scattered{{3600., 2400.}, {3600., 5000.}, {3600., 3100.}, {3600., 4600.}};
    CHECK_FALSE(fit_print_time_correction(scattered).valid());
}

TEST_CASE("The log's time correction uses the printer's successful completed prints only", "[PrintLogStats]")
{
    json log = json::array();
    log.push_back(logged_print("X-Max 3", 3600., 3960.));
    log.push_back(logged_print("X-Max 3", 7200., 7920.));
    // Two prints: not enough.
    CHECK_FALSE(print_time_correction(log, "X-Max 3").valid());

    log.push_back(logged_print("X-Max 3", 5000., 2600., "adhesion", "complete"));
    log.push_back(logged_print("X-Max 3", 5000., 2600., "success", "cancelled"));
    log.push_back(logged_print("Other printer", 5000., 9000.));
    log.push_back(json{{"printer", "X-Max 3"}, {"result", "success"}, {"print_time_s", 5000.}}); // no real time
    log.push_back("not an entry");
    CHECK_FALSE(print_time_correction(log, "X-Max 3").valid());

    // An entry without printing_s falls back to the whole job's duration.
    log.push_back(json{{"printer", "X-Max 3"}, {"result", "success"}, {"print_time_s", 10800.}, {"duration_s", 11880.}});
    const PrintTimeCorrection fit = print_time_correction(log, "X-Max 3");
    REQUIRE(fit.valid());
    CHECK(fit.prints == 3);
    CHECK_THAT(fit.a, WithinRel(1.1, 1e-9));
    CHECK_THAT(fit.typical_change, WithinRel(0.1, 1e-9));
    CHECK_FALSE(print_time_correction(log, "Unknown printer").valid());
}
