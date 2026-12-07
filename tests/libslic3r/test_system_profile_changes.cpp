#include <catch2/catch_test_macros.hpp>

#include <string>

#include "libslic3r/SystemProfileChanges.hpp"

using namespace Slic3r;

namespace {

SystemProfileSnapshot printer_snapshot(const std::string &retraction_length, const std::string &vendor_version)
{
    SystemProfileSnapshot snap;
    snap.vendors["Qidi"] = vendor_version;
    auto &values                  = snap.presets["printer"]["Qidi X-Max 3 0.4 nozzle"];
    values["retraction_length"]   = retraction_length;
    values["nozzle_diameter"]     = "0.4";
    return snap;
}

} // namespace

TEST_CASE("A changed value of a system preset is reported with its old and new value", "[SystemProfileChanges]")
{
    const SystemProfileDiff diff = diff_system_profiles(printer_snapshot("0.8", "02.03.00"), printer_snapshot("1", "02.04.00"));

    REQUIRE(diff.changes.size() == 1);
    CHECK(diff.changes[0].type == "printer");
    CHECK(diff.changes[0].preset == "Qidi X-Max 3 0.4 nozzle");
    CHECK(diff.changes[0].key == "retraction_length");
    CHECK(diff.changes[0].old_value == "0.8");
    CHECK(diff.changes[0].new_value == "1");
    CHECK_FALSE(diff.changes[0].multiline);
    CHECK(diff.changes[0].overridden_by.empty());
    REQUIRE(diff.vendors.size() == 1);
    CHECK(diff.vendors[0].old_version == "02.03.00");
    CHECK(diff.vendors[0].new_version == "02.04.00");
}

TEST_CASE("Identical snapshots have no changes", "[SystemProfileChanges]")
{
    const SystemProfileDiff diff = diff_system_profiles(printer_snapshot("0.8", "1"), printer_snapshot("0.8", "1"));
    CHECK(diff.changes.empty());
    CHECK(diff.vendors.empty());
}

TEST_CASE("Bookkeeping keys are not reported as changes", "[SystemProfileChanges]")
{
    SystemProfileSnapshot before = printer_snapshot("0.8", "1");
    SystemProfileSnapshot after  = before;
    auto &old_values = before.presets["printer"]["Qidi X-Max 3 0.4 nozzle"];
    auto &new_values = after.presets["printer"]["Qidi X-Max 3 0.4 nozzle"];
    for (const char *key : {"inherits", "compatible_printers", "compatible_prints_condition", "version", "setting_id", "printer_settings_id", "filament_id"}) {
        old_values[key] = "a";
        new_values[key] = "b";
        CHECK(system_profile_key_ignored(key));
    }
    // A setting whose key merely ends in "_id" is a real setting.
    CHECK_FALSE(system_profile_key_ignored("brim_filament_id"));

    CHECK(diff_system_profiles(before, after).changes.empty());
}

TEST_CASE("Presets and options present in only one snapshot are not changes", "[SystemProfileChanges]")
{
    SystemProfileSnapshot before = printer_snapshot("0.8", "1");
    SystemProfileSnapshot after  = before;
    // A setting added by a new release, and a system preset the user started to depend on.
    after.presets["printer"]["Qidi X-Max 3 0.4 nozzle"]["new_setting"] = "1";
    after.presets["print"]["0.20mm Standard @Qidi"]["wall_loops"]       = "2";

    CHECK(diff_system_profiles(before, after).changes.empty());
}

TEST_CASE("A change a user preset overrides names that user preset", "[SystemProfileChanges]")
{
    SystemProfileOverrides overrides;
    overrides["printer"]["Qidi X-Max 3 0.4 nozzle"]["retraction_length"] = {"My X-Max 3"};

    const SystemProfileDiff diff = diff_system_profiles(printer_snapshot("0.8", "1"), printer_snapshot("1", "1"), overrides);

    REQUIRE(diff.changes.size() == 1);
    REQUIRE(diff.changes[0].overridden_by.size() == 1);
    CHECK(diff.changes[0].overridden_by[0] == "My X-Max 3");
}

TEST_CASE("Multi-line values are recorded as fingerprints and reported as changed", "[SystemProfileChanges]")
{
    const std::string old_gcode = "G28\nG1 Z5\n";
    const std::string new_gcode = "G28\nG1 Z10\n";
    CHECK(system_profile_key_multiline("machine_start_gcode"));
    CHECK_FALSE(system_profile_key_multiline("retraction_length"));
    const std::string old_value = system_profile_snapshot_value("machine_start_gcode", old_gcode);
    CHECK(old_value != old_gcode);
    CHECK(old_value == system_profile_snapshot_value("machine_start_gcode", old_gcode));

    SystemProfileSnapshot before = printer_snapshot("0.8", "1");
    SystemProfileSnapshot after  = before;
    before.presets["printer"]["Qidi X-Max 3 0.4 nozzle"]["machine_start_gcode"] = old_value;
    after.presets["printer"]["Qidi X-Max 3 0.4 nozzle"]["machine_start_gcode"]  = system_profile_snapshot_value("machine_start_gcode", new_gcode);

    const SystemProfileDiff diff = diff_system_profiles(before, after);
    REQUIRE(diff.changes.size() == 1);
    CHECK(diff.changes[0].key == "machine_start_gcode");
    CHECK(diff.changes[0].multiline);
}

TEST_CASE("Presets no longer used keep their recorded values", "[SystemProfileChanges]")
{
    SystemProfileSnapshot older = printer_snapshot("0.8", "1");
    older.presets["print"]["0.20mm Standard @Qidi"]["wall_loops"] = "2";
    SystemProfileSnapshot now = printer_snapshot("1", "1");

    now.keep_unused_from(older);

    // The preset still in use keeps its current value; the unused one is carried over.
    CHECK(now.presets["printer"]["Qidi X-Max 3 0.4 nozzle"]["retraction_length"] == "1");
    CHECK(now.presets["print"]["0.20mm Standard @Qidi"]["wall_loops"] == "2");
}

TEST_CASE("A snapshot survives a round trip through JSON", "[SystemProfileChanges]")
{
    const SystemProfileSnapshot snap = printer_snapshot("0.8", "02.03.00");
    SystemProfileSnapshot       read;
    REQUIRE(read.from_json(snap.to_json()));
    CHECK(read.vendors == snap.vendors);
    CHECK(read.presets == snap.presets);

    SystemProfileSnapshot bad;
    CHECK_FALSE(bad.from_json("not json"));
    CHECK(bad.empty());
    CHECK_FALSE(bad.from_json("{\"version\": 999, \"vendors\": {}, \"presets\": {}}"));
}
