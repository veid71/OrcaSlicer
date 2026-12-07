#include "PresetAutoBackup.hpp"

#include "GUI_App.hpp"
#include "I18N.hpp"
#include "MainFrame.hpp"
#include "NotificationManager.hpp"
#include "Plater.hpp"
#include "format.hpp"
#include "Jobs/BoostThreadWorker.hpp"
#include "Jobs/Job.hpp"
#include "Jobs/Worker.hpp"

#include "libslic3r/AppConfig.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/Utils.hpp"

#include <boost/filesystem/path.hpp>
#include <boost/log/trivial.hpp>

#include <wx/app.h>
#include <wx/string.h>

#include <algorithm>
#include <ctime>
#include <exception>
#include <iterator>
#include <memory>
#include <utility>

namespace Slic3r { namespace GUI {

int preset_backup_keep(const std::string& stored)
{
    long count = 0;
    if (!wxString::FromUTF8(stored).ToLong(&count))
        return PRESET_BACKUP_KEEP_DEFAULT;
    return int(std::clamp<long>(count, PRESET_BACKUP_KEEP_MIN, PRESET_BACKUP_KEEP_MAX));
}

namespace {

// How often the result of a running backup is looked for.
constexpr int POLL_MS = 250;

// Preset::save() and Preset::remove_files() call this on whichever thread saved, the preset sync's included.
void user_preset_files_changed()
{
    if (wxTheApp == nullptr)
        return;
    wxTheApp->CallAfter([] {
        if (wxTheApp == nullptr || wxGetApp().is_closing())
            return;
        if (MainFrame* frame = wxGetApp().mainframe)
            frame->preset_backup().schedule();
    });
}

bool backup_on(const AppConfig& config)
{
    return config.get_bool(PRESET_BACKUP_KEY) && !config.get(PRESET_BACKUP_FOLDER_KEY).empty();
}

NotificationManager* notifications()
{
    Plater* plater = wxGetApp().plater();
    return plater != nullptr ? plater->get_notification_manager() : nullptr;
}

} // namespace

PresetAutoBackup::PresetAutoBackup()
{
    m_delay.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { start(false, {}); });
    m_poll.Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
        if (m_worker)
            m_worker->process_events();
    });
}

PresetAutoBackup::~PresetAutoBackup() { stop(); }

void PresetAutoBackup::apply_settings()
{
    const AppConfig* config = wxGetApp().app_config;
    if (m_stopped || config == nullptr || !backup_on(*config)) {
        set_user_preset_files_changed_hook(nullptr);
        m_delay.Stop();
        // A problem with a backup that is now off, or goes to another folder, is no longer current.
        clear_problem();
        return;
    }
    set_user_preset_files_changed_hook(&user_preset_files_changed);
    clear_problem();
    schedule();
}

void PresetAutoBackup::schedule()
{
    const AppConfig* config = wxGetApp().app_config;
    if (m_stopped || config == nullptr || !backup_on(*config))
        return;
    m_delay.StartOnce(PRESET_BACKUP_DELAY_MS);
}

void PresetAutoBackup::back_up_now(Done done)
{
    std::vector<Done> callbacks;
    if (done)
        callbacks.push_back(std::move(done));
    start(true, std::move(callbacks));
}

void PresetAutoBackup::start(bool force, std::vector<Done> done)
{
    if (m_stopped)
        return;
    if (m_running) {
        // The presets may have changed after the running backup read them.
        m_again       = true;
        m_again_force = m_again_force || force;
        std::move(done.begin(), done.end(), std::back_inserter(m_again_done));
        return;
    }
    m_delay.Stop();

    const AppConfig&  config = *wxGetApp().app_config;
    const std::string folder = config.get(PRESET_BACKUP_FOLDER_KEY);
    // An automatic backup that was turned off while it waited.
    if (!force && !backup_on(config))
        return;
    if (folder.empty()) {
        PresetBackupResult result;
        result.status = PresetBackupResult::Status::FolderMissing;
        result.error  = "no backup folder is chosen";
        for (const Done& d : done)
            d(result);
        return;
    }

    if (!m_worker)
        m_worker = std::make_unique<BoostThreadWorker>(nullptr, "preset_backup");

    const boost::filesystem::path user_dir = boost::filesystem::path(data_dir()) / PRESET_USER_DIR;
    const std::tm                 now      = preset_backup_local_time(std::time(nullptr));
    const size_t                  keep     = size_t(preset_backup_keep(config.get(PRESET_BACKUP_KEEP_KEY)));
    auto                          result   = std::make_shared<PresetBackupResult>();

    m_running = true;
    const bool queued = queue_job(
        *m_worker,
        [result, user_dir, folder, now, keep, force](Job::Ctl&) {
            *result = write_preset_backup(user_dir, boost::filesystem::path(folder), now, keep, force);
        },
        [this, result, folder, done](bool, std::exception_ptr& eptr) {
            if (eptr) {
                try {
                    std::rethrow_exception(eptr);
                } catch (const std::exception& ex) {
                    result->status = PresetBackupResult::Status::Failed;
                    result->error  = ex.what();
                } catch (...) {
                    result->status = PresetBackupResult::Status::Failed;
                }
                eptr = nullptr;
            }
            finished(*result, folder, done);
        });
    if (!queued) {
        m_running = false;
        BOOST_LOG_TRIVIAL(error) << "Preset backup: the job could not be queued";
        PresetBackupResult failed;
        failed.error = "the backup could not be started";
        for (const Done& d : done)
            d(failed);
        return;
    }
    m_poll.Start(POLL_MS);
}

void PresetAutoBackup::finished(const PresetBackupResult& result, const std::string& folder, const std::vector<Done>& done)
{
    m_running = false;
    m_poll.Stop();
    if (m_stopped)
        return;

    for (const std::string& error : result.prune_errors)
        BOOST_LOG_TRIVIAL(warning) << "Preset backup: could not delete the old backup " << error;
    switch (result.status) {
    case PresetBackupResult::Status::Written:
        BOOST_LOG_TRIVIAL(info) << "Preset backup: wrote " << result.file;
        clear_problem();
        break;
    case PresetBackupResult::Status::Unchanged:
        BOOST_LOG_TRIVIAL(info) << "Preset backup: the presets are unchanged since " << result.file;
        clear_problem();
        break;
    case PresetBackupResult::Status::NoPresets:
        BOOST_LOG_TRIVIAL(info) << "Preset backup: there are no user presets to back up";
        clear_problem();
        break;
    case PresetBackupResult::Status::FolderMissing:
        BOOST_LOG_TRIVIAL(warning) << "Preset backup: the folder " << folder << " can't be reached: " << result.error;
        // TRN %1% is the path of a folder, often on a network drive.
        report_problem(format(_u8L("Your presets could not be backed up: the backup folder \"%1%\" can't be reached. Check that "
                                   "it exists and, for a network folder, that the network is available. The backup is tried "
                                   "again at the next change to a preset."),
                              folder));
        break;
    case PresetBackupResult::Status::Failed:
        BOOST_LOG_TRIVIAL(warning) << "Preset backup: writing to " << folder << " failed: " << result.error;
        // TRN %1% is the path of a folder, %2% the reason the system gave, in English.
        report_problem(format(_u8L("Your presets could not be backed up to \"%1%\": %2%. The backup is tried again at the next "
                                   "change to a preset."),
                              folder, result.error));
        break;
    }
    for (const Done& d : done)
        d(result);

    if (m_again) {
        const bool        force     = m_again_force;
        std::vector<Done> callbacks = std::move(m_again_done);
        m_again       = false;
        m_again_force = false;
        m_again_done.clear();
        if (force)
            start(true, std::move(callbacks));
        else
            schedule();
    }
}

void PresetAutoBackup::stop()
{
    m_stopped = true;
    set_user_preset_files_changed_hook(nullptr);
    m_delay.Stop();
    m_poll.Stop();
    // Waits a bounded time for a backup that is being written.
    m_worker.reset();
}

void PresetAutoBackup::report_problem(const std::string& message)
{
    if (m_problem_shown)
        return;
    NotificationManager* nm = notifications();
    if (nm == nullptr)
        return;
    nm->push_notification(NotificationType::PresetBackupFailed, NotificationManager::NotificationLevel::WarningNotificationLevel, message);
    m_problem_shown = true;
}

void PresetAutoBackup::clear_problem()
{
    if (!m_problem_shown)
        return;
    m_problem_shown = false;
    if (NotificationManager* nm = notifications())
        nm->close_notification_of_type(NotificationType::PresetBackupFailed);
}

}} // namespace Slic3r::GUI
