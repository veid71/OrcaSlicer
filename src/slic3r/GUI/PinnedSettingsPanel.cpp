#include "PinnedSettingsPanel.hpp"

#include <exception>

#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include "libslic3r/PrintConfig.hpp"

#include "ActionRegistry.hpp"
#include "GUI.hpp"
#include "GUI_App.hpp"
#include "I18N.hpp"
#include "MainFrame.hpp"
#include "MsgDialog.hpp"
#include "OptionStateRegistry.hpp"
#include "Tab.hpp"
#include "Widgets/CheckBox.hpp"
#include "Widgets/ComboBox.hpp"
#include "Widgets/Label.hpp"
#include "Widgets/TextInput.hpp"
#include "format.hpp"

namespace Slic3r { namespace GUI {

namespace {

// Speed Dial pins of settings are "orca_setting:<opt_key>:<Preset::Type>" (ActionRegistry's SettingAction).
std::vector<std::pair<std::string, Preset::Type>> pinned_settings()
{
    static const std::string                          prefix = "orca_setting:";
    std::vector<std::pair<std::string, Preset::Type>> out;
    for (const std::string &id : wxGetApp().action_registry().favourite_ids()) {
        if (id.rfind(prefix, 0) != 0)
            continue;
        const size_t colon = id.rfind(':');
        if (colon == std::string::npos || colon <= prefix.size())
            continue;
        const std::string key = id.substr(prefix.size(), colon - prefix.size());
        int               type = Preset::TYPE_INVALID;
        try {
            type = std::stoi(id.substr(colon + 1));
        } catch (const std::exception &) {
            continue;
        }
        if (print_config_def.get(key) != nullptr && (type == Preset::TYPE_PRINT || type == Preset::TYPE_FILAMENT || type == Preset::TYPE_PRINTER))
            out.emplace_back(key, Preset::Type(type));
    }
    return out;
}

std::string current_value(const std::string &key, Preset::Type type)
{
    Tab *tab = wxGetApp().get_tab(type);
    if (tab == nullptr || tab->get_config() == nullptr)
        return {};
    const ConfigOption *opt = tab->get_config()->option(key);
    return opt == nullptr ? std::string() : opt->serialize();
}

} // namespace

PinnedSettingsPanel::PinnedSettingsPanel(wxWindow *parent) : wxPanel(parent, wxID_ANY)
{
    SetBackgroundColour(parent->GetBackgroundColour());
    auto *sizer = new wxBoxSizer(wxVERTICAL);
    m_title     = new wxStaticText(this, wxID_ANY, _L("Pinned settings"));
    m_title->SetFont(Label::Head_14);
    m_title->SetToolTip(_L("Settings pinned as favourites in the Speed Dial. Unpin them there to remove them from here."));
    sizer->Add(m_title, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(10));
    m_grid = new wxFlexGridSizer(2, FromDIP(4), FromDIP(8));
    m_grid->AddGrowableCol(1, 1);
    sizer->Add(m_grid, 0, wxEXPAND | wxALL, FromDIP(10));
    SetSizer(sizer);
    Hide();
    request_refresh();
}

void PinnedSettingsPanel::request_refresh()
{
    if (m_refresh_pending)
        return;
    m_refresh_pending = true;
    // Coalesces the bursts of config changes one edit produces into one pass.
    CallAfter([this]() {
        m_refresh_pending = false;
        refresh();
    });
}

void PinnedSettingsPanel::refresh()
{
    auto pins = pinned_settings();
    if (pins != m_pins)
        rebuild(pins);
    update_values();
}

void PinnedSettingsPanel::rebuild(const std::vector<std::pair<std::string, Preset::Type>> &pins)
{
    m_pins = pins;
    m_rows.clear();
    m_grid->Clear(true);

    for (const auto &[key, type] : pins) {
        const ConfigOptionDef *def = print_config_def.get(key);
        Row                    row{key, type};
        wxString               label = _L(def->label.empty() ? key.c_str() : def->label.c_str());
        if (!def->sidetext.empty())
            label += " (" + _L(def->sidetext.c_str()) + ")";
        row.label = new wxStaticText(this, wxID_ANY, label);
        row.label->SetToolTip(_L(def->tooltip.c_str()));

        if (def->type == coBool || def->type == coBools) {
            auto *cb = new ::CheckBox(this);
            cb->Bind(wxEVT_TOGGLEBUTTON, [this, key = key, cb](wxCommandEvent &e) {
                e.Skip();
                for (const Row &r : m_rows)
                    if (r.opt_key == key)
                        apply(r, cb->GetValue() ? "1" : "0");
            });
            row.editor = cb;
        } else if (def->type == coEnum && !def->enum_values.empty()) {
            auto *combo = new ::ComboBox(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(120), -1), 0, nullptr, wxCB_READONLY);
            for (size_t i = 0; i < def->enum_values.size(); ++i)
                combo->Append(i < def->enum_labels.size() ? _L(def->enum_labels[i].c_str()) : from_u8(def->enum_values[i]));
            combo->Bind(wxEVT_COMBOBOX, [this, key = key, combo](wxCommandEvent &) {
                const ConfigOptionDef *d   = print_config_def.get(key);
                const int              sel = combo->GetSelection();
                if (d == nullptr || sel < 0 || size_t(sel) >= d->enum_values.size())
                    return;
                for (const Row &r : m_rows)
                    if (r.opt_key == key)
                        apply(r, d->enum_values[sel]);
            });
            row.editor = combo;
        } else {
            auto *input  = new ::TextInput(this, wxEmptyString, "", "", wxDefaultPosition, wxSize(FromDIP(120), -1), wxTE_PROCESS_ENTER);
            auto  commit = [this, key = key, input]() {
                const std::string value = into_u8(input->GetTextCtrl()->GetValue());
                for (const Row &r : m_rows)
                    if (r.opt_key == key && value != current_value(r.opt_key, r.type))
                        apply(r, value);
            };
            input->GetTextCtrl()->Bind(wxEVT_TEXT_ENTER, [commit](wxCommandEvent &) { commit(); });
            input->GetTextCtrl()->Bind(wxEVT_KILL_FOCUS, [commit](wxFocusEvent &e) {
                e.Skip();
                commit();
            });
            row.editor = input;
        }
        m_grid->Add(row.label, 0, wxALIGN_CENTER_VERTICAL);
        m_grid->Add(row.editor, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);
        m_rows.push_back(row);
    }

    Show(!m_rows.empty());
    wxGetApp().UpdateDarkUIWin(this);
    if (GetParent() != nullptr) {
        GetParent()->Layout();
        GetParent()->FitInside();
    }
}

void PinnedSettingsPanel::update_values()
{
    for (const Row &row : m_rows) {
        const std::string value = current_value(row.opt_key, row.type);
        if (auto *cb = dynamic_cast<::CheckBox *>(row.editor)) {
            cb->SetValue(!value.empty() && value[0] == '1');
        } else if (auto *combo = dynamic_cast<::ComboBox *>(row.editor)) {
            const ConfigOptionDef *def = print_config_def.get(row.opt_key);
            for (size_t i = 0; def != nullptr && i < def->enum_values.size(); ++i)
                if (def->enum_values[i] == value)
                    combo->SetSelection(int(i));
        } else if (auto *input = dynamic_cast<::TextInput *>(row.editor)) {
            // Leave the text alone while the user types in it.
            if (!input->GetTextCtrl()->HasFocus())
                input->GetTextCtrl()->ChangeValue(from_u8(value));
        }

        // Mirror the settings tab: greyed out with its reason while the current configuration disables it.
        Tab            *tab    = wxGetApp().get_tab(row.type);
        const wxString *reason = tab != nullptr ? tab->option_state_registry().disabled_reason(row.opt_key) : nullptr;
        if (reason == nullptr && tab != nullptr)
            reason = tab->option_state_registry().hidden_reason(row.opt_key);
        row.editor->Enable(reason == nullptr);
        const ConfigOptionDef *def     = print_config_def.get(row.opt_key);
        wxString               tooltip = def != nullptr ? _L(def->tooltip.c_str()) : wxString();
        if (reason != nullptr)
            tooltip = *reason + "\n\n" + tooltip;
        row.editor->SetToolTip(tooltip);
    }
}

void PinnedSettingsPanel::apply(const Row &row, const std::string &value)
{
    // Deferred: edits arrive from focus and toggle handlers, which must not open a dialog or rebuild the
    // rows on their own stack. Captures by value, as the rows may be rebuilt before it runs.
    CallAfter([this, key = row.opt_key, type = row.type, value]() {
        Tab *tab = wxGetApp().get_tab(type);
        if (tab == nullptr)
            return;
        try {
            tab->apply_preset_config_value(key, value);
        } catch (const std::exception &e) {
            MessageDialog(wxGetApp().mainframe, format_wxstr(_L("\"%1%\" is not a valid value for this setting.\n\n%2%"), from_u8(value), from_u8(e.what())),
                          _L("Pinned settings"), wxOK | wxICON_WARNING)
                .ShowModal();
        }
        request_refresh();
    });
}

void PinnedSettingsPanel::sys_color_changed()
{
    SetBackgroundColour(GetParent()->GetBackgroundColour());
    wxGetApp().UpdateDarkUIWin(this);
    Refresh();
}

}} // namespace Slic3r::GUI
