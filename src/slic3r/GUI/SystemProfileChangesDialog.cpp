#include "SystemProfileChangesDialog.hpp"

#include <algorithm>
#include <exception>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <wx/event.h>
#include <wx/gdicmn.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/string.h>
#include <wx/textctrl.h>
#include <wx/window.h>

#include "libslic3r/Config.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/SystemProfileChanges.hpp"
#include "libslic3r/Utils.hpp"

#include "GUI.hpp"
#include "GUI_App.hpp"
#include "GUI_Utils.hpp"
#include "I18N.hpp"
#include "MainFrame.hpp"
#include "NotificationManager.hpp"
#include "Plater.hpp"
#include "SliceHistory.hpp"
#include "format.hpp"
#include "Widgets/DialogButtons.hpp"
#include "Widgets/Label.hpp"

namespace Slic3r { namespace GUI {

namespace {

boost::filesystem::path snapshot_path() { return boost::filesystem::path(data_dir()) / "system_profiles_snapshot.json"; }

// Changes found this run that the user has not looked at yet. A later check in the same run (after
// the profile updater installed an update) adds to them.
SystemProfileDiff &pending_changes()
{
    static SystemProfileDiff diff;
    return diff;
}

void merge_changes(SystemProfileDiff &into, SystemProfileDiff &&diff)
{
    for (VendorVersionChange &v : diff.vendors) {
        auto it = std::find_if(into.vendors.begin(), into.vendors.end(), [&v](const VendorVersionChange &o) { return o.vendor == v.vendor; });
        if (it == into.vendors.end())
            into.vendors.push_back(std::move(v));
        else
            it->new_version = v.new_version;
    }
    for (SystemProfileChange &c : diff.changes) {
        auto it = std::find_if(into.changes.begin(), into.changes.end(),
                               [&c](const SystemProfileChange &o) { return o.type == c.type && o.preset == c.preset && o.key == c.key; });
        if (it == into.changes.end()) {
            into.changes.push_back(std::move(c));
        } else if (it->old_value == c.new_value) {
            into.changes.erase(it); // changed back
        } else {
            it->new_value     = c.new_value;
            it->overridden_by = std::move(c.overridden_by);
        }
    }
}

std::string shorten(std::string value)
{
    constexpr size_t kMax = 60;
    if (value.size() > kMax) {
        size_t cut = kMax - 3;
        while (cut > 0 && (static_cast<unsigned char>(value[cut]) & 0xC0) == 0x80) // inside a UTF-8 character
            --cut;
        value = value.substr(0, cut) + "...";
    }
    return value;
}

// A recorded value as the settings tabs show it: enum labels instead of keys, on/off for switches.
std::string display_value(const ConfigOptionDef *def, const std::string &value)
{
    if (def != nullptr && def->type == coBool)
        return value == "1" ? _u8L("Enabled") : _u8L("Disabled");
    if (def != nullptr && def->type == coEnum)
        for (size_t i = 0; i < def->enum_values.size() && i < def->enum_labels.size(); ++i)
            if (def->enum_values[i] == value)
                return _u8L(def->enum_labels[i].c_str());
    return shorten(value);
}

// The unit shown after the new value, or nothing where the value carries its own ("50%").
std::string unit_of(const ConfigOptionDef *def)
{
    if (def == nullptr || def->sidetext.empty() || def->sidetext == "%")
        return {};
    switch (def->type) {
    case coFloat:
    case coFloats:
    case coInt:
    case coInts: return " " + _u8L(def->sidetext.c_str());
    default: return {};
    }
}

std::string preset_title(const std::string &type, const std::string &name)
{
    if (type == "printer")
        // TRN Heading in the list of system profile changes. %1% is the name of a system printer preset.
        return format(_u8L("Printer preset \"%1%\""), name);
    if (type == "print")
        // TRN Heading in the list of system profile changes. %1% is the name of a system process preset.
        return format(_u8L("Process preset \"%1%\""), name);
    // TRN Heading in the list of system profile changes. %1% is the name of a system filament preset.
    return format(_u8L("Filament preset \"%1%\""), name);
}

std::string changes_text(const SystemProfileDiff &diff)
{
    std::string text;
    for (const VendorVersionChange &v : diff.vendors)
        // TRN In the list of system profile changes. %1% is a profile vendor such as "Qidi", %2% and %3% its old and new version.
        text += format(_u8L("Configuration package %1%: %2% -> %3%"), v.vendor, v.old_version, v.new_version) + "\n";
    if (!diff.vendors.empty())
        text += "\n";

    // Printers first, then processes and filaments, each preset's settings together.
    std::vector<const SystemProfileChange *> sorted;
    for (const SystemProfileChange &c : diff.changes)
        sorted.push_back(&c);
    auto rank = [](const std::string &type) { return type == "printer" ? 0 : type == "print" ? 1 : 2; };
    std::stable_sort(sorted.begin(), sorted.end(), [&rank](const SystemProfileChange *a, const SystemProfileChange *b) {
        return std::make_pair(rank(a->type), a->preset) < std::make_pair(rank(b->type), b->preset);
    });

    const SystemProfileChange *previous = nullptr;
    for (const SystemProfileChange *c : sorted) {
        if (previous == nullptr || previous->type != c->type || previous->preset != c->preset)
            text += (previous == nullptr ? "" : "\n") + preset_title(c->type, c->preset) + "\n";
        previous = c;
        const ConfigOptionDef *def   = print_config_def.get(c->key);
        const std::string      label = setting_label(c->key);
        if (c->multiline)
            // TRN In the list of system profile changes, for a G-code template or other long text. %1% is the setting.
            text += "    " + format(_u8L("%1%: changed"), label) + "\n";
        else
            // TRN In the list of system profile changes. %1% is the setting, %2% its old value, %3% its new value with its unit.
            text += "    " + format(_u8L("%1%: %2% -> %3%"), label, display_value(def, c->old_value), display_value(def, c->new_value) + unit_of(def)) + "\n";
        if (!c->overridden_by.empty()) {
            std::string names;
            for (const std::string &name : c->overridden_by)
                names += (names.empty() ? "\"" : ", \"") + name + "\"";
            // TRN In the list of system profile changes. %1% lists the user's own presets, each in quotes.
            text += "        " + format(_L_PLURAL("Not used by your preset %1%, which sets its own value.",
                                                    "Not used by your presets %1%, which set their own values.", c->overridden_by.size()),
                                         names) + "\n";
        }
    }
    return text;
}

class SystemProfileChangesDialog : public DPIDialog
{
public:
    explicit SystemProfileChangesDialog(const SystemProfileDiff &diff)
        : DPIDialog(static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("System profile changes"), wxDefaultPosition, wxDefaultSize,
                    wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
    {
        SetBackgroundColour(*wxWHITE);
        SetFont(Label::Body_14);
        auto *sizer = new wxBoxSizer(wxVERTICAL);

        auto *intro = new wxStaticText(this, wxID_ANY,
                                       _L("These values changed in the system presets that your selected presets and your own presets are based on."));
        intro->Wrap(FromDIP(640));
        sizer->Add(intro, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

        m_text = new wxTextCtrl(this, wxID_ANY, from_u8(changes_text(diff)), wxDefaultPosition, wxSize(FromDIP(640), FromDIP(420)),
                                wxTE_MULTILINE | wxTE_READONLY);
        sizer->Add(m_text, 1, wxEXPAND | wxALL, FromDIP(10));

        auto *btns = new DialogButtons(this, {"OK"});
        btns->GetOK()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_OK); });
        sizer->Add(btns, 0, wxEXPAND);

        SetSizerAndFit(sizer);
        CenterOnParent();
        wxGetApp().UpdateDlgDarkUI(this);
    }

protected:
    void on_dpi_changed(const wxRect &) override
    {
        m_text->SetMinSize(wxSize(FromDIP(640), FromDIP(420)));
        GetSizer()->SetSizeHints(this);
        Refresh();
    }

private:
    wxTextCtrl *m_text{nullptr};
};

void show_pending_changes()
{
    if (pending_changes().changes.empty())
        return;
    const SystemProfileDiff diff = std::move(pending_changes());
    pending_changes()            = {};
    SystemProfileChangesDialog dlg(diff);
    dlg.ShowModal();
}

void notify_pending_changes()
{
    Plater *plater = wxGetApp().plater();
    if (plater == nullptr || plater->get_notification_manager() == nullptr)
        return;
    NotificationManager *nm = plater->get_notification_manager();
    nm->close_notification_of_type(NotificationType::SystemProfilesChanged);
    const size_t count = pending_changes().changes.size();
    // TRN Notification after a profile update. %1% is the number of changed settings.
    const std::string text = format(_L_PLURAL("Some system profiles you use have changed (%1% setting).",
                                              "Some system profiles you use have changed (%1% settings).", count),
                                    count);
    nm->push_notification(NotificationType::SystemProfilesChanged, NotificationManager::NotificationLevel::ImportantNotificationLevel, text,
                          _u8L("Show changes"), [](wxEvtHandler *) {
                              // Not on the stack of the notification's click handler.
                              wxGetApp().CallAfter([] { show_pending_changes(); });
                              return true;
                          });
}

} // namespace

void check_system_profile_changes()
{
    GUI_App &app = wxGetApp();
    if (!app.is_editor() || app.preset_bundle == nullptr)
        return;

    SystemProfileOverrides overrides;
    SystemProfileSnapshot  now = capture_system_profiles(*app.preset_bundle, &overrides);

    const boost::filesystem::path path = snapshot_path();
    std::string                   old_text;
    try {
        if (boost::filesystem::exists(path))
            load_string_file(path, old_text);
    } catch (const std::exception &err) {
        BOOST_LOG_TRIVIAL(warning) << "System profile snapshot could not be read: " << err.what();
        old_text.clear();
    }

    // Without an earlier snapshot (the first run) there is nothing to compare: only record.
    SystemProfileSnapshot before;
    if (!old_text.empty() && before.from_json(old_text)) {
        SystemProfileDiff diff = diff_system_profiles(before, now, overrides);
        if (!diff.changes.empty()) {
            BOOST_LOG_TRIVIAL(info) << "System profiles changed: " << diff.changes.size() << " settings";
            merge_changes(pending_changes(), std::move(diff));
            notify_pending_changes();
        }
        now.keep_unused_from(before);
    }

    // The changes are kept in memory until shown; the next run compares against the values of now.
    const std::string text = now.to_json();
    if (text == old_text)
        return;
    try {
        boost::filesystem::path tmp = path;
        tmp += ".tmp";
        save_string_file(tmp, text);
        boost::filesystem::rename(tmp, path);
    } catch (const std::exception &err) {
        BOOST_LOG_TRIVIAL(warning) << "System profile snapshot could not be saved: " << err.what();
    }
}

}} // namespace Slic3r::GUI
