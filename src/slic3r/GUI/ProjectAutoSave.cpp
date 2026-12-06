#include "ProjectAutoSave.hpp"

#include "GLCanvas3D.hpp"
#include "GUI.hpp"
#include "GUI_App.hpp"
#include "I18N.hpp"
#include "ImGuiWrapper.hpp"
#include "MainFrame.hpp"
#include "NotificationManager.hpp"
#include "Plater.hpp"
#include "format.hpp"
#include "Gizmos/GLGizmosManager.hpp"
#include "Jobs/Worker.hpp"

#include "libslic3r/AppConfig.hpp"

#include <boost/log/trivial.hpp>

#include <wx/app.h>
#include <wx/dialog.h>
#include <wx/evtloop.h>
#include <wx/mousestate.h>
#include <wx/textctrl.h>
#include <wx/toplevel.h>
#include <wx/utils.h>
#include <wx/window.h>

#include <algorithm>

#ifdef _WIN32
#include <windows.h>
#endif

namespace Slic3r { namespace GUI {

ProjectAutoSaveAction project_auto_save_action(const ProjectAutoSaveState& state)
{
    // Only a project Save writes without asking: never an untitled one, which would need a Save As dialog. An opened 3MF
    // file - this Orca's, another slicer's, downloaded - is overwritten only once Save or Save As has written it.
    if (!state.enabled || !state.has_file || !state.own_file || state.preview_only || !state.dirty)
        return ProjectAutoSaveAction::Nothing;
    if (state.modal_open || state.interacting || state.saving)
        return ProjectAutoSaveAction::Later;
    return ProjectAutoSaveAction::Save;
}

int project_auto_save_interval(const std::string& stored)
{
    long minutes = 0;
    if (!wxString::FromUTF8(stored).ToLong(&minutes))
        return AUTO_SAVE_INTERVAL_DEFAULT;
    return int(std::clamp<long>(minutes, AUTO_SAVE_INTERVAL_MIN, AUTO_SAVE_INTERVAL_MAX));
}

namespace {

// A modal dialog or a nested event loop runs. Orca's dialogs are wx modal ones; a native message box or file dialog
// runs its own loop, in which the timer still fires, and disables the main window natively (Windows) or is on the
// modal stack (macOS).
bool modal_open(MainFrame& frame)
{
    if (!frame.IsEnabled())
        return true;
#ifdef _WIN32
    if (!::IsWindowEnabled(static_cast<HWND>(frame.GetHWND())))
        return true;
#endif
#ifdef __WXOSX__
    if (wxDialog::OSXHasModalDialogsOpen())
        return true;
#endif
    if (const wxEventLoopBase* loop = wxEventLoopBase::GetActive();
        loop != nullptr && (loop != wxTheApp->GetMainLoop() || loop->IsYielding()))
        return true;
    for (wxWindow* window : wxTopLevelWindows)
        if (const auto* dialog = dynamic_cast<wxDialog*>(window); dialog != nullptr && dialog->IsModal())
            return true;
    const ImGuiWrapper* imgui = wxGetApp().imgui();
    return imgui != nullptr && imgui->modal_popup_open();
}

// The user is in the middle of something a save would cut into, as far as it can be told cheaply.
bool interacting(Plater& plater)
{
    const wxMouseState mouse = wxGetMouseState();
    if (mouse.LeftIsDown() || mouse.MiddleIsDown() || mouse.RightIsDown())
        return true;
    if (GLCanvas3D* canvas = plater.get_view3D_canvas3D(); canvas != nullptr) {
        if (canvas->get_gizmos_manager().get_current_type() != GLGizmosManager::Undefined || canvas->is_mouse_dragging() ||
            canvas->is_dragging())
            return true;
    }
    if (const ImGuiWrapper* imgui = wxGetApp().imgui(); imgui != nullptr && imgui->text_input_active())
        return true;
    // A field being typed in has not committed its value yet.
    if (const auto* text = dynamic_cast<wxTextCtrl*>(wxWindow::FindFocus()); text != nullptr && text->IsEditable() && text->IsModified())
        return true;
    return !plater.get_ui_job_worker().is_idle();
}

NotificationManager* notifications()
{
    Plater* plater = wxGetApp().plater();
    return plater != nullptr ? plater->get_notification_manager() : nullptr;
}

} // namespace

ProjectAutoSave::ProjectAutoSave()
{
    m_timer.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { on_tick(); });
}

ProjectAutoSave::~ProjectAutoSave() { stop(); }

void ProjectAutoSave::apply_settings()
{
    const AppConfig* config = wxGetApp().app_config;
    if (config == nullptr || !config->get_bool(AUTO_SAVE_PROJECT_KEY)) {
        stop();
        return;
    }
    const int minutes = project_auto_save_interval(config->get(AUTO_SAVE_PROJECT_INTERVAL_KEY));
    // A running timer keeps its phase unless the interval changed.
    if (m_timer.IsRunning() && minutes == m_interval_minutes)
        return;
    m_interval_minutes = m_timer.Start(minutes * 60 * 1000) ? minutes : 0;
    if (m_interval_minutes == 0)
        BOOST_LOG_TRIVIAL(warning) << "Project auto-save: the timer could not be started";
}

void ProjectAutoSave::stop()
{
    m_timer.Stop();
    m_interval_minutes = 0;
}

void ProjectAutoSave::on_tick()
{
    if (!wxTheApp || wxGetApp().is_closing())
        return;
    MainFrame* frame  = wxGetApp().mainframe;
    Plater*    plater = wxGetApp().plater();
    if (frame == nullptr || plater == nullptr)
        return;

    ProjectAutoSaveState state;
    state.enabled      = wxGetApp().app_config->get_bool(AUTO_SAVE_PROJECT_KEY);
    state.has_file     = !plater->get_project_filename(".3mf").IsEmpty();
    state.own_file     = plater->is_project_file_own();
    state.preview_only = plater->only_gcode_mode() || plater->using_exported_file();
    state.dirty        = plater->is_project_dirty();
    state.modal_open   = modal_open(*frame);
    state.interacting  = interacting(*plater);
    state.saving       = plater->is_saving_project();

    // Saved some other way since a problem was reported: the problem is gone.
    if (!state.dirty)
        clear_problem();

    const ProjectAutoSaveAction action = project_auto_save_action(state);
    if (action != ProjectAutoSaveAction::Save) {
        if (action == ProjectAutoSaveAction::Later)
            BOOST_LOG_TRIVIAL(info) << "Project auto-save: busy, trying again at the next tick";
        return;
    }

    const wxString file = plater->get_project_filename(".3mf");
    switch (plater->save_project_quietly()) {
    case Plater::QuietSaveResult::Saved:
        BOOST_LOG_TRIVIAL(info) << "Project auto-save: saved " << into_u8(file);
        clear_problem();
        if (NotificationManager* nm = notifications())
            nm->push_notification(NotificationType::ProjectAutoSaved, NotificationManager::NotificationLevel::RegularNotificationLevel,
                                  _u8L("Project saved automatically."));
        break;
    case Plater::QuietSaveResult::NotOwnFile:
        // Checked above already; nothing to tell the user, who saves such a file from the File menu.
        BOOST_LOG_TRIVIAL(info) << "Project auto-save: not saving " << into_u8(file) << ", which was not opened as a project";
        break;
    case Plater::QuietSaveResult::NeedsConfirmation:
        BOOST_LOG_TRIVIAL(info) << "Project auto-save: Save would ask first, not saving " << into_u8(file);
        report_problem(_u8L("The project was not saved automatically: some of its settings refer to plugins that can't be "
                            "identified on this computer. Save it from the File menu to choose whether to keep them."));
        break;
    case Plater::QuietSaveResult::Failed:
        BOOST_LOG_TRIVIAL(warning) << "Project auto-save: failed to write " << into_u8(file);
        // TRN %1% is the path of the project file.
        report_problem(format(_u8L("The project could not be saved automatically to \"%1%\". Check that the folder exists and "
                                   "that no other program has the file open. Auto-save will try again later."),
                              into_u8(file)));
        break;
    }
}

void ProjectAutoSave::report_problem(const std::string& message)
{
    if (m_problem_shown)
        return;
    NotificationManager* nm = notifications();
    if (nm == nullptr)
        return;
    nm->push_notification(NotificationType::ProjectAutoSaveFailed, NotificationManager::NotificationLevel::WarningNotificationLevel, message);
    m_problem_shown = true;
}

void ProjectAutoSave::clear_problem()
{
    if (!m_problem_shown)
        return;
    m_problem_shown = false;
    if (NotificationManager* nm = notifications())
        nm->close_notification_of_type(NotificationType::ProjectAutoSaveFailed);
}

}} // namespace Slic3r::GUI
