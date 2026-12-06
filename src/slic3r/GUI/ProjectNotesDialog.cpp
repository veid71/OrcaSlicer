#include "ProjectNotesDialog.hpp"

#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include <boost/locale/encoding_utf.hpp>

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

namespace {

// The notes come from the project file; wx shows text that is not valid UTF-8 as nothing at all.
std::string valid_utf8(const std::string &text) { return boost::locale::conv::utf_to_utf<char>(text, boost::locale::conv::skip); }

} // namespace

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

    m_text = new wxTextCtrl(this, wxID_ANY, from_u8(valid_utf8(wxGetApp().plater()->model().project_notes)), wxDefaultPosition,
                            wxSize(FromDIP(460), FromDIP(260)), wxTE_MULTILINE | wxTE_RICH2);
    m_initial = notes();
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
    if (!dlg.changed())
        return;
    plater->model().project_notes = dlg.notes();
    plater->set_project_notes_dirty(true);
    // Let the crash recovery backup keep the edit.
    plater->model().set_need_backup();
}

void show_project_notes_notification(const std::string &notes)
{
    Plater *plater = wxGetApp().plater();
    if (plater == nullptr)
        return;
    constexpr size_t  kPreview = 120;
    const std::string text     = valid_utf8(notes);
    std::string       preview  = text.substr(0, text.find_first_of("\r\n"));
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
