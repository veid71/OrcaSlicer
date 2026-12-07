#pragma once

// Opening a project made for another printer while keeping the current printer, process and filament presets:
// the project's models, plates, object and part settings and painting are brought in, and whatever in them only
// fits the other printer is dropped. These are the rules; the GUI applies them while it loads the 3MF.

#include <cstddef>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "Point.hpp"

namespace Slic3r {

class DynamicPrintConfig;
class Model;
namespace CustomGCode { struct Info; }

// The printer a project was made for, or the one selected now.
struct ProjectPrinter
{
    // Printer preset name (printer_settings_id).
    std::string         name;
    // The system preset the selected preset inherits from; empty for a project's printer or a system preset.
    std::string         parent_name;
    // printer_model of the preset.
    std::string         model;
    std::vector<double> nozzle_diameters;
};

// Whether a project made for `file` opens on `current` as it always did, without offering to keep the current printer:
// the same preset, the preset the current one inherits from, or the same printer model with the same nozzles.
// A project that names no printer counts as the same printer.
bool is_same_project_printer(const ProjectPrinter& file, const ProjectPrinter& current);

// Keys of an object, part or height-range config that do not apply to the current printer: keys this build does not
// know, keys that are not object or part settings, filament numbers above `filament_count`, values outside the
// option's range, layer heights outside the current printer's layer height limits, and per-extruder lists whose
// length does not match the current presets. `current` is the full config of the current presets.
std::vector<std::string> keep_printer_dropped_object_keys(const DynamicPrintConfig& config, const DynamicPrintConfig& current,
                                                          size_t filament_count);

// Keys of a plate config that do not apply to the current printer: the bed type and the filament-to-nozzle maps, which
// belong to the project's printer, keys this build does not know, and print sequences naming a filament above
// `filament_count`.
std::vector<std::string> keep_printer_dropped_plate_keys(const DynamicPrintConfig& config, size_t filament_count);

// Removes the custom G-code of every height (its text was written for the project's printer) and the color and tool
// changes to a filament above `filament_count`. Returns how many were removed.
size_t keep_printer_drop_custom_gcodes(CustomGCode::Info& info, size_t filament_count);

// Removes keep_printer_dropped_object_keys() from every object, part and height range of `model`. Returns, per object
// name, the keys removed from it or its parts, each key once.
std::map<std::string, std::vector<std::string>> keep_printer_sanitize_model(Model& model, const DynamicPrintConfig& current,
                                                                            size_t filament_count);

// The filament count after opening: the current slots stay as they are (the project's filament N prints with the
// current filament N), and the list grows to the project's filament count or the highest filament its objects use,
// up to `max_count`.
size_t keep_printer_filament_count(size_t current_count, size_t file_count, size_t highest_used, size_t max_count);

// The plates of a project laid out in the plater: plate i is in row i / cols and column i % cols.
struct PlateGrid
{
    double stride_x{0};
    double stride_y{0};
    // Centre of the bed of plate 0.
    Vec2d  bed_center{Vec2d::Zero()};
    int    cols{1};
    int    count{1};
};

// The plate of `from` whose bed centre is nearest to `point`.
int keep_printer_plate_of(const Vec2d& point, const PlateGrid& from);

// The translation that moves `point`, lying on a plate of `from`, to the same place relative to the bed centre of the
// same plate of `to`: an object keeps its plate and its place around the bed centre when the bed size changes.
Vec2d keep_printer_plate_translation(const Vec2d& point, const PlateGrid& from, const PlateGrid& to);

} // namespace Slic3r
