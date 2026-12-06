#include <catch2/catch_all.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include "test_helpers.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Config.hpp"
#include "libslic3r/ExtrusionEntity.hpp"
#include "libslic3r/GCode.hpp"
#include "libslic3r/GCode/CoolingBuffer.hpp"
#include "libslic3r/GCode/GCodeProcessor.hpp"
#include "libslic3r/GCodeReader.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "libslic3r/libslic3r.h"
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace Slic3r;
using namespace Slic3r::Test;

// The fan is held off for the first close_fan_the_first_x_layers layers, so an explicit
// fan-off command is emitted.
TEST_CASE("Fan is held off for the initial layers", "[Cooling]")
{
    const std::string gcode = slice({ cube(20) }, {
        { "cooling",                      true },
        { "close_fan_the_first_x_layers", 5 },
    });
    CHECK(gcode.find("M106 S0") != std::string::npos);
}

// The cooling pass resolves and strips its internal speed placeholders; none leak into
// the final G-code.
TEST_CASE("Cooling consumes its internal speed markers", "[Cooling]")
{
    const std::string gcode = slice({ cube(20) }, { { "layer_height", 0.2 } });
    CHECK(gcode.find(";_EXTRUDE_SET_SPEED") == std::string::npos);
}

// A raft prints support interface while the fan is held off, which ignores the interface fan.
TEST_CASE("Cooling consumes the support interface fan markers while the fan is held off", "[Cooling][Regression]")
{
    const std::string gcode = slice({ cube(20) }, {
        { "layer_height",                        0.2 },
        { "enable_support",                      true },
        { "raft_layers",                         3 },
        { "support_material_interface_fan_speed", 50 },
        { "cooling",                             true },
        { "close_fan_the_first_x_layers",        5 },
    });
    REQUIRE(gcode.find(GCodeProcessor::reserved_tag(GCodeProcessor::ETags::Role) + ExtrusionEntity::role_to_string(erSupportMaterialInterface)) !=
            std::string::npos);
    CHECK(gcode.find(";_SUPP_INTERFACE_FAN") == std::string::npos);
}

TEST_CASE("Arc fitting remains active with overhang fan control", "[Cooling][Regression]")
{
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        { "enable_arc_fitting",             "enabled" },
        { "enable_overhang_bridge_fan",     true },
        { "enable_overhang_speed",          true },
        { "initial_layer_print_height",     0.2 },
        { "layer_height",                   0.2 },
        { "slow_down_for_layer_cooling",    false },
    });
    config.set_key_value("fan_max_speed", new ConfigOptionFloats{20.0});
    config.set_key_value("fan_min_speed", new ConfigOptionFloats{20.0});
    config.set_key_value("overhang_fan_speed", new ConfigOptionInts{100});
    config.set_key_value("overhang_fan_threshold", new ConfigOptionEnumsGeneric{Overhang_threshold_2_4});
    config.set_key_value("layer_change_gcode", new ConfigOptionString{";TEST_LAYER=[layer_num]"});

    const auto has_arc_after_first_layer = [](const std::string &gcode) {
        std::istringstream input(gcode);
        std::string line;
        size_t layers_seen = 0;
        while (std::getline(input, line)) {
            if (line.rfind(";TEST_LAYER=", 0) == 0)
                ++layers_seen;
            else if (layers_seen > 1 && (line.rfind("G2 ", 0) == 0 || line.rfind("G3 ", 0) == 0))
                return true;
        }
        return false;
    };
    const auto has_arc_with_overhang_fan = [](const std::string &gcode) {
        std::istringstream input(gcode);
        std::string line;
        bool overhang_fan_active = false;
        bool outer_wall = false;
        while (std::getline(input, line)) {
            if (line.rfind("M106 S255", 0) == 0)
                overhang_fan_active = true;
            else if (line.rfind("M106 S0", 0) == 0 || line.rfind("M107", 0) == 0)
                overhang_fan_active = false;
            else if (line.rfind(";TYPE:", 0) == 0)
                outer_wall = line == ";TYPE:Outer wall";
            else if (overhang_fan_active && outer_wall && (line.rfind("G2 ", 0) == 0 || line.rfind("G3 ", 0) == 0))
                return true;
        }
        return false;
    };

    const std::string with_overhang_speed = slice({ make_cylinder(25.0, 10.0, 2.0 * PI / 72.0) }, config);
    CHECK(has_arc_after_first_layer(with_overhang_speed));

    config.set_deserialize_strict({ { "enable_overhang_speed", false } });
    const std::string without_overhang_speed = slice({ make_cylinder(25.0, 10.0, 2.0 * PI / 72.0) }, config);
    CHECK(has_arc_after_first_layer(without_overhang_speed));

    const std::string uniform_overhang_gcode = slice({ make_sphere(50.0, 2.0 * PI / 72.0) }, config);
    CHECK(has_arc_with_overhang_fan(uniform_overhang_gcode));
}

TEST_CASE("Overhang fan transitions do not depend on overhang speed", "[Cooling][Regression]")
{
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        { "bridge_speed",                   2.0 },
        { "enable_arc_fitting",             "disabled" },
        { "enable_overhang_bridge_fan",     true },
        { "enable_overhang_speed",          false },
        { "initial_layer_print_height",     0.3 },
        { "inner_wall_speed",              30.0 },
        { "layer_height",                   0.3 },
        { "outer_wall_speed",              30.0 },
        { "overhang_1_4_speed",            "30" },
        { "overhang_2_4_speed",            "29" },
        { "overhang_3_4_speed",             "6" },
        { "overhang_4_4_speed",             "3" },
        { "slow_down_for_layer_cooling",    false },
        { "slowdown_for_curled_perimeters", false },
    });
    config.set_key_value("fan_max_speed", new ConfigOptionFloats{20.0});
    config.set_key_value("fan_min_speed", new ConfigOptionFloats{20.0});
    config.set_key_value("overhang_fan_speed", new ConfigOptionInts{100});
    config.set_key_value("overhang_fan_threshold", new ConfigOptionEnumsGeneric{Overhang_threshold_2_4});
    config.set_key_value("layer_change_gcode", new ConfigOptionString{";TEST_LAYER_Z=[layer_z]"});

    const auto fan_commands = [](const std::string &gcode) {
        std::vector<std::pair<std::string, std::string>> commands;
        std::istringstream input(gcode);
        std::string layer;
        std::string line;
        while (std::getline(input, line)) {
            if (line.rfind(";TEST_LAYER_Z=", 0) == 0)
                layer = line;
            else if (!layer.empty() && (line.rfind("M106", 0) == 0 || line.rfind("M107", 0) == 0))
                commands.emplace_back(layer, line);
        }
        return commands;
    };
    const auto feedrates = [](const std::string &gcode) {
        std::vector<std::string> values;
        std::istringstream input(gcode);
        std::string word;
        while (input >> word)
            if (!word.empty() && word.front() == 'F')
                values.push_back(word);
        return values;
    };

    constexpr double sphere_radius = 50.0; // 100 mm diameter.
    const std::string without_speed_gcode = slice({make_sphere(sphere_radius, PI / 24.0)}, config);
    config.set_deserialize_strict({{"enable_overhang_speed", true}});
    const std::string with_speed_gcode = slice({make_sphere(sphere_radius, PI / 24.0)}, config);

    const auto without_speed_fan = fan_commands(without_speed_gcode);
    const auto with_speed_fan = fan_commands(with_speed_gcode);
    const auto without_speed_feedrates = feedrates(without_speed_gcode);
    const auto with_speed_feedrates = feedrates(with_speed_gcode);

    REQUIRE_FALSE(without_speed_fan.empty());
    REQUIRE(std::any_of(without_speed_fan.begin(), without_speed_fan.end(),
                        [](const auto &command) { return command.second.find("S255") != std::string::npos; }));
    REQUIRE(with_speed_feedrates != without_speed_feedrates);
    CHECK(with_speed_fan == without_speed_fan);
}

// Speeds of the extruding moves, in mm/s, in print order.
static std::vector<double> extrusion_speeds(const std::string &gcode, const DynamicPrintConfig &config)
{
    std::vector<double> speeds;
    GCodeReader parser;
    parser.apply_config(config);
    parser.parse_buffer(gcode, [&speeds](GCodeReader &self, const GCodeReader::GCodeLine &line) {
        if (line.extruding(self) && line.dist_XY(self) > 0.)
            speeds.push_back(line.new_F(self) / MM_PER_MIN);
    });
    return speeds;
}

// A line that only sets the feed rate takes no time, however the extrusion distances are written.
TEST_CASE("Layer cooling slowdown does not depend on relative extrusion distances", "[Cooling][Regression]")
{
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        // High enough that the defaults print at their own speeds.
        { "filament_max_volumetric_speed", 100 },
        { "initial_layer_print_height",    0.3 },
        { "layer_height",                  0.3 },
        { "slow_down_for_layer_cooling",   true },
        // Longer than the cube's layers take, so they are slowed down.
        { "slow_down_layer_time",          10 },
        { "slow_down_min_speed",           1 },
    });
    config.set_deserialize_strict({ { "use_relative_e_distances", false } });
    const std::vector<double> absolute = extrusion_speeds(slice({ cube(20) }, config), config);
    config.set_deserialize_strict({ { "use_relative_e_distances", true } });
    const std::vector<double> relative = extrusion_speeds(slice({ cube(20) }, config), config);

    REQUIRE(relative.size() == absolute.size());
    double largest_difference = 0.;
    for (size_t i = 0; i < relative.size(); ++i)
        largest_difference = std::max(largest_difference, std::abs(relative[i] - absolute[i]));
    // Feed rates are written in whole mm/min.
    CHECK_THAT(largest_difference, Catch::Matchers::WithinAbs(0., 1. / MM_PER_MIN));
}

// Per layer: its time as the G-code preview estimates it, with acceleration, and the part cooling fan speed of its first
// extrusion, in percent.
struct EstimatedLayer
{
    double time = 0.;
    float  fan  = -1.f;
};

static std::vector<EstimatedLayer> estimated_layers(const TriangleMesh &mesh, const DynamicPrintConfig &config,
                                                    std::string *gcode_text = nullptr)
{
    Print print;
    Model model;
    init_print({ mesh }, print, model, config);
    GCodeProcessorResult result;
    std::string text = gcode(print, &result);
    if (gcode_text)
        *gcode_text = std::move(text);
    std::vector<EstimatedLayer> layers;
    for (const GCodeProcessorResult::MoveVertex &move : result.moves) {
        if (move.layer_id >= layers.size())
            layers.resize(move.layer_id + 1);
        EstimatedLayer &layer = layers[move.layer_id];
        layer.time += move.time[static_cast<size_t>(PrintEstimatedStatistics::ETimeMode::Normal)];
        if (layer.fan < 0.f && move.type == EMoveType::Extrude)
            layer.fan = move.fan_speed;
    }
    return layers;
}

// Print speeds that a low acceleration never reaches on a small part, so its layers take several times their time at the feed rates.
static DynamicPrintConfig slowly_accelerating_config()
{
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        { "filament_max_volumetric_speed",      100 },
        { "initial_layer_print_height",         0.3 },
        { "inner_wall_speed",                   200 },
        { "internal_solid_infill_speed",        200 },
        { "layer_height",                       0.3 },
        { "machine_max_acceleration_extruding", "300,300" },
        { "outer_wall_speed",                   200 },
        { "sparse_infill_speed",                200 },
        { "top_surface_speed",                  200 },
    });
    return config;
}

TEST_CASE("Layer cooling slowdown reaches the minimum layer time with acceleration", "[Cooling]")
{
    // A little longer than most layers of the cube take, so they slow down just a little and still accelerate a lot.
    constexpr double minimum_layer_time = 8.;
    DynamicPrintConfig config = slowly_accelerating_config();
    config.set_deserialize_strict({
        { "slow_down_for_layer_cooling", false },
        { "slow_down_layer_time",        minimum_layer_time },
        { "slow_down_min_speed",         1 },
    });
    const std::vector<EstimatedLayer> unslowed = estimated_layers(cube(10), config);
    config.set_deserialize_strict({ { "slow_down_for_layer_cooling", true } });
    const std::vector<EstimatedLayer> slowed = estimated_layers(cube(10), config);
    REQUIRE(slowed.size() == unslowed.size());

    // Layer 0 holds the start G-code, and the last layer the end G-code.
    const size_t quick = std::count_if(unslowed.begin() + 1, unslowed.end() - 1,
                                       [](const EstimatedLayer &layer) { return layer.time < minimum_layer_time; });
    REQUIRE(quick > 10);
    for (size_t i = 1; i + 1 < slowed.size(); ++i) {
        if (unslowed[i].time < minimum_layer_time) {
            CHECK(slowed[i].time > 0.99 * minimum_layer_time);
            CHECK(slowed[i].time < 1.03 * minimum_layer_time);
        } else
            CHECK_THAT(slowed[i].time, Catch::Matchers::WithinRel(unslowed[i].time, 0.001));
    }
}

TEST_CASE("Fan speed follows the layer time with acceleration", "[Cooling]")
{
    constexpr double full_fan_time    = 2.;
    constexpr double minimum_fan_time = 100.;
    constexpr double full_fan         = 100.;
    constexpr double minimum_fan      = 20.;
    DynamicPrintConfig config = slowly_accelerating_config();
    config.set_deserialize_strict({
        { "close_fan_the_first_x_layers", 0 },
        { "fan_cooling_layer_time",       minimum_fan_time },
        { "fan_max_speed",                full_fan },
        { "fan_min_speed",                minimum_fan },
        { "full_fan_speed_layer",         0 },
        // A pause before the first extrusion of each layer, which counts as in the Preview.
        { "layer_change_gcode",           "G4 S3" },
        { "slow_down_for_layer_cooling",  false },
        { "slow_down_layer_time",         full_fan_time },
    });
    // The low acceleration is the machine limit, or the one the start G-code sets when the layers set none of their own.
    if (GENERATE(false, true))
        config.set_deserialize_strict({
            { "default_acceleration",               0 },
            { "machine_max_acceleration_extruding", "20000,20000" },
            { "machine_start_gcode",                "G90\n  M204 S300 ; indented\nG92 E0" },
        });
    const std::vector<EstimatedLayer> layers = estimated_layers(cube(20), config);
    REQUIRE(layers.size() > 4);
    for (size_t i = 1; i + 1 < layers.size(); ++i) {
        REQUIRE(layers[i].time > full_fan_time);
        REQUIRE(layers[i].time < minimum_fan_time);
        const double t = (layers[i].time - full_fan_time) / (minimum_fan_time - full_fan_time);
        // The cooling rounds the speed down to a whole percent, and M106 takes it in 1/255 steps.
        CHECK_THAT(layers[i].fan, Catch::Matchers::WithinAbs(t * minimum_fan + (1. - t) * full_fan, 1.5));
    }
}

// The speeds of the outer wall extrusions, in mm/s.
static std::vector<double> outer_wall_speeds(const std::string &gcode, const DynamicPrintConfig &config)
{
    std::vector<double> speeds;
    bool outer_wall = false;
    GCodeReader parser;
    parser.apply_config(config);
    parser.parse_buffer(gcode, [&speeds, &outer_wall](GCodeReader &self, const GCodeReader::GCodeLine &line) {
        const std::string_view comment = line.comment();
        if (comment.rfind("TYPE:", 0) == 0)
            outer_wall = comment == "TYPE:Outer wall";
        if (outer_wall && line.extruding(self) && line.dist_XY(self) > 0.)
            speeds.push_back(line.new_F(self) / MM_PER_MIN);
    });
    return speeds;
}

TEST_CASE("Layer cooling slowdown keeps outer walls out of the resonance avoidance range", "[Cooling]")
{
    constexpr double min_speed = 40.;
    constexpr double max_speed = 90.;
    // With inner walls and infill to slow down instead, the outer walls stay at the top of the range. A lone outer
    // wall cannot pass its time on, so it drops to the bottom; its layers are quick, hence the shorter layer time.
    const bool   lone_wall          = GENERATE(false, true);
    const double held_speed         = lone_wall ? min_speed : max_speed;
    const double minimum_layer_time = lone_wall ? 2. : 10.;
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        { "bottom_shell_layers",           lone_wall ? 0 : 3 },
        { "dont_slow_down_outer_wall",     false },
        { "enable_arc_fitting",            "disabled" },
        { "enable_overhang_speed",         false },
        { "filament_max_volumetric_speed", 100 },
        { "initial_layer_print_height",    0.3 },
        // Below the range, so resonance avoidance leaves it alone.
        { "initial_layer_speed",           30 },
        { "layer_height",                  0.3 },
        { "max_resonance_avoidance_speed", max_speed },
        { "min_resonance_avoidance_speed", min_speed },
        { "outer_wall_speed",              200 },
        { "slow_down_for_layer_cooling",   true },
        { "slow_down_layer_time",          minimum_layer_time },
        { "slow_down_layers",              0 },
        { "slow_down_min_speed",           10 },
        { "sparse_infill_density",         lone_wall ? "0%" : "15%" },
        { "top_shell_layers",              lone_wall ? 0 : 3 },
        { "wall_loops",                    lone_wall ? 1 : 3 },
    });

    // A cone's layers shrink upwards, so the slowdown deepens through the range.
    std::string without_gcode;
    std::string with_gcode;
    config.set_deserialize_strict({ { "resonance_avoidance", false } });
    const std::vector<EstimatedLayer> without = estimated_layers(make_cone(15., 15.), config, &without_gcode);
    config.set_deserialize_strict({ { "resonance_avoidance", true } });
    const std::vector<EstimatedLayer> with = estimated_layers(make_cone(15., 15.), config, &with_gcode);

    std::vector<double> without_in_range;
    std::vector<double> with_in_range;
    bool                held = false;
    for (double speed : outer_wall_speeds(without_gcode, config))
        if (speed > min_speed + 0.5 && speed < max_speed - 0.5)
            without_in_range.push_back(speed);
    for (double speed : outer_wall_speeds(with_gcode, config)) {
        if (speed > min_speed + 0.5 && speed < max_speed - 0.5)
            with_in_range.push_back(speed);
        held |= std::abs(speed - held_speed) < 0.1;
    }
    REQUIRE_FALSE(without_in_range.empty());
    CHECK(with_in_range.empty());
    CHECK(held);

    // No layer gets shorter than the slowdown made it without resonance avoidance, within the slowdown's tolerance.
    REQUIRE(with.size() == without.size());
    for (size_t i = 0; i < with.size(); ++i)
        CHECK(with[i].time > 0.99 * std::min(without[i].time, minimum_layer_time));
}

// A small cube prints every layer faster than slow_down_layer_time, so the auxiliary fan runs at the short-layer
// speed (80% is S204) instead of its base speed of 0, and stays at its base speed while the option is disabled.
TEST_CASE("Auxiliary fan speeds up on short layers", "[Cooling]")
{
    const int short_layer_speed = GENERATE(-1, 80);
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        { "auxiliary_fan",                true },
        { "layer_height",                 0.2 },
        { "close_fan_the_first_x_layers", 1 },
    });
    config.set_key_value("additional_cooling_fan_speed", new ConfigOptionInts{0});
    config.set_key_value("additional_cooling_fan_speed_short_layer", new ConfigOptionInts{short_layer_speed});
    config.set_key_value("slow_down_layer_time", new ConfigOptionFloats{1000.});
    config.set_key_value("fan_cooling_layer_time", new ConfigOptionFloats{2000.});
    const std::string gcode = slice({ cube(5) }, config);
    if (short_layer_speed < 0)
        CHECK(gcode.find("M106 P2 S204") == std::string::npos);
    else
        CHECK(gcode.find("M106 P2 S204") != std::string::npos);
}

// A wave overhang marker that overrides only the auxiliary fan leaves the part fan to the
// other fan requests in its scope, and a malformed main fan value means no override.
TEST_CASE("Auxiliary fan only wave overhang markers leave the part fan alone", "[Cooling][Regression]")
{
    const std::string marker = GENERATE(std::string("-1 50"), std::string("- 50"), std::string("99999999999999999999 50"));
    CAPTURE(marker);
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        { "auxiliary_fan",                true },
        { "close_fan_the_first_x_layers", 0 },
        { "full_fan_speed_layer",         0 },
        { "fan_min_speed",                60 },
        { "fan_max_speed",                60 },
        { "overhang_fan_speed",           100 },
        { "reduce_fan_stop_start_freq",   true },
    });
    config.set_key_value("slow_down_layer_time", new ConfigOptionFloats{1000.});
    config.set_key_value("fan_cooling_layer_time", new ConfigOptionFloats{2000.});
    PrintConfig print_config;
    print_config.apply(config, true);
    GCode gcodegen;
    gcodegen.apply_print_config(print_config);
    gcodegen.writer().set_extruders({ 0 });
    CoolingBuffer buffer(gcodegen);
    // The layer starts at the 60% base speed (M106 S153); the overhang inside the wave scope
    // raises it to 100% (S255) and the wave marker sets the auxiliary fan to 50% (P2 S127).
    std::string layer = "G1 X0 Y0 F6000\n"
                        "G1 X20 Y0 E1 F1800\n"
                        ";_WAVE_OVERHANG_FAN_START " + marker + "\n"
                        ";_OVERHANG_FAN_START\n"
                        "G1 X20 Y20 E1 F1800\n"
                        ";_OVERHANG_FAN_END\n"
                        ";_WAVE_OVERHANG_FAN_END\n"
                        "G1 X0 Y20 E1 F1800\n";
    const std::string gcode = buffer.process_layer(std::move(layer), 3, true);
    CHECK(gcode.find("M106 S153") != std::string::npos);
    CHECK(gcode.find("M106 S255") != std::string::npos);
    CHECK(gcode.find("M106 P2 S127") != std::string::npos);
    CHECK(gcode.find("M106 S0") == std::string::npos);
}

// With overhang fan speed by degree, a start marker carrying an overhang band sets the part fan to that band's speed. A
// new band changes the fan only when its speed differs, a band no faster than the layer's fan speed returns the fan to
// it, and a marker without a band takes the single overhang fan speed.
TEST_CASE("Overhang fan markers with a band set the fan to the band's speed", "[Cooling]")
{
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        { "close_fan_the_first_x_layers", 0 },
        { "full_fan_speed_layer",         0 },
        { "fan_min_speed",                20 },
        { "fan_max_speed",                20 },
        { "overhang_fan_speed",           30 },
        { "overhang_fan_speed_1_4",       10 },
        { "overhang_fan_speed_2_4",       60 },
        { "overhang_fan_speed_3_4",       60 },
        { "overhang_fan_speed_4_4",       100 },
        { "reduce_fan_stop_start_freq",   true },
    });
    config.set_key_value("slow_down_layer_time", new ConfigOptionFloats{1000.});
    config.set_key_value("fan_cooling_layer_time", new ConfigOptionFloats{2000.});
    PrintConfig print_config;
    print_config.apply(config, true);
    GCode gcodegen;
    gcodegen.apply_print_config(print_config);
    gcodegen.writer().set_extruders({ 0 });
    CoolingBuffer buffer(gcodegen);
    std::string layer = "G1 X0 Y0 F6000\n"
                        "G1 X20 Y0 E1 F1800\n"
                        ";_OVERHANG_FAN_START 2\n"
                        "G1 X20 Y10 E1 F1800\n"
                        ";_OVERHANG_FAN_START 3\n"
                        "G1 X20 Y20 E1 F1800\n"
                        ";_OVERHANG_FAN_START 4\n"
                        "G1 X10 Y20 E1 F1800\n"
                        ";_OVERHANG_FAN_START 1\n"
                        "G1 X0 Y20 E1 F1800\n"
                        ";_OVERHANG_FAN_START\n"
                        "G1 X0 Y10 E1 F1800\n"
                        ";_OVERHANG_FAN_END\n"
                        "G1 X0 Y0 E1 F1800\n";
    const std::string gcode = buffer.process_layer(std::move(layer), 3, true);

    std::vector<std::string> fan_commands;
    std::istringstream input(gcode);
    std::string line;
    while (std::getline(input, line))
        if (line.rfind("M106 S", 0) == 0)
            fan_commands.push_back(line.substr(0, line.find(' ', 6)));
    // 20% layer speed (S51), band 2 at 60% (S153), band 3 also at 60% (no command), band 4 at 100% (S255), band 1 at 10%,
    // which is below the layer speed (back to S51), the single overhang speed of 30% (S76), and the layer speed again.
    const std::vector<std::string> expected{"M106 S51", "M106 S153", "M106 S255", "M106 S51", "M106 S76", "M106 S51"};
    CHECK(fan_commands == expected);
    CHECK(gcode.find(";_OVERHANG_FAN") == std::string::npos);
}

// Config for slicing a sphere, whose lower half overhangs more the closer it is to the bed: a 20% layer fan speed
// (S51) and a 30% single overhang fan speed (S76) for overhangs past 10%, and distinct band speeds of 40%, 60%, 80%
// and 100% (S102, S153, S204, S255).
static DynamicPrintConfig overhang_fan_by_degree_config(bool by_degree)
{
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        { "close_fan_the_first_x_layers",   1 },
        { "enable_arc_fitting",             "disabled" },
        { "enable_overhang_bridge_fan",     true },
        { "enable_overhang_speed",          false },
        { "fan_max_speed",                  20 },
        { "fan_min_speed",                  20 },
        { "full_fan_speed_layer",           0 },
        { "initial_layer_print_height",     0.3 },
        { "layer_height",                   0.3 },
        { "overhang_fan_by_degree",         by_degree },
        { "overhang_fan_speed",             30 },
        { "overhang_fan_speed_1_4",         40 },
        { "overhang_fan_speed_2_4",         60 },
        { "overhang_fan_speed_3_4",         80 },
        { "overhang_fan_speed_4_4",         100 },
        { "reduce_fan_stop_start_freq",     true },
        { "slow_down_for_layer_cooling",    false },
        { "slowdown_for_curled_perimeters", false },
    });
    config.set_key_value("overhang_fan_threshold", new ConfigOptionEnumsGeneric{Overhang_threshold_1_4});
    config.set_key_value("layer_change_gcode", new ConfigOptionString{";TEST_LAYER_Z=[layer_z]"});
    return config;
}

// The G-code commands, without comments or the config block, which records the settings.
static std::vector<std::string> gcode_commands(const std::string &gcode)
{
    std::vector<std::string> commands;
    std::istringstream input(gcode);
    std::string line;
    while (std::getline(input, line)) {
        if (line.rfind("; CONFIG_BLOCK_START", 0) == 0)
            break;
        if (!line.empty() && line.front() != ';')
            commands.push_back(line);
    }
    return commands;
}

// Part fan speeds (the S value) set after the first layer change, with the Z of the layer they are set on.
static std::vector<std::pair<double, int>> part_fan_speeds(const std::string &gcode)
{
    std::vector<std::pair<double, int>> speeds;
    std::istringstream input(gcode);
    std::string line;
    double z = -1.;
    while (std::getline(input, line)) {
        if (line.rfind(";TEST_LAYER_Z=", 0) == 0)
            z = std::stod(line.substr(14));
        else if (z >= 0. && line.rfind("M106 S", 0) == 0)
            speeds.emplace_back(z, std::stoi(line.substr(6)));
    }
    return speeds;
}

TEST_CASE("Overhang band fan speeds leave the G-code unchanged while fan speed by degree is off", "[Cooling]")
{
    const TriangleMesh sphere = make_sphere(50.0, PI / 24.0); // 100 mm diameter.
    const std::string baseline = slice({ sphere }, overhang_fan_by_degree_config(false));

    DynamicPrintConfig config = overhang_fan_by_degree_config(false);
    config.set_deserialize_strict({
        { "overhang_fan_speed_1_4", 7 },
        { "overhang_fan_speed_2_4", 90 },
        { "overhang_fan_speed_3_4", 13 },
        { "overhang_fan_speed_4_4", 55 },
    });
    const std::string with_other_bands = slice({ sphere }, config);

    // The overhangs are cooled at the single 30% overhang speed, and never at a band speed.
    const auto speeds = part_fan_speeds(baseline);
    REQUIRE(std::any_of(speeds.begin(), speeds.end(), [](const auto &speed) { return speed.second == 76; }));
    for (int band_speed : {102, 153, 204, 255})
        CHECK(std::none_of(speeds.begin(), speeds.end(), [band_speed](const auto &speed) { return speed.second == band_speed; }));
    CHECK(gcode_commands(with_other_bands) == gcode_commands(baseline));
}

// The sphere's lower half overhangs more the lower its layer, so a steeper band's fan speed is set on lower layers on
// average than a shallower band's.
TEST_CASE("Steeper overhangs get the fan speed of a steeper band", "[Cooling]")
{
    const std::string gcode = slice({ make_sphere(50.0, PI / 24.0) }, overhang_fan_by_degree_config(true)); // 100 mm diameter.
    const auto speeds = part_fan_speeds(gcode);

    // Band speeds 40%, 60%, 80% and 100%, from the shallowest band to the steepest, with the mean Z they are set at.
    std::vector<std::pair<int, double>> band_mean_z;
    for (int band_speed : {102, 153, 204, 255}) {
        double z_sum = 0.;
        size_t count = 0;
        for (const auto &[z, speed] : speeds)
            if (speed == band_speed) {
                z_sum += z;
                ++count;
            }
        if (count > 0)
            band_mean_z.emplace_back(band_speed, z_sum / double(count));
    }
    REQUIRE(band_mean_z.size() >= 3);
    for (size_t i = 1; i < band_mean_z.size(); ++i) {
        CAPTURE(band_mean_z[i - 1].first, band_mean_z[i].first);
        CHECK(band_mean_z[i].second < band_mean_z[i - 1].second);
    }
}

// The nozzle temperature in effect at each extruding move, with the move's role and height.
struct NozzleTemperatureAtMove
{
    double      z;
    std::string role;
    int         temperature;
};

static std::vector<NozzleTemperatureAtMove> nozzle_temperatures_at_moves(const std::string &gcode)
{
    std::vector<NozzleTemperatureAtMove> moves;
    std::string role;
    int         temperature = 0;
    GCodeReader reader;
    reader.parse_buffer(gcode, [&](GCodeReader &self, const GCodeReader::GCodeLine &line) {
        float value;
        if (line.raw().rfind(";TYPE:", 0) == 0)
            role = line.raw().substr(6);
        else if ((line.cmd_is("M104") || line.cmd_is("M109")) && line.has_value('S', value))
            temperature = int(value);
        else if (line.extruding(self) && line.dist_XY(self) > 0)
            moves.push_back({ self.z(), role, temperature });
    });
    return moves;
}

static bool is_bridge_role(const std::string &role) { return role == "Bridge" || role == "Internal Bridge"; }

static size_t count_lines_starting_with(const std::string &gcode, const std::string &prefix)
{
    size_t count = 0;
    std::istringstream input(gcode);
    for (std::string line; std::getline(input, line);)
        if (line.rfind(prefix, 0) == 0)
            ++count;
    return count;
}

// Temperatures shared by the drop tests: 225 on the first layer, 220 after it, and a recommended range from 190.
static DynamicPrintConfig temperature_drop_config()
{
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        { "layer_height",               0.2 },
        { "initial_layer_print_height", 0.2 },
    });
    config.set_key_value("nozzle_temperature", new ConfigOptionInts{220});
    config.set_key_value("nozzle_temperature_initial_layer", new ConfigOptionInts{225});
    config.set_key_value("nozzle_temperature_range_low", new ConfigOptionInts{190});
    return config;
}

// TestMesh::bridge is a deck spanning 40 mm between two pillars. With a 10 degree bridge drop the bridges print at
// 210 and everything else after the first layer at 220: the drop is set once at the start of each run of bridges
// and restored at the first extrusion that is not a bridge.
TEST_CASE("Bridges print at the lowered nozzle temperature", "[Cooling][TemperatureDrop]")
{
    DynamicPrintConfig config = temperature_drop_config();
    config.set_key_value("bridge_temperature_drop_enable", new ConfigOptionBools{true});
    config.set_key_value("bridge_temperature_drop", new ConfigOptionInts{10});
    const std::string gcode = slice({ TestMesh::bridge }, config);
    CHECK(gcode.find(";_BRIDGE_TEMP_DROP") == std::string::npos);

    const std::vector<NozzleTemperatureAtMove> moves = nozzle_temperatures_at_moves(gcode);
    size_t bridge_moves = 0;
    size_t runs         = 0;
    for (size_t i = 0; i < moves.size(); ++i) {
        const NozzleTemperatureAtMove &move = moves[i];
        CAPTURE(move.z, move.role);
        if (move.z < 0.2 + EPSILON) {
            CHECK(move.temperature != 210);
            continue;
        }
        if (is_bridge_role(move.role)) {
            ++bridge_moves;
            CHECK(move.temperature == 210);
            if (i == 0 || !is_bridge_role(moves[i - 1].role) || std::abs(moves[i - 1].z - move.z) > EPSILON)
                ++runs;
        } else
            CHECK(move.temperature == 220);
    }
    REQUIRE(bridge_moves > 0);
    CHECK(count_lines_starting_with(gcode, "M104 S210") == runs);
}

// The G-code without the lines of the config block that list the drop settings, and optionally without the M104 lines.
static std::string without_drop_settings(const std::string &gcode, bool drop_m104)
{
    std::string out;
    std::istringstream input(gcode);
    for (std::string line; std::getline(input, line);)
        // The header's "generated by ... at <time>" line differs when the two slices fall in different seconds.
        if (line.find("_temperature_drop") == std::string::npos && line.find("short_layer_temperature_time") == std::string::npos &&
            line.rfind("; generated by", 0) != 0 && !(drop_m104 && line.rfind("M104", 0) == 0))
            (out += line) += '\n';
    return out;
}

// The drop only adds M104 lines: the G-code is otherwise the same as with the drop off.
TEST_CASE("Bridge temperature drop changes nothing but the nozzle temperature", "[Cooling][TemperatureDrop]")
{
    DynamicPrintConfig config = temperature_drop_config();
    const std::string off = slice({ TestMesh::bridge }, config);
    config.set_key_value("bridge_temperature_drop_enable", new ConfigOptionBools{true});
    const std::string on = slice({ TestMesh::bridge }, config);
    REQUIRE(on != off);
    CHECK(without_drop_settings(on, true) == without_drop_settings(off, true));
}

// With both toggles off, the drop amounts and the short layer threshold do not change a byte of the G-code outside
// the config block lines that list them, and none of the lowered temperatures appears.
TEST_CASE("Temperature drops switched off leave the G-code unchanged", "[Cooling][TemperatureDrop]")
{
    DynamicPrintConfig config = temperature_drop_config();
    const std::string defaults = slice({ TestMesh::bridge }, config);
    config.set_key_value("bridge_temperature_drop", new ConfigOptionInts{30});
    config.set_key_value("short_layer_temperature_drop", new ConfigOptionInts{30});
    config.set_key_value("short_layer_temperature_time", new ConfigOptionFloats{1000.});
    const std::string changed = slice({ TestMesh::bridge }, config);
    CHECK(without_drop_settings(changed, false) == without_drop_settings(defaults, false));
    CHECK(changed.find("M104 S190") == std::string::npos);
    CHECK(changed.find("M104 S210") == std::string::npos);
}

// A 3x3 mm pillar up to z = 5, a 40x40x1 mm plate on it, and another pillar up to z = 8. The pillar layers take a
// few seconds, the plate layers over a minute at 40 mm/s, so with a 15 s threshold the pillar layers past the first
// print at 210 and the plate layers at 220. The temperature changes when the state does, not on every layer.
TEST_CASE("Short layers print at the lowered nozzle temperature", "[Cooling][TemperatureDrop]")
{
    DynamicPrintConfig config = temperature_drop_config();
    config.set_deserialize_strict({
        { "internal_solid_infill_speed", 40 },
        { "sparse_infill_speed",         40 },
        { "top_surface_speed",           40 },
        { "bridge_speed",                40 },
    });
    config.set_key_value("slow_down_layer_time", new ConfigOptionFloats{4.});
    config.set_key_value("short_layer_temperature_drop_enable", new ConfigOptionBools{true});
    config.set_key_value("short_layer_temperature_drop", new ConfigOptionInts{10});
    config.set_key_value("short_layer_temperature_time", new ConfigOptionFloats{15.});

    TriangleMesh mesh = make_cube(3., 3., 5.);
    mesh.translate(18.5f, 18.5f, 0.f);
    TriangleMesh plate = make_cube(40., 40., 1.);
    plate.translate(0.f, 0.f, 5.f);
    mesh.merge(plate);
    TriangleMesh top = make_cube(3., 3., 2.);
    top.translate(18.5f, 18.5f, 6.f);
    mesh.merge(top);
    const std::string gcode = slice({ mesh }, config);

    size_t pillar_moves = 0, plate_moves = 0, top_moves = 0;
    for (const NozzleTemperatureAtMove &move : nozzle_temperatures_at_moves(gcode)) {
        CAPTURE(move.z, move.role);
        if (move.z < 0.2 + EPSILON)
            CHECK(move.temperature != 210);
        else if (move.z < 5. + EPSILON) {
            ++pillar_moves;
            CHECK(move.temperature == 210);
        } else if (move.z < 6. + EPSILON) {
            ++plate_moves;
            CHECK(move.temperature == 220);
        } else {
            ++top_moves;
            CHECK(move.temperature == 210);
        }
    }
    REQUIRE(pillar_moves > 0);
    REQUIRE(plate_moves > 0);
    REQUIRE(top_moves > 0);
    // Lowered at the second layer, again after its switch from the first-layer temperature, and on the top pillar.
    CHECK(count_lines_starting_with(gcode, "M104 S210") <= 3);
}

// On a short layer that also prints a bridge, the larger of the two drops applies, never their sum.
TEST_CASE("Bridge and short layer drops take the larger drop", "[Cooling][TemperatureDrop]")
{
    DynamicPrintConfig config = temperature_drop_config();
    config.set_key_value("bridge_temperature_drop_enable", new ConfigOptionBools{true});
    config.set_key_value("bridge_temperature_drop", new ConfigOptionInts{10});
    config.set_key_value("short_layer_temperature_drop_enable", new ConfigOptionBools{true});
    config.set_key_value("short_layer_temperature_drop", new ConfigOptionInts{5});
    config.set_key_value("short_layer_temperature_time", new ConfigOptionFloats{1000.});
    const std::string gcode = slice({ TestMesh::bridge }, config);
    CHECK(gcode.find("M104 S205") == std::string::npos);
    size_t bridge_moves = 0;
    for (const NozzleTemperatureAtMove &move : nozzle_temperatures_at_moves(gcode)) {
        CAPTURE(move.z, move.role);
        if (move.z < 0.2 + EPSILON)
            CHECK(move.temperature != 215);
        else if (is_bridge_role(move.role)) {
            ++bridge_moves;
            CHECK(move.temperature == 210);
        } else
            CHECK(move.temperature == 215);
    }
    REQUIRE(bridge_moves > 0);
}

// An extrusion to `xy` as GCode writes it, with the cooling markers. CoolingBuffer times a layer only from its first
// marked extrusion: a layer without one takes no time and keeps the short layer state of the layer before it.
static std::string marked_extrusion(const std::string &xy)
{
    return "G1 F1800;_EXTRUDE_SET_SPEED\nG1 " + xy + " E1\n;_EXTRUDE_END\n";
}

// While the wave overhang override holds the nozzle temperature, the drops emit nothing; its restore sets the normal
// temperature, after which the drop in effect is set again. A short layer drops 10 degrees (210) and a bridge 20 (200).
TEST_CASE("Wave overhang temperature override wins over the temperature drops", "[Cooling][TemperatureDrop]")
{
    DynamicPrintConfig config = temperature_drop_config();
    config.set_key_value("bridge_temperature_drop_enable", new ConfigOptionBools{true});
    config.set_key_value("bridge_temperature_drop", new ConfigOptionInts{20});
    config.set_key_value("short_layer_temperature_drop_enable", new ConfigOptionBools{true});
    config.set_key_value("short_layer_temperature_drop", new ConfigOptionInts{10});
    config.set_key_value("short_layer_temperature_time", new ConfigOptionFloats{1000.});
    PrintConfig print_config;
    print_config.apply(config, true);
    GCode gcodegen;
    gcodegen.apply_print_config(print_config);
    gcodegen.writer().set_extruders({ 0 });
    CoolingBuffer buffer(gcodegen);
    std::string layer = "G1 X0 Y0 F6000\n" + marked_extrusion("X20 Y0") +
                        "M104 S180 ; wave-overhang temp override\n"
                        ";_BRIDGE_TEMP_DROP_START\n" + marked_extrusion("X20 Y20") +
                        ";_BRIDGE_TEMP_DROP_END\n"
                        "M104 S220 ; wave-overhang temp restore\n" + marked_extrusion("X0 Y20") +
                        ";_BRIDGE_TEMP_DROP_START\n" + marked_extrusion("X0 Y0") +
                        ";_BRIDGE_TEMP_DROP_END\n" + marked_extrusion("X20 Y0");
    const std::string gcode = buffer.process_layer(std::move(layer), 3, true);
    std::vector<int> temperatures;
    std::istringstream input(gcode);
    for (std::string line; std::getline(input, line);)
        if (line.rfind("M104 S", 0) == 0)
            temperatures.push_back(std::atoi(line.c_str() + 6));
    CHECK(temperatures == std::vector<int>{ 210, 180, 220, 210, 200, 210 });
    CHECK(gcode.find(";_BRIDGE_TEMP_DROP") == std::string::npos);
}

// The S values of the nozzle temperature lines (M104, or G10 for RepRapFirmware) in the G-code, in order.
static std::vector<int> nozzle_temperature_commands(const std::string &gcode, const std::string &prefix = "M104 S")
{
    std::vector<int> temperatures;
    std::istringstream input(gcode);
    for (std::string line; std::getline(input, line);)
        if (line.rfind(prefix, 0) == 0)
            temperatures.push_back(std::atoi(line.c_str() + prefix.size()));
    return temperatures;
}

// A layer printing a run of bridges, after the given lines.
static std::string bridge_layer(const std::string &lines_before)
{
    return "G1 X0 Y0 F6000\n" + lines_before + marked_extrusion("X20 Y0") +
           ";_BRIDGE_TEMP_DROP_START\n" + marked_extrusion("X20 Y20") +
           ";_BRIDGE_TEMP_DROP_END\n" + marked_extrusion("X0 Y20");
}

// A temperature set in a layer, such as a temperature tower step or a custom G-code, is what the bridge drop lowers
// from and what its restore sets, on that layer and the layers after it: 230 lowered by 10 is 220, where the
// filament's 220 would give 210.
TEST_CASE("Bridge temperature drop lowers the temperature in effect", "[Cooling][TemperatureDrop]")
{
    DynamicPrintConfig config = temperature_drop_config();
    config.set_key_value("bridge_temperature_drop_enable", new ConfigOptionBools{true});
    config.set_key_value("bridge_temperature_drop", new ConfigOptionInts{10});
    PrintConfig print_config;
    print_config.apply(config, true);
    GCode gcodegen;
    gcodegen.apply_print_config(print_config);
    gcodegen.writer().set_extruders({ 0 });
    CoolingBuffer buffer(gcodegen);

    const std::string tower_layer = buffer.process_layer(bridge_layer("M104 S230\n"), 3, true);
    CHECK(nozzle_temperature_commands(tower_layer) == std::vector<int>{ 230, 220, 230 });
    const std::string next_layer = buffer.process_layer(bridge_layer(""), 4, true);
    CHECK(nozzle_temperature_commands(next_layer) == std::vector<int>{ 220, 230 });
    CHECK(buffer.restore_nozzle_temperature().empty());
}

// A heater turned off is neither lowered further nor turned back on by a restore.
TEST_CASE("Bridge temperature drop leaves a heater turned off alone", "[Cooling][TemperatureDrop]")
{
    DynamicPrintConfig config = temperature_drop_config();
    config.set_key_value("bridge_temperature_drop_enable", new ConfigOptionBools{true});
    config.set_key_value("bridge_temperature_drop", new ConfigOptionInts{10});
    PrintConfig print_config;
    print_config.apply(config, true);
    GCode gcodegen;
    gcodegen.apply_print_config(print_config);
    gcodegen.writer().set_extruders({ 0 });
    CoolingBuffer buffer(gcodegen);

    const std::string gcode = buffer.process_layer(bridge_layer("M104 S0\n"), 3, true);
    CHECK(nozzle_temperature_commands(gcode) == std::vector<int>{ 0 });
    CHECK(buffer.restore_nozzle_temperature().empty());
}

// A target still lowered after the last layer is restored, once, to the temperature in effect, so the end G-code does
// not run at it. A 10 degree short layer drop lowers the filament's 220 to 210, and a 230 set in the layer to 220.
TEST_CASE("A lowered nozzle temperature is restored after the last layer", "[Cooling][TemperatureDrop]")
{
    const std::string temperature_line = GENERATE(std::string(""), std::string("M104 S230\n"));
    CAPTURE(temperature_line);
    const int base = temperature_line.empty() ? 220 : 230;
    DynamicPrintConfig config = temperature_drop_config();
    config.set_key_value("short_layer_temperature_drop_enable", new ConfigOptionBools{true});
    config.set_key_value("short_layer_temperature_drop", new ConfigOptionInts{10});
    config.set_key_value("short_layer_temperature_time", new ConfigOptionFloats{1000.});
    PrintConfig print_config;
    print_config.apply(config, true);
    GCode gcodegen;
    gcodegen.apply_print_config(print_config);
    gcodegen.writer().set_extruders({ 0 });
    CoolingBuffer buffer(gcodegen);

    const std::vector<int> temperatures = nozzle_temperature_commands(buffer.process_layer(bridge_layer(temperature_line), 3, true));
    REQUIRE_FALSE(temperatures.empty());
    CHECK(temperatures.back() == base - 10);
    CHECK(nozzle_temperature_commands(buffer.restore_nozzle_temperature()) == std::vector<int>{ base });
    CHECK(buffer.restore_nozzle_temperature().empty());
}

// RepRapFirmware sets the nozzle temperature with G10: a G10 with S in the layer is the temperature the drop lowers
// from, and the drop and its restore are G10 lines too. A G10 without S, such as a standby temperature, is left alone.
TEST_CASE("Bridge temperature drop follows RepRapFirmware G10 temperatures", "[Cooling][TemperatureDrop]")
{
    DynamicPrintConfig config = temperature_drop_config();
    config.set_deserialize_strict({ { "gcode_flavor", "reprapfirmware" } });
    config.set_key_value("bridge_temperature_drop_enable", new ConfigOptionBools{true});
    config.set_key_value("bridge_temperature_drop", new ConfigOptionInts{10});
    PrintConfig print_config;
    print_config.apply(config, true);
    GCode gcodegen;
    gcodegen.apply_print_config(print_config);
    gcodegen.writer().set_extruders({ 0 });
    CoolingBuffer buffer(gcodegen);

    const std::string gcode = buffer.process_layer(bridge_layer("G10 S230\nG10 P0 R200\n"), 3, true);
    CHECK(nozzle_temperature_commands(gcode, "G10 S") == std::vector<int>{ 230, 220, 230 });
    CHECK(gcode.find("G10 P0 R200") != std::string::npos);
    CHECK(gcode.find("M104") == std::string::npos);
}

// With the 0% threshold the overhang fan cools every outer wall. By degree, the walls that overhang less than 10% take
// the 10-25% band's 40% (S102), never the 30% single overhang fan speed (S76). A cube's walls do not overhang at all,
// and its internal bridges are kept at the layer's 20%.
TEST_CASE("Outer walls under the shallowest overhang band take its fan speed", "[Cooling]")
{
    DynamicPrintConfig config = overhang_fan_by_degree_config(true);
    config.set_key_value("overhang_fan_threshold", new ConfigOptionEnumsGeneric{Overhang_threshold_none});
    config.set_key_value("internal_bridge_fan_speed", new ConfigOptionInts{20});
    const auto speeds = part_fan_speeds(slice({ make_cube(20., 20., 10.) }, config));
    CHECK(std::any_of(speeds.begin(), speeds.end(), [](const auto &speed) { return speed.second == 102; }));
    CHECK(std::none_of(speeds.begin(), speeds.end(), [](const auto &speed) { return speed.second == 76; }));
}
