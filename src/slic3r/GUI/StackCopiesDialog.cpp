#include "StackCopiesDialog.hpp"

#include "GUI_App.hpp"
#include "I18N.hpp"
#include "format.hpp"
#include "Widgets/Button.hpp"
#include "Widgets/ComboBox.hpp"
#include "Widgets/DialogButtons.hpp"
#include "Widgets/Label.hpp"
#include "Widgets/SpinInput.hpp"

#include <wx/sizer.h>
#include <wx/stattext.h>

namespace Slic3r { namespace GUI {

namespace {
constexpr int MAX_COPIES           = 50;
constexpr int MAX_SEPARATOR_LAYERS = 10;
} // namespace

StackCopiesDialog::StackCopiesDialog(wxWindow *parent, double object_height, double layer_height, double first_layer_height,
                                     double printable_height, const std::vector<wxString> &filaments, unsigned separator_filament,
                                     unsigned object_filament)
    : DPIDialog(parent, wxID_ANY, _L("Stack Copies"), wxDefaultPosition, wxDefaultSize, wxCAPTION | wxCLOSE_BOX)
    , m_object_height(object_height)
    , m_layer_height(layer_height)
    , m_first_layer_height(first_layer_height)
    , m_printable_height(printable_height)
    , m_object_filament(object_filament)
{
    SetBackgroundColour(*wxWHITE);
    SetFont(Label::Body_14);
    auto *sizer = new wxBoxSizer(wxVERTICAL);

    auto *about = new wxStaticText(this, wxID_ANY,
                                   _L("Prints copies of this object on top of each other, each on a few layers of a filament that "
                                      "doesn't stick to the object's, such as PETG between PLA copies, so the copies come apart "
                                      "after printing. Works best for parts with a flat top and bottom."));
    about->Wrap(FromDIP(440));
    sizer->Add(about, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    auto *grid = new wxFlexGridSizer(2, FromDIP(8), FromDIP(10));
    grid->AddGrowableCol(1);

    grid->Add(new wxStaticText(this, wxID_ANY, _L("Copies in the stack:")), 0, wxALIGN_CENTER_VERTICAL);
    m_copies = new SpinInput(this, wxEmptyString, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(120), -1), 0, 2, MAX_COPIES, 2);
    grid->Add(m_copies, 0);

    grid->Add(new wxStaticText(this, wxID_ANY, _L("Separator filament:")), 0, wxALIGN_CENTER_VERTICAL);
    m_filament = new ::ComboBox(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(280), -1), 0, nullptr, wxCB_READONLY);
    for (size_t idx = 0; idx < filaments.size(); ++idx)
        // TRN In the Stack Copies dialog: %1% is a filament's number, %2% its preset name.
        m_filament->Append(format_wxstr(_L("Filament %1%: %2%"), idx + 1, filaments[idx]));
    if (!filaments.empty())
        m_filament->SetSelection(separator_filament >= 1 && separator_filament <= filaments.size() ? int(separator_filament - 1) : 0);
    grid->Add(m_filament, 1, wxEXPAND);

    grid->Add(new wxStaticText(this, wxID_ANY, _L("Separator layers:")), 0, wxALIGN_CENTER_VERTICAL);
    m_layers = new SpinInput(this, wxEmptyString, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(120), -1), 0, 1, MAX_SEPARATOR_LAYERS, 2);
    grid->Add(m_layers, 0);
    sizer->Add(grid, 0, wxEXPAND | wxALL, FromDIP(10));

    m_height = new wxStaticText(this, wxID_ANY, wxEmptyString);
    sizer->Add(m_height, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(10));

    auto *btns = new DialogButtons(this, {"OK", "Cancel"});
    m_ok       = btns->GetOK();
    btns->GetOK()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_OK); });
    btns->GetCANCEL()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CANCEL); });
    sizer->Add(btns, 0, wxEXPAND);

    for (SpinInput *spin : {m_copies, m_layers}) {
        spin->Bind(wxEVT_SPINCTRL, [this](wxCommandEvent &) { update_height(); });
        spin->Bind(EVT_SPINCTRL_TEXT, [this](wxCommandEvent &) { update_height(); });
    }
    m_filament->Bind(wxEVT_COMBOBOX, [this](wxCommandEvent &) { update_height(); });
    update_height();

    SetSizerAndFit(sizer);
    CenterOnParent();
    wxGetApp().UpdateDlgDarkUI(this);
}

StackCopiesParams StackCopiesDialog::params() const
{
    StackCopiesParams params;
    params.copies             = m_copies->GetValue();
    params.separator_filament = unsigned(std::max(0, m_filament->GetSelection()) + 1);
    params.separator_layers   = m_layers->GetValue();
    params.layer_height       = m_layer_height;
    params.first_layer_height = m_first_layer_height;
    return params;
}

void StackCopiesDialog::update_height()
{
    const StackCopiesParams params = this->params();
    const double height = stacked_height(m_object_height, params);
    const bool   fits   = m_printable_height <= 0. || height <= m_printable_height + EPSILON;
    const bool   other  = params.separator_filament != m_object_filament;
    if (!other)
        m_height->SetLabel(_L("Choose a separator filament other than the object's own: the copies would stick to it."));
    else if (m_printable_height > 0.)
        // TRN In the Stack Copies dialog: %1% and %2% are heights in millimetres.
        m_height->SetLabel(format_wxstr(fits ? _L("The stack is %1% mm high; the printer prints up to %2% mm.") :
                                               _L("The stack is %1% mm high, more than the %2% mm the printer can print."),
                                        wxString::Format("%.2f", height), wxString::Format("%.0f", m_printable_height)));
    else
        // TRN In the Stack Copies dialog: %1% is a height in millimetres.
        m_height->SetLabel(format_wxstr(_L("The stack is %1% mm high."), wxString::Format("%.2f", height)));
    const wxColour normal = wxGetApp().dark_mode() ? wxColour(0xC0, 0xC0, 0xC0) : wxColour(0x6B, 0x6B, 0x6B);
    m_height->SetForegroundColour(fits && other ? normal : wxColour(0xE1, 0x4B, 0x4B));
    m_height->Wrap(FromDIP(440));
    m_ok->Enable(fits && other);
    Layout();
}

void StackCopiesDialog::on_dpi_changed(const wxRect &)
{
    m_copies->Rescale();
    m_layers->Rescale();
    m_filament->Rescale();
    GetSizer()->SetSizeHints(this);
    Refresh();
}

}} // namespace Slic3r::GUI
