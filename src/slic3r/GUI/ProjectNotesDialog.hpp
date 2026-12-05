#pragma once

#include <string>

#include "GUI_Utils.hpp"

class wxTextCtrl;
class wxWindow;

namespace Slic3r { namespace GUI {

// Edits the notes kept with the open project (Model::project_notes), which are saved in its 3MF.
class ProjectNotesDialog : public DPIDialog
{
public:
    explicit ProjectNotesDialog(wxWindow *parent = nullptr);

    std::string notes() const;
    // Whether the user changed the notes, as notes() may differ from the project's own bytes
    // without that: text that is not valid UTF-8 is shown without its invalid bytes.
    bool        changed() const { return notes() != m_initial; }

protected:
    void on_dpi_changed(const wxRect &suggested_rect) override;

private:
    wxTextCtrl *m_text{nullptr};
    std::string m_initial;
};

// Opens the dialog and stores the edited notes in the project, marking it modified.
void edit_project_notes();

// Tells the user that the project just opened has notes, with a link that opens them.
void show_project_notes_notification(const std::string &notes);

}} // namespace Slic3r::GUI
