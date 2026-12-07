#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "libslic3r/PresetBackup.hpp"

#include "test_utils.hpp"

#include <boost/filesystem/operations.hpp>
#include <boost/filesystem/path.hpp>
#include <boost/nowide/fstream.hpp>

#include <algorithm>
#include <ctime>
#include <set>
#include <string>
#include <vector>

using namespace Slic3r;
namespace fs = boost::filesystem;

namespace {

std::tm make_time(int year, int month, int day, int hour, int minute, int second)
{
    std::tm t{};
    t.tm_year = year - 1900;
    t.tm_mon  = month - 1;
    t.tm_mday = day;
    t.tm_hour = hour;
    t.tm_min  = minute;
    t.tm_sec  = second;
    return t;
}

void write_file(const fs::path& path, const std::string& content)
{
    fs::create_directories(path.parent_path());
    boost::nowide::ofstream out(path.string(), std::ios::binary);
    out << content;
}

std::set<std::string> files_in(const fs::path& dir)
{
    std::set<std::string> names;
    for (const fs::directory_entry& entry : fs::directory_iterator(dir))
        names.insert(entry.path().filename().string());
    return names;
}

} // namespace

TEST_CASE("a backup is named after the local time it is written", "[PresetBackup]")
{
    const std::string name = preset_backup_file_name(make_time(2026, 3, 7, 9, 5, 2));
    CHECK(name == "OrcaSlicer-presets-20260307-090502.zip");
    CHECK(is_preset_backup_file_name(name));
    // A later time sorts after an earlier one.
    CHECK(preset_backup_file_name(make_time(2026, 3, 7, 10, 0, 0)) > name);
    CHECK(preset_backup_file_name(make_time(2026, 12, 1, 0, 0, 0)) > name);
}

TEST_CASE("only the names backups are written under are taken for backups", "[PresetBackup]")
{
    const std::string other = GENERATE(as<std::string>{}, "OrcaSlicer-presets-20260307-090502.zip.tmp", // an unfinished write
                                       "OrcaSlicer-presets-20260307-0905.zip", "OrcaSlicer-presets-2026O307-090502.zip",
                                       "OrcaSlicer-presets-20260307_090502.zip", "orcaslicer-presets-20260307-090502.zip",
                                       "OrcaSlicer-presets-20260307-090502.ZIP", "OrcaSlicer-presets-20260307-090502 (1).zip",
                                       "My presets.zip", "", "OrcaSlicer-presets-.zip");
    INFO(other);
    CHECK_FALSE(is_preset_backup_file_name(other));
}

TEST_CASE("pruning keeps the newest backups and never selects other files", "[PresetBackup]")
{
    const std::vector<std::string> files = {
        "OrcaSlicer-presets-20260101-120000.zip", "notes.txt",
        "OrcaSlicer-presets-20260301-080000.zip", "OrcaSlicer-presets-20260301-080000.zip.tmp",
        "OrcaSlicer-presets-20251231-235959.zip", "OrcaSlicer-presets-20260201-000000.zip",
        "Other-presets-20200101-000000.zip",
    };
    SECTION("the backups beyond the number kept, oldest included")
    {
        const std::vector<std::string> pruned = preset_backups_to_prune(files, 2);
        CHECK(std::set<std::string>(pruned.begin(), pruned.end()) ==
              std::set<std::string>{"OrcaSlicer-presets-20260101-120000.zip", "OrcaSlicer-presets-20251231-235959.zip"});
    }
    SECTION("nothing while no more backups than kept")
    {
        CHECK(preset_backups_to_prune(files, 4).empty());
        CHECK(preset_backups_to_prune(files, 10).empty());
    }
    SECTION("the newest backup is kept even where none are asked for")
    {
        const std::vector<std::string> pruned = preset_backups_to_prune(files, 0);
        CHECK(pruned.size() == 3);
        CHECK(std::find(pruned.begin(), pruned.end(), "OrcaSlicer-presets-20260301-080000.zip") == pruned.end());
    }
}

TEST_CASE("the backup holds each account's printer, filament and process presets and nothing else", "[PresetBackup]")
{
    for (const char* included : {"default/machine/My printer.json", "default/filament/My PLA.json", "default/process/0.2mm fine.json",
                                 "123456/filament/base/Custom root.json", "default/process/Upper case.JSON"}) {
        INFO(included);
        CHECK(is_backed_up_preset_file(included));
    }
    for (const char* excluded : {
             "default/filament/My PLA.info",             // cloud sync state
             "default/_local/bundle-id/filament/A.json", // an imported bundle
             "default/_subscribed/id/process/B.json",    // a subscribed bundle
             "default/filament/other/C.json",            // not a preset folder
             "default/printer/D.json", "default/filament.json", "default/filament/.json", "filament/E.json",
             "default/filament/base/deeper/F.json"}) {
        INFO(excluded);
        CHECK_FALSE(is_backed_up_preset_file(excluded));
    }

    ScopedTemporaryDir user("orca-preset-backup-user");
    write_file(user.path() / "default" / "filament" / "My PLA.json", "{}");
    write_file(user.path() / "default" / "filament" / "My PLA.info", "sync_info =");
    write_file(user.path() / "default" / "machine" / "base" / "Root.json", "{}");
    write_file(user.path() / "42" / "process" / "Fine.json", "{}");
    write_file(user.path() / "default" / "_local" / "b" / "filament" / "Bundle.json", "{}");
    write_file(user.path() / "user_backup.zip", "");

    std::vector<std::string> entries;
    for (const PresetBackupFile& f : collect_preset_backup_files(user.path())) {
        CHECK(fs::exists(f.path));
        entries.push_back(f.entry_name);
    }
    CHECK(entries == std::vector<std::string>{"42/process/Fine.json", "default/filament/My PLA.json", "default/machine/base/Root.json"});
}

TEST_CASE("a backup is written once per change of the presets, and the oldest beyond the number kept are deleted", "[PresetBackup]")
{
    ScopedTemporaryDir user("orca-preset-backup-user");
    ScopedTemporaryDir backups("orca-preset-backup-folder");
    write_file(user.path() / "default" / "filament" / "My PLA.json", "{\"name\": \"My PLA\"}");
    write_file(backups.path() / "notes.txt", "mine");
    write_file(backups.path() / "OrcaSlicer-presets-20200101-000000.zip", "an old backup");

    PresetBackupResult first = write_preset_backup(user.path(), backups.path(), make_time(2026, 1, 1, 10, 0, 0), 2, false);
    REQUIRE(first.status == PresetBackupResult::Status::Written);
    CHECK(fs::path(first.file).filename().string() == "OrcaSlicer-presets-20260101-100000.zip");

    // The same presets again: nothing new is written.
    const PresetBackupResult same = write_preset_backup(user.path(), backups.path(), make_time(2026, 1, 1, 10, 0, 30), 2, false);
    CHECK(same.status == PresetBackupResult::Status::Unchanged);
    CHECK(same.file == first.file);

    // A changed preset is written, and of the three backups the oldest goes; the other file stays.
    write_file(user.path() / "default" / "filament" / "My PLA.json", "{\"name\": \"My PLA\", \"changed\": 1}");
    const PresetBackupResult changed = write_preset_backup(user.path(), backups.path(), make_time(2026, 1, 1, 11, 0, 0), 2, false);
    CHECK(changed.status == PresetBackupResult::Status::Written);
    CHECK(changed.prune_errors.empty());
    CHECK(files_in(backups.path()) == std::set<std::string>{"notes.txt", "OrcaSlicer-presets-20260101-100000.zip",
                                                             "OrcaSlicer-presets-20260101-110000.zip"});

    // Asked for explicitly, a backup is written even where nothing changed.
    const PresetBackupResult forced = write_preset_backup(user.path(), backups.path(), make_time(2026, 1, 1, 12, 0, 0), 2, true);
    CHECK(forced.status == PresetBackupResult::Status::Written);
}

TEST_CASE("a backup to a folder that does not exist fails without writing", "[PresetBackup]")
{
    ScopedTemporaryDir user("orca-preset-backup-user");
    write_file(user.path() / "default" / "process" / "Fine.json", "{}");
    const fs::path missing = user.path() / "no such folder";
    const PresetBackupResult result = write_preset_backup(user.path(), missing, make_time(2026, 1, 1, 10, 0, 0), 10, false);
    CHECK(result.status == PresetBackupResult::Status::FolderMissing);
    CHECK_FALSE(fs::exists(missing));
}

TEST_CASE("with no user presets nothing is written and no backup is deleted", "[PresetBackup]")
{
    ScopedTemporaryDir user("orca-preset-backup-user");
    ScopedTemporaryDir backups("orca-preset-backup-folder");
    write_file(backups.path() / "OrcaSlicer-presets-20200101-000000.zip", "a real backup");
    write_file(backups.path() / "OrcaSlicer-presets-20200102-000000.zip", "another real backup");

    for (const bool force : {false, true}) {
        INFO("force " << force);
        const PresetBackupResult result = write_preset_backup(user.path(), backups.path(), make_time(2026, 1, 1, 10, 0, 0), 1, force);
        CHECK(result.status == PresetBackupResult::Status::NoPresets);
        CHECK(files_in(backups.path()) == std::set<std::string>{"OrcaSlicer-presets-20200101-000000.zip",
                                                                 "OrcaSlicer-presets-20200102-000000.zip"});
    }
}

TEST_CASE("the backup just written is kept even when the clock went back past the newest one", "[PresetBackup]")
{
    // The end of daylight saving time: 01:50, then the clock steps back and 01:30 comes after it.
    ScopedTemporaryDir user("orca-preset-backup-user");
    ScopedTemporaryDir backups("orca-preset-backup-folder");
    write_file(user.path() / "default" / "filament" / "My PLA.json", "{\"name\": \"My PLA\"}");
    write_file(backups.path() / "OrcaSlicer-presets-20261101-015000.zip", "the backup before the clock change");

    const PresetBackupResult result = write_preset_backup(user.path(), backups.path(), make_time(2026, 11, 1, 1, 30, 0), 1, false);
    REQUIRE(result.status == PresetBackupResult::Status::Written);
    CHECK(fs::exists(result.file));
}
