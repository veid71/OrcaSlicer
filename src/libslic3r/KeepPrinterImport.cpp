#include "KeepPrinterImport.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

#include <boost/algorithm/string/predicate.hpp>

#include "Config.hpp"
#include "CustomGCode.hpp"
#include "libslic3r.h"
#include "Model.hpp"
#include "ParameterUtils.hpp"
#include "PrintConfig.hpp"
#include "Slicing.hpp"

namespace Slic3r {

namespace {

bool same_nozzles(const std::vector<double>& lhs, const std::vector<double>& rhs)
{
    // A project that does not say which nozzles it was made for does not tell the printers apart.
    if (lhs.empty() || rhs.empty())
        return true;
    if (lhs.size() != rhs.size())
        return false;
    for (size_t i = 0; i < lhs.size(); ++i)
        if (std::abs(lhs[i] - rhs[i]) > 1e-6)
            return false;
    return true;
}

// The values of a numeric option, nil entries left out.
std::vector<double> numeric_values(const ConfigOption* opt)
{
    std::vector<double> out;
    if (opt == nullptr)
        return out;
    switch (opt->type()) {
    case coInt: out.push_back(opt->getInt()); break;
    case coFloat:
    case coPercent: out.push_back(opt->getFloat()); break;
    case coInts:
        if (const auto* ints = dynamic_cast<const ConfigOptionVector<int>*>(opt))
            for (size_t i = 0; i < ints->values.size(); ++i)
                if (!ints->is_nil(i))
                    out.push_back(ints->values[i]);
        break;
    case coFloats:
    case coPercents:
        if (const auto* floats = dynamic_cast<const ConfigOptionVector<double>*>(opt))
            for (size_t i = 0; i < floats->values.size(); ++i)
                if (!floats->is_nil(i))
                    out.push_back(floats->values[i]);
        break;
    default: break;
    }
    return out;
}

// Options whose value is a filament number, 0 meaning the object's own filament.
bool is_filament_number(const std::string& key)
{
    return key == "extruder" || key == "support_filament" || key == "support_interface_filament" || key == "wipe_tower_filament" ||
           boost::algorithm::ends_with(key, "_filament_id");
}

bool is_object_or_part_option(const std::string& key)
{
    // The options the object list offers on an object or a part (SettingsFactory::get_fff_options), and the part's filament.
    static const PrintObjectConfig object_config;
    static const PrintRegionConfig region_config;
    return key == "extruder" || object_config.has(key) || region_config.has(key);
}

bool outside_layer_height_limits(double layer_height, const DynamicPrintConfig& current)
{
    const std::vector<double> mins = numeric_values(current.option("min_layer_height"));
    const std::vector<double> maxs = numeric_values(current.option("max_layer_height"));
    // A printer may set a limit per extruder: a height any of them can print is kept.
    double lowest  = std::numeric_limits<double>::max();
    double highest = 0.;
    for (double v : mins)
        if (v > 0.)
            lowest = std::min(lowest, v);
    for (double v : maxs)
        highest = std::max(highest, v);
    if (lowest != std::numeric_limits<double>::max() && layer_height < lowest - EPSILON)
        return true;
    // A maximum of 0 means no limit.
    return highest > 0. && layer_height > highest + EPSILON;
}

} // namespace

bool is_same_project_printer(const ProjectPrinter& file, const ProjectPrinter& current)
{
    if (file.name.empty() && file.model.empty())
        return true;
    if (!file.name.empty() && (file.name == current.name || file.name == current.parent_name))
        return true;
    return !file.model.empty() && file.model == current.model && same_nozzles(file.nozzle_diameters, current.nozzle_diameters);
}

std::vector<std::string> keep_printer_dropped_object_keys(const DynamicPrintConfig& config, const DynamicPrintConfig& current,
                                                          size_t filament_count)
{
    std::vector<std::string> dropped;
    for (const std::string& key : config.keys()) {
        const ConfigOptionDef* def = print_config_def.get(key);
        const ConfigOption*    opt = config.option(key);
        if (def == nullptr || opt == nullptr || !is_object_or_part_option(key)) {
            dropped.push_back(key);
            continue;
        }
        const std::vector<double> values = numeric_values(opt);
        if (is_filament_number(key)) {
            if (std::any_of(values.begin(), values.end(), [filament_count](double v) { return v > double(filament_count); }))
                dropped.push_back(key);
            continue;
        }
        if (std::any_of(values.begin(), values.end(), [def](double v) { return v < double(def->min) || v > double(def->max); })) {
            dropped.push_back(key);
            continue;
        }
        if (key == "layer_height" && !values.empty() && outside_layer_height_limits(values.front(), current)) {
            dropped.push_back(key);
            continue;
        }
        // A list with one value per extruder variant of the project's printer does not fit a printer with a different number.
        if (opt->is_vector()) {
            const auto* current_opt = dynamic_cast<const ConfigOptionVectorBase*>(current.option(key));
            if (current_opt != nullptr && current_opt->size() != static_cast<const ConfigOptionVectorBase*>(opt)->size())
                dropped.push_back(key);
        }
    }
    return dropped;
}

std::vector<std::string> keep_printer_dropped_plate_keys(const DynamicPrintConfig& config, size_t filament_count)
{
    // These belong to the project's printer: its bed and how its filaments were assigned to its nozzles.
    static const std::set<std::string> printer_keys{"curr_bed_type",       "filament_map",           "filament_map_mode",
                                                    "filament_nozzle_map", "filament_volume_map",    "imex_head_filament_map",
                                                    "imex_parallel_mode",  "enable_filament_dynamic_map"};
    auto above_count = [filament_count](int filament) { return filament > int(filament_count); };

    std::vector<std::string> dropped;
    for (const std::string& key : config.keys())
        if (printer_keys.count(key) > 0 || !print_config_def.has(key))
            dropped.push_back(key);

    if (const auto* first = config.option<ConfigOptionInts>("first_layer_print_sequence");
        first != nullptr && std::any_of(first->values.begin(), first->values.end(), above_count))
        dropped.push_back("first_layer_print_sequence");

    const auto* other      = config.option<ConfigOptionInts>("other_layers_print_sequence");
    const auto* other_nums = config.option<ConfigOptionInt>("other_layers_print_sequence_nums");
    if (other != nullptr && other_nums != nullptr) {
        bool invalid = false;
        for (const LayerPrintSequence& range : get_other_layers_print_sequence(other_nums->value, other->values))
            invalid = invalid || std::any_of(range.second.begin(), range.second.end(), above_count);
        if (invalid) {
            // The two keys describe one list.
            dropped.push_back("other_layers_print_sequence");
            dropped.push_back("other_layers_print_sequence_nums");
        }
    }
    std::sort(dropped.begin(), dropped.end());
    dropped.erase(std::unique(dropped.begin(), dropped.end()), dropped.end());
    return dropped;
}

size_t keep_printer_drop_custom_gcodes(CustomGCode::Info& info, size_t filament_count)
{
    const size_t before = info.gcodes.size();
    info.gcodes.erase(std::remove_if(info.gcodes.begin(), info.gcodes.end(),
                                     [filament_count](const CustomGCode::Item& item) {
                                         if (item.type == CustomGCode::Custom)
                                             return true;
                                         return (item.type == CustomGCode::ColorChange || item.type == CustomGCode::ToolChange) &&
                                                item.extruder > int(filament_count);
                                     }),
                      info.gcodes.end());
    return before - info.gcodes.size();
}

std::map<std::string, std::vector<std::string>> keep_printer_sanitize_model(Model& model, const DynamicPrintConfig& current,
                                                                            size_t filament_count)
{
    std::map<std::string, std::set<std::string>> dropped;
    auto sanitize = [&](ModelConfig& config, const std::string& object_name) {
        for (const std::string& key : keep_printer_dropped_object_keys(config.get(), current, filament_count)) {
            config.erase(key);
            dropped[object_name].insert(key);
        }
    };
    for (ModelObject* object : model.objects) {
        sanitize(object->config, object->name);
        for (ModelVolume* volume : object->volumes)
            sanitize(volume->config, object->name);
        for (auto& range : object->layer_config_ranges)
            sanitize(range.second, object->name);
    }
    std::map<std::string, std::vector<std::string>> out;
    for (auto& [name, keys] : dropped)
        out.emplace(name, std::vector<std::string>(keys.begin(), keys.end()));
    return out;
}

size_t keep_printer_filament_count(size_t current_count, size_t file_count, size_t highest_used, size_t max_count)
{
    return std::max(current_count, std::min(std::max(file_count, highest_used), max_count));
}

int keep_printer_plate_of(const Vec2d& point, const PlateGrid& from)
{
    const int cols  = std::max(from.cols, 1);
    int       best  = 0;
    double    best_distance = std::numeric_limits<double>::max();
    for (int i = 0; i < std::max(from.count, 1); ++i) {
        const Vec2d  center(from.bed_center.x() + (i % cols) * from.stride_x, from.bed_center.y() - (i / cols) * from.stride_y);
        const double distance = (point - center).squaredNorm();
        if (distance < best_distance) {
            best_distance = distance;
            best          = i;
        }
    }
    return best;
}

Vec2d keep_printer_plate_translation(const Vec2d& point, const PlateGrid& from, const PlateGrid& to)
{
    const int   plate = keep_printer_plate_of(point, from);
    const int   from_cols = std::max(from.cols, 1);
    const int   to_cols   = std::max(to.cols, 1);
    const Vec2d from_center(from.bed_center.x() + (plate % from_cols) * from.stride_x, from.bed_center.y() - (plate / from_cols) * from.stride_y);
    const Vec2d to_center(to.bed_center.x() + (plate % to_cols) * to.stride_x, to.bed_center.y() - (plate / to_cols) * to.stride_y);
    return to_center - from_center;
}

} // namespace Slic3r
