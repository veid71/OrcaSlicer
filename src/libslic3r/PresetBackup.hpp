#pragma once

#include <boost/filesystem/path.hpp>

#include <cstddef>
#include <ctime>
#include <string>
#include <vector>

// Backups of the user's own presets to a folder of their choice: a zip of the printer, filament and process presets in
// data_dir()/user, named after the local time it was written, of which the newest few are kept. The GUI decides when
// one is written (PresetAutoBackup); this is the part that needs no GUI.
namespace Slic3r {

// "OrcaSlicer-presets-YYYYMMDD-HHMMSS.zip" for `local_time`. The names sort in the order the backups were written.
std::string preset_backup_file_name(const std::tm& local_time);

// Whether `file_name` (a bare file name) is one preset_backup_file_name() makes. Only such files are ever pruned.
bool is_preset_backup_file_name(const std::string& file_name);

// The backups in `file_names` (bare file names of one folder, in any order) to delete so that only the newest `keep`
// remain; at least one is always kept. Names that are not backups are never returned.
std::vector<std::string> preset_backups_to_prune(std::vector<std::string> file_names, size_t keep);

// Whether the file at `relative_path` (relative to data_dir()/user, '/'-separated) is a preset the backup holds: a
// .json preset of an account folder (a cloud account's id, or "default" when signed out) in its machine, filament or
// process folder, or in that folder's base folder (presets with no parent). Bundles (_local, _subscribed) and the
// cloud sync's .info files are left out.
bool is_backed_up_preset_file(const std::string& relative_path);

struct PresetBackupFile
{
    boost::filesystem::path path;       // the file
    std::string             entry_name; // its path relative to the user folder, '/'-separated: the name in the zip
};

// The files of `user_dir` (data_dir()/user) is_backed_up_preset_file() accepts, sorted by entry name.
std::vector<PresetBackupFile> collect_preset_backup_files(const boost::filesystem::path& user_dir);

struct PresetBackupResult
{
    enum class Status {
        Written,       // a new backup was written
        Unchanged,     // the newest backup already holds these presets, byte for byte: nothing written
        FolderMissing, // the backup folder does not exist or can't be reached
        Failed,        // reading the presets, writing the zip or renaming it failed
        NoPresets,     // there are no user presets: nothing written and nothing pruned, so an empty or unreadable
                       // preset folder never rotates real backups out
    };
    Status      status = Status::Failed;
    std::string file;  // the backup written, or the newest one where unchanged
    std::string error; // what failed, in English, for the log and the warning
    std::vector<std::string> prune_errors; // backups that could not be deleted
};

// Writes a backup of `user_dir`'s presets into `folder` as preset_backup_file_name(`local_time`), through a temporary
// file renamed once complete and checked against what was meant to go in, then deletes the oldest backups beyond `keep`,
// never the one just written. Unless `force`, nothing is written where
// the newest backup in `folder` already holds the same files. Pruning runs either way. Any thread.
PresetBackupResult write_preset_backup(const boost::filesystem::path& user_dir, const boost::filesystem::path& folder,
                                       const std::tm& local_time, size_t keep, bool force);

// The local time of `t`, for preset_backup_file_name().
std::tm preset_backup_local_time(std::time_t t);

} // namespace Slic3r
