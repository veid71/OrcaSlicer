#pragma once

#include "libslic3r/PresetBackup.hpp"

#include <wx/timer.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Slic3r { namespace GUI {

class Worker;

// The preference keys, and the bounds of the number of backups kept.
constexpr const char* PRESET_BACKUP_KEY          = "preset_backup";
constexpr const char* PRESET_BACKUP_FOLDER_KEY   = "preset_backup_folder";
constexpr const char* PRESET_BACKUP_KEEP_KEY     = "preset_backup_keep";
constexpr int         PRESET_BACKUP_KEEP_DEFAULT = 10;
constexpr int         PRESET_BACKUP_KEEP_MIN     = 1;
constexpr int         PRESET_BACKUP_KEEP_MAX     = 100;
// How long after the last change to a user preset the backup is written, so that a burst of saves (a rename is a save
// and a delete, a cloud sync saves many) writes one backup.
constexpr int         PRESET_BACKUP_DELAY_MS     = 10 * 1000;

// The number of backups to keep for the stored value: clamped to PRESET_BACKUP_KEEP_MIN..MAX, the default where it is
// no whole number.
int preset_backup_keep(const std::string& stored);

// Backs up the user's own presets (write_preset_backup()) to the folder chosen in Preferences, a while after a user
// preset was saved, renamed or deleted, and when asked to from Preferences. The zip is written on a worker thread, as
// the folder may be a slow network share. A failure shows one warning notification until a backup succeeds; a backup
// that succeeds is only logged. Owned by the main frame, which stops it on shutdown. UI thread only.
class PresetAutoBackup
{
public:
    using Done = std::function<void(const PresetBackupResult&)>;

    PresetAutoBackup();
    ~PresetAutoBackup();
    PresetAutoBackup(const PresetAutoBackup&)            = delete;
    PresetAutoBackup& operator=(const PresetAutoBackup&) = delete;

    // Follows the preferences: while the backup is on and has a folder, changes to user presets schedule a backup, and
    // one is scheduled now, which writes nothing where the newest backup already holds the presets (changes made just
    // before the last session ended, or while the backup was off, are backed up this way).
    void apply_settings();
    // A user preset's file changed: backs up PRESET_BACKUP_DELAY_MS after the last such call, if the backup is on.
    void schedule();
    // Writes a backup now, even where the newest one holds the same presets, whether or not the automatic backup is
    // on, and calls `done` with the result on the UI thread.
    void back_up_now(Done done);
    void stop();

private:
    void start(bool force, std::vector<Done> done);
    void finished(const PresetBackupResult& result, const std::string& folder, const std::vector<Done>& done);
    void report_problem(const std::string& message);
    void clear_problem();

    wxTimer                 m_delay; // the debounce of schedule()
    wxTimer                 m_poll;  // delivers the worker's result while a backup runs
    std::unique_ptr<Worker> m_worker;
    bool                    m_running = false;
    // Asked for while a backup ran: another one follows it.
    bool                    m_again       = false;
    bool                    m_again_force = false;
    std::vector<Done>       m_again_done;
    bool                    m_problem_shown = false;
    bool                    m_stopped       = false;
};

}} // namespace Slic3r::GUI
