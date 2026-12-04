#include "ProjectNotesDialog.hpp"

#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include "libslic3r/Model.hpp"

#include "GUI.hpp"
#include "GUI_App.hpp"
#include "I18N.hpp"
#include "MainFrame.hpp"
#include "NotificationManager.hpp"
#include "Plater.hpp"
#include "format.hpp"
#include "Widgets/DialogButtons.hpp"
#include "Widgets/Label.hpp"

namespace Slic3r { namespace GUI {

ProjectNotesDialog::ProjectNotesDialog(wxWindow *parent)
    : DPIDialog(parent ? parent : static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("Project Notes"), wxDefaultPosition, wxDefaultSize,
                wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
{
    SetBackgroundColour(*wxWHITE);
    SetFont(Label::Body_14);

    auto *sizer = new wxBoxSizer(wxVERTICAL);

    auto *hint = new wxStaticText(this, wxID_ANY, _L("These notes are saved in the project file, for example the material, nozzle and what worked."));
    hint->Wrap(FromDIP(460));
    sizer->Add(hint, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    m_text = new wxTextCtrl(this, wxID_ANY, from_u8(wxGetApp().plater()->model().project_notes), wxDefaultPosition, wxSize(FromDIP(460), FromDIP(260)),
                            wxTE_MULTILINE | wxTE_RICH2);
    sizer->Add(m_text, 1, wxEXPAND | wxALL, FromDIP(10));

    auto *btns = new DialogButtons(this, {"OK", "Cancel"});
    btns->GetOK()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_OK); });
    btns->GetCANCEL()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CANCEL); });
    sizer->Add(btns, 0, wxEXPAND);

    SetSizerAndFit(sizer);
    CenterOnParent();
    m_text->SetFocus();
    m_text->SetInsertionPointEnd();
    wxGetApp().UpdateDlgDarkUI(this);
}

std::string ProjectNotesDialog::notes() const { return into_u8(m_text->GetValue()); }

void ProjectNotesDialog::on_dpi_changed(const wxRect &)
{
    m_text->SetMinSize(wxSize(FromDIP(460), FromDIP(260)));
    GetSizer()->SetSizeHints(this);
    Refresh();
}

void edit_project_notes()
{
    Plater *plater = wxGetApp().plater();
    if (plater == nullptr)
        return;
    ProjectNotesDialog dlg;
    if (dlg.ShowModal() != wxID_OK)
        return;
    std::string notes = dlg.notes();
    if (notes == plater->model().project_notes)
        return;
    plater->model().project_notes = std::move(notes);
    plater->set_plater_dirty(true);
}

void show_project_notes_notification(const std::string &notes)
{
    Plater *plater = wxGetApp().plater();
    if (plater == nullptr)
        return;
    constexpr size_t kPreview = 120;
    std::string      preview  = notes.substr(0, notes.find_first_of("\r\n"));
    if (preview.size() > kPreview) {
        // Back to the start of a UTF-8 character, so the cut does not split one.
        size_t cut = kPreview;
        while (cut > 0 && (static_cast<unsigned char>(preview[cut]) & 0xC0) == 0x80)
            --cut;
        preview = preview.substr(0, cut) + "...";
    }
    plater->get_notification_manager()->push_notification(NotificationType::CustomNotification,
                                                          NotificationManager::NotificationLevel::RegularNotificationLevel,
                                                          format(_u8L("This project has notes: %1%"), preview), _u8L("Open notes"),
                                                          [](wxEvtHandler *) {
                                                              wxGetApp().CallAfter([]() { edit_project_notes(); });
                                                              return true;
                                                          });
}

}} // namespace Slic3r::GUI
