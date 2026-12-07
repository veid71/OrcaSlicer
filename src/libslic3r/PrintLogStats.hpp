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

} // namespace Slic3r
