#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <string>

#include "slic3r/GUI/ProjectAutoSave.hpp"

using Slic3r::GUI::project_auto_save_action;
using Slic3r::GUI::project_auto_save_interval;
using Slic3r::GUI::ProjectAutoSaveAction;
using Slic3r::GUI::ProjectAutoSaveState;

namespace {

// A named, changed project with nothing in the way: the one state that saves.
ProjectAutoSaveState ready()
{
    ProjectAutoSaveState state;
    state.enabled  = true;
    state.has_file = true;
    state.own_file = true;
    state.dirty    = true;
    return state;
}

} // namespace

TEST_CASE("a changed project with a file and nothing in the way is saved", "[ProjectAutoSave]")
{
    CHECK(project_auto_save_action(ready()) == ProjectAutoSaveAction::Save);
}

TEST_CASE("a project the auto-save may not or need not save is left alone", "[ProjectAutoSave]")
{
    ProjectAutoSaveState state = ready();
    const int            which = GENERATE(0, 1, 2, 3, 4);
    switch (which) {
    case 0: state.enabled = false; break;     // the preference is off
    case 1: state.has_file = false; break;    // untitled: Save would ask for a file
    case 2: state.preview_only = true; break; // a G-code preview, which Save does not write
    case 3: state.dirty = false; break;       // nothing changed since the last save
    case 4: state.own_file = false; break;    // an opened file not yet saved in this session, which only Save overwrites
    }
    INFO("case " << which);
    CHECK(project_auto_save_action(state) == ProjectAutoSaveAction::Nothing);

    // Being busy as well changes nothing: there is still nothing to save.
    state.modal_open = true;
    CHECK(project_auto_save_action(state) == ProjectAutoSaveAction::Nothing);
}

TEST_CASE("a due save waits while a dialog, an interaction or another save is in progress", "[ProjectAutoSave]")
{
    ProjectAutoSaveState state = ready();
    const int            which = GENERATE(0, 1, 2);
    switch (which) {
    case 0: state.modal_open = true; break;
    case 1: state.interacting = true; break;
    case 2: state.saving = true; break;
    }
    INFO("case " << which);
    CHECK(project_auto_save_action(state) == ProjectAutoSaveAction::Later);
}

TEST_CASE("the stored interval is read in whole minutes within its range", "[ProjectAutoSave]")
{
    using namespace Slic3r::GUI;
    CHECK(project_auto_save_interval("5") == 5);
    CHECK(project_auto_save_interval("1") == AUTO_SAVE_INTERVAL_MIN);
    CHECK(project_auto_save_interval("60") == AUTO_SAVE_INTERVAL_MAX);
    // Out of range: the nearest bound.
    CHECK(project_auto_save_interval("0") == AUTO_SAVE_INTERVAL_MIN);
    CHECK(project_auto_save_interval("-3") == AUTO_SAVE_INTERVAL_MIN);
    CHECK(project_auto_save_interval("600") == AUTO_SAVE_INTERVAL_MAX);
    // Not a whole number: the default.
    CHECK(project_auto_save_interval("") == AUTO_SAVE_INTERVAL_DEFAULT);
    CHECK(project_auto_save_interval("abc") == AUTO_SAVE_INTERVAL_DEFAULT);
    CHECK(project_auto_save_interval("2.5") == AUTO_SAVE_INTERVAL_DEFAULT);
}
