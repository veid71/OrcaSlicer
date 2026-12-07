#include "PrintLogStats.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace Slic3r {

namespace {

using nlohmann::json;

// The fewest and most times an estimate a real print time may be before the print is taken for an outlier.
constexpr double kMinRatio = 0.5;
constexpr double kMaxRatio = 2.;
// The fit is poor, and not used, when its predictions are off by more than this fraction of the real time (RMS).
constexpr double kMaxRelativeError = 0.15;

double number_of(const json &entry, const char *key)
{
    const auto it = entry.find(key);
    return it != entry.end() && it->is_number() ? it->get<double>() : 0.;
}

std::string string_of(const json &entry, const char *key)
{
    const auto it = entry.find(key);
    return it != entry.end() && it->is_string() ? it->get<std::string>() : std::string();
}

struct Line
{
    double a;
    double b;
};

Line least_squares(const std::vector<std::pair<double, double>> &pts)
{
    const double n  = double(pts.size());
    double       mx = 0., my = 0.;
    for (const auto &[x, y] : pts) {
        mx += x;
        my += y;
    }
    mx /= n;
    my /= n;
    double sxx = 0., sxy = 0., sxx0 = 0., sxy0 = 0.;
    for (const auto &[x, y] : pts) {
        sxx += (x - mx) * (x - mx);
        sxy += (x - mx) * (y - my);
        sxx0 += x * x;
        sxy0 += x * y;
    }
    // Prints of (nearly) the same estimate say nothing about the slope: scale them instead.
    double a = sxx > 1e-6 * mx * mx * n ? sxy / sxx : my / mx;
    a        = std::clamp(a, kMinRatio, kMaxRatio);
    double b = my - a * mx;
    if (b < 0.) {
        // A negative offset would make a short print take no time: fit through the origin instead.
        b = 0.;
        a = std::clamp(sxy0 / sxx0, kMinRatio, kMaxRatio);
    }
    return {a, b};
}

} // namespace

PrintTimeCorrection fit_print_time_correction(const std::vector<std::pair<double, double>> &estimate_real)
{
    std::vector<std::pair<double, double>> pts;
    for (const auto &[x, y] : estimate_real)
        if (std::isfinite(x) && std::isfinite(y) && x > 0. && y > 0. && y >= kMinRatio * x && y <= kMaxRatio * x)
            pts.emplace_back(x, y);
    if (pts.size() < kMinPrintsForTimeCorrection)
        return {};

    Line line = least_squares(pts);

    // Leave out prints much further off the line than the others, then fit again.
    std::vector<double> residuals;
    for (const auto &[x, y] : pts)
        residuals.push_back(std::abs(y - (line.a * x + line.b)));
    std::vector<double> sorted = residuals;
    std::nth_element(sorted.begin(), sorted.begin() + sorted.size() / 2, sorted.end());
    const double median = sorted[sorted.size() / 2];
    std::vector<std::pair<double, double>> kept;
    for (size_t i = 0; i < pts.size(); ++i)
        if (residuals[i] <= std::max(3. * median, 0.05 * pts[i].second))
            kept.push_back(pts[i]);
    if (kept.size() < pts.size()) {
        if (kept.size() < kMinPrintsForTimeCorrection)
            return {};
        pts  = std::move(kept);
        line = least_squares(pts);
    }

    double sq = 0., mx = 0.;
    for (const auto &[x, y] : pts) {
        const double rel = (y - (line.a * x + line.b)) / y;
        sq += rel * rel;
        mx += x;
    }
    if (std::sqrt(sq / double(pts.size())) > kMaxRelativeError)
        return {};
    mx /= double(pts.size());

    PrintTimeCorrection out;
    out.prints         = pts.size();
    out.a              = line.a;
    out.b              = line.b;
    out.typical_change = (line.a * mx + line.b) / mx - 1.;
    return out;
}

double print_log_real_time(const json &entry)
{
    if (!entry.is_object())
        return 0.;
    const double printing = number_of(entry, "printing_s");
    return printing > 0. ? printing : number_of(entry, "duration_s");
}

PrintTimeCorrection print_time_correction(const json &log, const std::string &printer_preset)
{
    std::vector<std::pair<double, double>> pts;
    if (!log.is_array())
        return {};
    for (const json &entry : log) {
        if (!entry.is_object() || string_of(entry, "result") != "success" || string_of(entry, "printer") != printer_preset)
            continue;
        // An entry logged by hand from the preview has no end state; one the printer reported must have completed.
        if (entry.contains("end_state") && string_of(entry, "end_state") != "complete")
            continue;
        const double estimate = number_of(entry, "print_time_s");
        const double real     = print_log_real_time(entry);
        if (estimate > 0. && real > 0.)
            pts.emplace_back(estimate, real);
    }
    return fit_print_time_correction(pts);
}

} // namespace Slic3r
