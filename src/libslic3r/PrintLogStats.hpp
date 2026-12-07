#pragma once

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace Slic3r {

// Statistics worked out from the print result log (print_log.json, written by the GUI's print log): an array of
// entries, each an object. The keys read here, all optional:
//   "time"        when the result was logged, seconds since the epoch
//   "result"      "success" or the id of a kind of failure
//   "end_state"   how the printer ended the print: "complete", "error" or "cancelled"
//   "printer"     the printer preset the print was sliced with; "process" its process preset; "filament" its
//                 filament presets (an array)
//   "print_time_s" the slicer's estimated print time; "printing_s" the time the printer spent printing, and
//                 "duration_s" the whole job including pauses, both as the printer reported them
//   "weight_g"    the filament weight of the slice

// A correction of the slicer's print time estimate learned from finished prints: real = a * estimate + b.
struct PrintTimeCorrection
{
    // The number of prints the correction was fitted to, 0 when there is no correction.
    size_t prints{0};
    // The number of prints it could be fitted to (print_time_correction() only): with at least
    // kMinPrintsForTimeCorrection of them and no correction, the prints vary too much to correct.
    size_t usable{0};
    double a{1.};
    double b{0.};
    // How much longer (positive) or shorter the prints took than estimated, as a fraction, at their average
    // estimate: 0.07 for 7% longer.
    double typical_change{0.};

    bool   valid() const { return prints > 0; }
    double corrected(double estimate_s) const { return valid() ? a * estimate_s + b : estimate_s; }
};

// The fewest prints a correction is fitted to.
constexpr size_t kMinPrintsForTimeCorrection = 3;

// Fits real = a * estimate + b by least squares to (estimate, real) pairs in seconds, with a clamped to [0.5, 2] and
// b >= 0. Pairs whose real time is not between half and twice the estimate are outliers (a print paused overnight, a
// wrong match) and are left out, as are pairs whose residual after a first fit is far off the others. Returns no
// correction (valid() false) with fewer than kMinPrintsForTimeCorrection pairs left or when the fit is poor.
PrintTimeCorrection fit_print_time_correction(const std::vector<std::pair<double, double>> &estimate_real);

// The time a logged print really took printing: "printing_s", or "duration_s" for an entry without it; 0 if neither.
double print_log_real_time(const nlohmann::json &entry);

// The correction for the prints of `printer_preset` in `log`: successful prints the printer completed that record
// both the estimate and the real time.
PrintTimeCorrection print_time_correction(const nlohmann::json &log, const std::string &printer_preset);

// How many of a group of logged prints there were and how many printed fine.
struct PrintLogCount
{
    size_t prints{0};
    size_t successes{0};

    double success_rate() const { return prints > 0 ? double(successes) / double(prints) : 0.; }
};

// What the print log adds up to. Entries without a "result" are not prints and are left out.
struct PrintLogSummary
{
    PrintLogCount total;
    // By preset name, most printed first (then by name). A print with several filaments counts once for each preset.
    std::vector<std::pair<std::string, PrintLogCount>> by_filament;
    std::vector<std::pair<std::string, PrintLogCount>> by_process;
    // The ids of the most common kinds of failure with their counts, most common first.
    std::vector<std::pair<std::string, size_t>> failure_reasons;
    // The sliced filament weight of the logged prints, failed ones included, by the month ("2026-12", local time) they
    // were logged in, oldest first. Only prints linked to a slice record a weight.
    std::vector<std::pair<std::string, double>> filament_g_by_month;
    // The print time correction of each printer preset with logged prints, by name.
    std::vector<std::pair<std::string, PrintTimeCorrection>> time_corrections;
};

PrintLogSummary summarize_print_log(const nlohmann::json &log, size_t max_failure_reasons = 5);

} // namespace Slic3r
