#pragma once

#include <wx/string.h>
#include <wx/timer.h>

#include <string>

namespace Slic3r { namespace GUI {

// The preference keys and the interval's bounds, in minutes.
constexpr const char* AUTO_SAVE_PROJECT_KEY          = "auto_save_project";
constexpr const char* AUTO_SAVE_PROJECT_INTERVAL_KEY = "auto_save_project_interval";
constexpr int         AUTO_SAVE_INTERVAL_DEFAULT     = 5;
constexpr int         AUTO_SAVE_INTERVAL_MIN         = 1;
constexpr int         AUTO_SAVE_INTERVAL_MAX         = 60;

// What the auto-save timer finds when it ticks.
struct ProjectAutoSaveState
{
    bool enabled      = false; // the "Auto-save project" preference
    bool has_file     = false; // the project was loaded from or saved to a project file, so Save writes it without asking
    bool own_file     = false; // that file was opened as an Orca project or written by Save: not a 3MF opened as a model
    bool preview_only = false; // a G-code file or an exported .gcode.3mf is shown, which Save does not write
    bool dirty        = false; // the project has changes Save would write
    bool modal_open   = false; // a modal dialog, native or not, or a nested event loop is running
    bool interacting  = false; // a gizmo is open, a mouse button is down, a text is being edited or a UI job runs
    bool saving       = false; // another save is writing a project file
};

enum class ProjectAutoSaveAction
{
    Save,    // save now
    Nothing, // nothing the auto-save may save: an untitled, clean or preview-only project, a file opened as a model, or
             // the preference is off
    Later,   // a save is due but the user is busy or another save runs: the next tick tries again
};

// Whether a tick saves the project now. A tick that cannot save does nothing; the timer's next tick decides again, so
// blocked saves never pile up.
ProjectAutoSaveAction project_auto_save_action(const ProjectAutoSaveState& state);

// The minutes between auto-saves for the stored interval: clamped to AUTO_SAVE_INTERVAL_MIN..MAX, the default where it
// is no whole number.
int project_auto_save_interval(const std::string& stored);

// Saves the open project to its own file every few minutes, as Save does, while the preference is on. Owned by the main
// frame, which stops it on shutdown. UI thread only.
class ProjectAutoSave
{
public:
    ProjectAutoSave();
    ~ProjectAutoSave();
    ProjectAutoSave(const ProjectAutoSave&)            = delete;
    ProjectAutoSave& operator=(const ProjectAutoSave&) = delete;

    // Starts the timer, restarts it with a new interval, or stops it, as the preferences say.
    void apply_settings();
    void stop();

private:
    void on_tick();
    // Shows `message` as a warning, once until a save succeeds or the project is clean.
    void report_problem(const std::string& message);
    void clear_problem();

    wxTimer m_timer;
    int     m_interval_minutes = 0; // the running timer's interval, 0 while stopped
    bool    m_problem_shown    = false;
};

}} // namespace Slic3r::GUI
