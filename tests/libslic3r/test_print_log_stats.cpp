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

TEST_CASE("The print log summary counts prints, success rates, failures and filament per month", "[PrintLogStats]")
{
    // Noon UTC mid-month, so the month is the same in every time zone.
    const double oct15 = 1792065600.; // 2026-10-15
    const double nov15 = 1794744000.; // 2026-11-15
    const double nov20 = 1795176000.; // 2026-11-20

    json log = json::array();
    log.push_back(json{{"time", oct15}, {"result", "success"}, {"process", "0.20mm Standard"}, {"filament", {"PLA", "PLA"}}, {"weight_g", 100.}});
    log.push_back(json{{"time", nov15}, {"result", "warping"}, {"process", "0.20mm Standard"}, {"filament", {"ABS"}}, {"weight_g", 50.}});
    log.push_back(json{{"time", nov20}, {"result", "warping"}, {"process", "0.12mm Fine"}, {"filament", {"ABS", "PLA"}}, {"weight_g", 25.5}});
    log.push_back(json{{"time", nov20}, {"result", "adhesion"}});
    log.push_back(json{{"time", nov20}, {"result", "success"}, {"file", "cube.gcode"}});
    log.push_back(json{{"time", nov20}, {"notes", "no result: not a print"}});
    log.push_back(42);

    const PrintLogSummary summary = summarize_print_log(log);
    CHECK(summary.total.prints == 5);
    CHECK(summary.total.successes == 2);
    CHECK_THAT(summary.total.success_rate(), WithinAbs(0.4, 1e-12));

    // ABS and PLA are both in 2 prints; equal counts are sorted by name. The print with PLA twice counts once.
    REQUIRE(summary.by_filament.size() == 2);
    CHECK(summary.by_filament[0].first == "ABS");
    CHECK(summary.by_filament[0].second.prints == 2);
    CHECK(summary.by_filament[0].second.successes == 0);
    CHECK(summary.by_filament[1].first == "PLA");
    CHECK(summary.by_filament[1].second.prints == 2);
    CHECK(summary.by_filament[1].second.successes == 1);

    REQUIRE(summary.by_process.size() == 2);
    CHECK(summary.by_process[0].first == "0.20mm Standard");
    CHECK(summary.by_process[0].second.prints == 2);
    CHECK(summary.by_process[0].second.successes == 1);
    CHECK(summary.by_process[1].first == "0.12mm Fine");

    REQUIRE(summary.failure_reasons.size() == 2);
    CHECK(summary.failure_reasons[0] == std::make_pair(std::string("warping"), size_t(2)));
    CHECK(summary.failure_reasons[1] == std::make_pair(std::string("adhesion"), size_t(1)));

    REQUIRE(summary.filament_g_by_month.size() == 2);
    CHECK(summary.filament_g_by_month[0].first == "2026-10");
    CHECK_THAT(summary.filament_g_by_month[0].second, WithinAbs(100., 1e-9));
    CHECK(summary.filament_g_by_month[1].first == "2026-11");
    CHECK_THAT(summary.filament_g_by_month[1].second, WithinAbs(75.5, 1e-9));

    CHECK(summary.time_corrections.empty());
}

TEST_CASE("The print log summary keeps the most common failure reasons only", "[PrintLogStats]")
{
    json log = json::array();
    const std::vector<std::pair<std::string, int>> failures{{"other", 1},       {"warping", 4}, {"stringing", 2},
                                                            {"adhesion", 3},    {"layer_shift", 5}, {"supports", 6}};
    for (const auto &[reason, times] : failures)
        for (int i = 0; i < times; ++i)
            log.push_back(json{{"result", reason}});

    const PrintLogSummary summary = summarize_print_log(log);
    CHECK(summary.total.prints == 21);
    REQUIRE(summary.failure_reasons.size() == 5);
    CHECK(summary.failure_reasons.front().first == "supports");
    CHECK(summary.failure_reasons.back().first == "stringing");
    CHECK(summarize_print_log(log, 2).failure_reasons.size() == 2);
}

TEST_CASE("The print log summary has the time correction of each printer preset", "[PrintLogStats]")
{
    json log = json::array();
    for (double estimate : {3600., 7200., 10800.})
        log.push_back(logged_print("X-Max 3", estimate, 1.07 * estimate));
    log.push_back(logged_print("Q1 Pro", 3600., 3700.));

    const PrintLogSummary summary = summarize_print_log(log);
    REQUIRE(summary.time_corrections.size() == 2);
    CHECK(summary.time_corrections[0].first == "Q1 Pro");
    CHECK_FALSE(summary.time_corrections[0].second.valid());
    CHECK(summary.time_corrections[0].second.usable == 1);
    CHECK(summary.time_corrections[1].first == "X-Max 3");
    REQUIRE(summary.time_corrections[1].second.valid());
    CHECK_THAT(summary.time_corrections[1].second.typical_change, WithinRel(0.07, 1e-9));
}
