#include <catch2/catch_all.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include <boost/filesystem/path.hpp>
#include <miniz.h>

#include "libslic3r/Config.hpp"
#include "libslic3r/CustomGCode.hpp"
#include "libslic3r/Format/bbs_3mf.hpp"
#include "libslic3r/KeepPrinterImport.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Point.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/miniz_extension.hpp"

#include "test_utils.hpp"

using namespace Slic3r;
using Catch::Matchers::WithinAbs;

namespace {

bool contains(const std::vector<std::string>& keys, const std::string& key)
{
    return std::find(keys.begin(), keys.end(), key) != keys.end();
}

// The selected printer allows layer heights from 0.08 to 0.32 mm and has one extruder variant.
DynamicPrintConfig current_printer()
{
    DynamicPrintConfig current;
    current.set_key_value("min_layer_height", new ConfigOptionFloats{0.08});
    current.set_key_value("max_layer_height", new ConfigOptionFloats{0.32});
    current.set_key_value("outer_wall_acceleration", new ConfigOptionFloatsNullable{5000.});
    return current;
}

} // namespace

TEST_CASE("A project's printer is the selected one when the preset, its parent or the model and nozzles match", "[KeepPrinterImport]")
{
    const ProjectPrinter current{"My X-Max 3", "Qidi X-Max 3 0.4 nozzle", "X-Max 3", {0.4}};

    CHECK(is_same_project_printer({"My X-Max 3", "", "", {}}, current));
    CHECK(is_same_project_printer({"Qidi X-Max 3 0.4 nozzle", "", "", {}}, current));
    CHECK(is_same_project_printer({"Someone's X-Max 3", "", "X-Max 3", {0.4}}, current));
    // A project that names no printer opens as it always did.
    CHECK(is_same_project_printer({"", "", "", {}}, current));

    CHECK_FALSE(is_same_project_printer({"Bambu Lab P1S 0.4 nozzle", "", "Bambu Lab P1S", {0.4}}, current));
    CHECK_FALSE(is_same_project_printer({"Someone's X-Max 3", "", "X-Max 3", {0.6}}, current));
}

TEST_CASE("Object settings that do not suit the selected printer are dropped", "[KeepPrinterImport]")
{
    const DynamicPrintConfig current = current_printer();
    const size_t             filament_count = 4;

    DynamicPrintConfig object;
    object.set_key_value("wall_loops", new ConfigOptionInt(3));
    object.set_key_value("sparse_infill_density", new ConfigOptionPercent(20));
    object.set_key_value("extruder", new ConfigOptionInt(4));
    object.set_key_value("layer_height", new ConfigOptionFloat(0.2));
    object.set_key_value("outer_wall_acceleration", new ConfigOptionFloatsNullable{4000.});
    const std::vector<std::string> valid = keep_printer_dropped_object_keys(object, current, filament_count);
    CHECK(valid.empty());

    SECTION("a filament beyond the filament count")
    {
        object.set_key_value("extruder", new ConfigOptionInt(int(filament_count) + 1));
        object.set_key_value("support_filament", new ConfigOptionInt(int(filament_count) + 2));
        const auto dropped = keep_printer_dropped_object_keys(object, current, filament_count);
        CHECK(contains(dropped, "extruder"));
        CHECK(contains(dropped, "support_filament"));
        CHECK(dropped.size() == 2);
    }
    SECTION("a key that is not an object setting")
    {
        object.set_key_value("nozzle_temperature", new ConfigOptionInts{220});
        object.set_key_value("curr_bed_type", new ConfigOptionEnum<BedType>(btPEI));
        const auto dropped = keep_printer_dropped_object_keys(object, current, filament_count);
        CHECK(contains(dropped, "nozzle_temperature"));
        CHECK(contains(dropped, "curr_bed_type"));
        CHECK(dropped.size() == 2);
    }
    SECTION("a value outside the option's range")
    {
        object.set_key_value("sparse_infill_density", new ConfigOptionPercent(150));
        CHECK(keep_printer_dropped_object_keys(object, current, filament_count) == std::vector<std::string>{"sparse_infill_density"});
    }
    SECTION("a layer height outside the printer's limits")
    {
        object.set_key_value("layer_height", new ConfigOptionFloat(GENERATE(0.04, 0.4)));
        CHECK(keep_printer_dropped_object_keys(object, current, filament_count) == std::vector<std::string>{"layer_height"});
    }
    SECTION("a per-extruder list made for a printer with two extruder variants")
    {
        object.set_key_value("outer_wall_acceleration", new ConfigOptionFloatsNullable{4000., 6000.});
        CHECK(keep_printer_dropped_object_keys(object, current, filament_count) == std::vector<std::string>{"outer_wall_acceleration"});
    }
}

TEST_CASE("Sanitizing a model removes the dropped keys from objects and height ranges and reports them per object", "[KeepPrinterImport]")
{
    Model        model;
    ModelObject* object = model.add_object();
    object->name        = "Benchy";
    object->config.set_key_value("wall_loops", new ConfigOptionInt(3));
    object->config.set_key_value("extruder", new ConfigOptionInt(7));
    ModelConfig range;
    range.set_key_value("layer_height", new ConfigOptionFloat(0.5));
    range.set_key_value("sparse_infill_density", new ConfigOptionPercent(30));
    object->layer_config_ranges.emplace(t_layer_height_range(0., 2.), range);

    const auto report = keep_printer_sanitize_model(model, current_printer(), 4);

    REQUIRE(report.count("Benchy") == 1);
    CHECK(report.at("Benchy") == std::vector<std::string>{"extruder", "layer_height"});
    CHECK(object->config.has("wall_loops"));
    CHECK_FALSE(object->config.has("extruder"));
    const ModelConfig& kept_range = object->layer_config_ranges.begin()->second;
    CHECK(kept_range.has("sparse_infill_density"));
    CHECK_FALSE(kept_range.has("layer_height"));
}

TEST_CASE("Plate settings of the project's printer and sequences of missing filaments are dropped", "[KeepPrinterImport]")
{
    DynamicPrintConfig plate;
    plate.set_key_value("curr_bed_type", new ConfigOptionEnum<BedType>(btPEI));
    plate.set_key_value("filament_map", new ConfigOptionInts{1, 2});
    plate.set_key_value("print_sequence", new ConfigOptionEnum<PrintSequence>(PrintSequence::ByObject));
    plate.set_key_value("first_layer_print_sequence", new ConfigOptionInts{2, 1});

    auto dropped = keep_printer_dropped_plate_keys(plate, 2);
    CHECK(dropped == std::vector<std::string>{"curr_bed_type", "filament_map"});

    dropped = keep_printer_dropped_plate_keys(plate, 1);
    CHECK(contains(dropped, "first_layer_print_sequence"));
    CHECK_FALSE(contains(dropped, "print_sequence"));
}

TEST_CASE("Custom G-code at layer heights and changes to missing filaments are dropped", "[KeepPrinterImport]")
{
    CustomGCode::Info info;
    info.gcodes.push_back({1., CustomGCode::ColorChange, 2, "#FF0000", ""});
    info.gcodes.push_back({2., CustomGCode::ColorChange, 5, "#00FF00", ""});
    info.gcodes.push_back({3., CustomGCode::PausePrint, 0, "", "Insert magnets"});
    info.gcodes.push_back({4., CustomGCode::Custom, 0, "", "M106 S255"});

    CHECK(keep_printer_drop_custom_gcodes(info, 4) == 2);
    REQUIRE(info.gcodes.size() == 2);
    CHECK(info.gcodes[0].type == CustomGCode::ColorChange);
    CHECK(info.gcodes[1].type == CustomGCode::PausePrint);
}

TEST_CASE("The filament list grows to the project's filaments and never shrinks", "[KeepPrinterImport]")
{
    // The current slots stay; the project's extra filaments are added.
    CHECK(keep_printer_filament_count(2, 4, 3, 64) == 4);
    // Painting with a filament the project's list does not have still gets a slot.
    CHECK(keep_printer_filament_count(2, 3, 5, 64) == 5);
    // More current slots than the project uses are kept.
    CHECK(keep_printer_filament_count(6, 4, 4, 64) == 6);
    CHECK(keep_printer_filament_count(2, 80, 0, 64) == 64);
}

TEST_CASE("Objects keep their plate and their place around the bed centre on a bed of another size", "[KeepPrinterImport]")
{
    // Four plates in two columns; a plate is spaced by 1.2 times its bed.
    PlateGrid bambu;
    bambu.stride_x   = 256 * 1.2;
    bambu.stride_y   = 256 * 1.2;
    bambu.bed_center = Vec2d(128., 128.);
    bambu.cols       = 2;
    bambu.count      = 4;
    PlateGrid qidi   = bambu;
    qidi.stride_x    = 325 * 1.2;
    qidi.stride_y    = 325 * 1.2;
    qidi.bed_center  = Vec2d(162.5, 162.5);

    // 10 mm right of the centre of plate 4 (second row, second column).
    const Vec2d point(128. + 256 * 1.2 + 10., 128. - 256 * 1.2);
    CHECK(keep_printer_plate_of(point, bambu) == 3);
    const Vec2d moved = point + keep_printer_plate_translation(point, bambu, qidi);
    CHECK_THAT(moved.x(), WithinAbs(162.5 + 325 * 1.2 + 10., 1e-9));
    CHECK_THAT(moved.y(), WithinAbs(162.5 - 325 * 1.2, 1e-9));
}

TEST_CASE("The printer a 3MF project was made for is read from its project settings", "[KeepPrinterImport]")
{
    ScopedTemporaryFile file(".3mf");
    const std::string   settings = R"({"printer_settings_id": "Bambu Lab P1S 0.4 nozzle", "printer_model": "Bambu Lab P1S",
                                       "nozzle_diameter": ["0.4"]})";
    mz_zip_archive zip;
    mz_zip_zero_struct(&zip);
    REQUIRE(open_zip_writer(&zip, file.path().string()));
    REQUIRE(mz_zip_writer_add_mem(&zip, "Metadata/project_settings.config", settings.data(), settings.size(), MZ_DEFAULT_COMPRESSION));
    REQUIRE(mz_zip_writer_finalize_archive(&zip));
    REQUIRE(close_zip_writer(&zip));

    std::string         name, model;
    std::vector<double> nozzles;
    REQUIRE(bbs_3mf_get_project_printer(file.path().string(), name, model, nozzles));
    CHECK(name == "Bambu Lab P1S 0.4 nozzle");
    CHECK(model == "Bambu Lab P1S");
    REQUIRE(nozzles.size() == 1);
    CHECK_THAT(nozzles.front(), WithinAbs(0.4, 1e-9));
}
