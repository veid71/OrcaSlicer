#include "PinnedSettingsPanel.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <memory>
#include <stdexcept>

#include <boost/algorithm/string/trim.hpp>

#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include "libslic3r/LocalesUtils.hpp"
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

// "outer_wall_speed#0" -> ("outer_wall_speed", 0); a key without an index -> index -1.
std::pair<std::string, int> split_pin(const std::string &pin)
{
    const size_t hash = pin.find('#');
    if (hash == std::string::npos)
        return {pin, -1};
    try {
        return {pin.substr(0, hash), std::stoi(pin.substr(hash + 1))};
    } catch (const std::exception &) {
        return {pin.substr(0, hash), -1};
    }
}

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
        // Kept with its "#index", which a setting of one extruder or one variant carries.
        const std::string key = id.substr(prefix.size(), colon - prefix.size());
        int               type = Preset::TYPE_INVALID;
        try {
            type = std::stoi(id.substr(colon + 1));
        } catch (const std::exception &) {
            continue;
        }
        if (print_config_def.get(split_pin(key).first) != nullptr && (type == Preset::TYPE_PRINT || type == Preset::TYPE_FILAMENT || type == Preset::TYPE_PRINTER))
            out.emplace_back(key, Preset::Type(type));
    }
    return out;
}

const ConfigOption *current_option(const std::string &key, Preset::Type type)
{
    Tab *tab = wxGetApp().get_tab(type);
    return tab == nullptr || tab->get_config() == nullptr ? nullptr : tab->get_config()->option(key);
}

// The value shown for a pin: of a per-extruder setting, only its element (the first when unindexed).
std::string current_value(const std::string &key, int index, Preset::Type type)
{
    const ConfigOption *opt = current_option(key, type);
    if (opt == nullptr)
        return {};
    if (!opt->is_vector())
        return opt->serialize();
    const std::vector<std::string> values = static_cast<const ConfigOptionVectorBase *>(opt)->vserialize();
    const size_t                   i      = size_t(std::max(index, 0));
    return i < values.size() ? values[i] : std::string();
}

// The whole option's serialized value with the pinned element set to `value`, so editing one extruder's
// value keeps the others. Throws std::invalid_argument, with a translated UTF-8 message, when `value` does not
// parse or is out of range.
std::string full_value(const std::string &key, int index, Preset::Type type, const std::string &value)
{
    const ConfigOptionDef *def = print_config_def.get(key);
    const ConfigOption    *opt = current_option(key, type);
    if (def == nullptr || opt == nullptr)
        throw std::invalid_argument(_u8L("The selected preset does not have this setting."));
    const bool percent_allowed = def->type == coPercent || def->type == coPercents || def->type == coFloatOrPercent ||
                                 def->type == coFloatsOrPercents;
    const bool numeric = def->type == coFloat || def->type == coFloats || def->type == coInt || def->type == coInts || percent_allowed;
    const bool integer = def->type == coInt || def->type == coInts;
    // A decimal comma is accepted, as in the settings tabs; without this "1,5" would parse as 1.
    std::string text = value;
    if (numeric) {
        std::replace(text.begin(), text.end(), ',', '.');
        boost::algorithm::trim(text);
        if (!text.empty() && text.front() == '+')
            text.erase(0, 1);
    }
    if (numeric) {
        // The whole value must be one number: the option parsers stop at the first character they do not expect.
        std::string number_text = text;
        const bool  is_percent  = percent_allowed && !number_text.empty() && number_text.back() == '%';
        if (is_percent)
            number_text.pop_back();
        // Parsed with a decimal point whatever the user's locale, as the config itself is.
        size_t       parsed = 0;
        const double number = number_text.empty() ? 0. : string_to_double_decimal_point(number_text, &parsed);
        if (number_text.empty() || parsed != number_text.size() || !std::isfinite(number))
            throw std::invalid_argument(_u8L("The value must be a number."));
        if (integer && number != std::floor(number))
            throw std::invalid_argument(_u8L("The value must be a whole number."));
        // A percentage of a FloatOrPercent setting is relative to another value, so the range does not apply to it.
        const bool ranged = !(is_percent && (def->type == coFloatOrPercent || def->type == coFloatsOrPercents));
        if (ranged && (number < def->min || number > def->max))
            throw std::invalid_argument(into_u8(format_wxstr(_L("The value must be between %1% and %2%."), def->min, def->max)));
    }
    std::unique_ptr<ConfigOption> element(def->create_empty_option());
    if (!element->deserialize(text))
        throw std::invalid_argument(_u8L("The value is not in the format this setting expects."));
    // One element of a per-extruder setting takes one value.
    if (element->is_vector() && static_cast<const ConfigOptionVectorBase *>(element.get())->size() != 1)
        throw std::invalid_argument(_u8L("Enter a single value."));
    if (!opt->is_vector())
        return element->serialize();
    std::unique_ptr<ConfigOption> whole(opt->clone());
    auto                         *vec = static_cast<ConfigOptionVectorBase *>(whole.get());
    const size_t                  i   = size_t(std::max(index, 0));
    if (i >= vec->size())
        throw std::invalid_argument(_u8L("The extruder or nozzle this setting was pinned for no longer exists."));
    vec->set_at(element.get(), i, 0);
    return whole->serialize();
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

    for (const auto &[pin, type] : pins) {
        const auto [key, index]    = split_pin(pin);
        const ConfigOptionDef *def = print_config_def.get(key);
        Row                    row;
        row.pin                    = pin;
        row.opt_key                = key;
        row.index                  = index;
        row.type                   = type;
        wxString label = _L(def->label.empty() ? key.c_str() : def->label.c_str());
        if (index > 0)
            // TRN %1% is a setting name, %2% the number of the extruder or nozzle it is set for.
            label = format_wxstr(_L("%1% (#%2%)"), label, index + 1);
        if (!def->sidetext.empty())
            // TRN %1% is a setting name, %2% its unit, such as "mm/s".
            label = format_wxstr(_L("%1% (%2%)"), label, _L(def->sidetext.c_str()));
        row.label = new wxStaticText(this, wxID_ANY, label);
        row.label->SetToolTip(_L(def->tooltip.c_str()));

        if (def->type == coBool || def->type == coBools) {
            auto *cb = new ::CheckBox(this);
            cb->Bind(wxEVT_TOGGLEBUTTON, [this, pin = pin, cb](wxCommandEvent &e) {
                e.Skip();
                for (const Row &r : m_rows)
                    if (r.pin == pin)
                        apply(r, cb->GetValue() ? "1" : "0");
            });
            row.editor = cb;
        } else if (def->type == coEnum && !def->enum_values.empty()) {
            auto *combo = new ::ComboBox(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(120), -1), 0, nullptr, wxCB_READONLY);
            for (size_t i = 0; i < def->enum_values.size(); ++i)
                combo->Append(i < def->enum_labels.size() ? _L(def->enum_labels[i].c_str()) : from_u8(def->enum_values[i]));
            combo->Bind(wxEVT_COMBOBOX, [this, pin = pin, key = key, combo](wxCommandEvent &) {
                const ConfigOptionDef *d   = print_config_def.get(key);
                const int              sel = combo->GetSelection();
                if (d == nullptr || sel < 0 || size_t(sel) >= d->enum_values.size())
                    return;
                for (const Row &r : m_rows)
                    if (r.pin == pin)
                        apply(r, d->enum_values[sel]);
            });
            row.editor = combo;
        } else {
            auto *input  = new ::TextInput(this, wxEmptyString, "", "", wxDefaultPosition, wxSize(FromDIP(120), -1), wxTE_PROCESS_ENTER);
            auto  commit = [this, pin = pin, input]() {
                // Rebuilding the rows destroys the editors, which may still have the focus.
                if (input->IsBeingDeleted())
                    return;
                const std::string value = into_u8(input->GetTextCtrl()->GetValue());
                for (const Row &r : m_rows)
                    if (r.pin == pin && value != current_value(r.opt_key, r.index, r.type) && m_rejected != pin + "=" + value)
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
        const std::string value = current_value(row.opt_key, row.index, row.type);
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
    CallAfter([this, pin = row.pin, key = row.opt_key, index = row.index, type = row.type, value]() {
        Tab *tab = wxGetApp().get_tab(type);
        if (tab == nullptr)
            return;
        try {
            tab->apply_preset_config_value(key, full_value(key, index, type, value));
            m_rejected.clear();
        } catch (const std::exception &e) {
            m_rejected = pin + "=" + value;
            MessageDialog(wxGetApp().mainframe, format_wxstr(_L("\"%1%\" is not a valid value for this setting.\n\n%2%"), from_u8(value), from_u8(e.what())),
                          _L("Pinned settings"), wxOK | wxICON_WARNING)
                .ShowModal();
        }
        request_refresh();
    });
}

void PinnedSettingsPanel::msw_rescale()
{
    GetSizer()->GetItem(m_title)->SetBorder(FromDIP(10));
    GetSizer()->GetItem(m_grid)->SetBorder(FromDIP(10));
    m_grid->SetVGap(FromDIP(4));
    m_grid->SetHGap(FromDIP(8));
    for (const Row &row : m_rows) {
        if (auto *cb = dynamic_cast<::CheckBox *>(row.editor))
            cb->Rescale();
        else if (auto *combo = dynamic_cast<::ComboBox *>(row.editor)) {
            combo->Rescale();
            combo->SetMinSize(wxSize(FromDIP(120), -1));
        } else if (auto *input = dynamic_cast<::TextInput *>(row.editor)) {
            input->Rescale();
            input->SetMinSize(wxSize(FromDIP(120), -1));
        }
    }
    Layout();
}

void PinnedSettingsPanel::sys_color_changed()
{
    SetBackgroundColour(GetParent()->GetBackgroundColour());
    wxGetApp().UpdateDarkUIWin(this);
    Refresh();
}

}} // namespace Slic3r::GUI
