#include "PrintLog.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <exception>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <boost/algorithm/string/case_conv.hpp>
#include <boost/algorithm/string/predicate.hpp>
#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>
#include <nlohmann/json.hpp>
#include <imgui/imgui.h>

#include <wx/colour.h>
#include <wx/dataview.h>
#include <wx/panel.h>
#include <wx/simplebook.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/treebase.h>
#include <wx/variant.h>
#include <wx/vector.h>

#include "libslic3r/AppConfig.hpp"
#include "libslic3r/Config.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/GCode/GCodeProcessor.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintLogStats.hpp"
#include "libslic3r/Utils.hpp"
#include "slic3r/Utils/MoonrakerPrinterAgent.hpp"

#include "DeviceCore/DevManager.h"
#include "DeviceManager.hpp"
#include "ExtraRenderers.hpp"
#include "GUI.hpp"
#include "GUI_App.hpp"
#include "GUI_Utils.hpp"
#include "I18N.hpp"
#include "ImGuiWrapper.hpp"
#include "MainFrame.hpp"
#include "MsgDialog.hpp"
#include "NotificationManager.hpp"
#include "PartPlate.hpp"
#include "Plater.hpp"
#include "SliceHistory.hpp"
#include "Widgets/Button.hpp"
#include "Widgets/ComboBox.hpp"
#include "Widgets/DialogButtons.hpp"
#include "Widgets/Label.hpp"
#include "Widgets/StateColor.hpp"
#include "Widgets/TabCtrl.hpp"
#include "format.hpp"

namespace Slic3r { namespace GUI {

namespace {

using nlohmann::json;

// Stored by id so the log reads the same in every language; shown translated.
struct ResultKind
{
    const char *id;
    const char *label;
};
const std::vector<ResultKind> &result_kinds()
{
    static const std::vector<ResultKind> kinds{
        {"success", L("Printed fine")},
        {"adhesion", L("Did not stick to the bed")},
        {"warping", L("Warping or lifting corners")},
        {"layer_shift", L("Layer shift")},
        {"spaghetti", L("Came loose (spaghetti)")},
        {"under_extrusion", L("Under-extrusion or clog")},
        {"stringing", L("Stringing or blobs")},
        {"supports", L("Support failed")},
        {"surface", L("Poor surface quality")},
        {"other", L("Other failure")},
    };
    return kinds;
}

std::string kind_label(const std::string &id)
{
    for (const ResultKind &kind : result_kinds())
        if (id == kind.id)
            return _u8L(kind.label);
    return id;
}

boost::filesystem::path log_path() { return boost::filesystem::path(data_dir()) / "print_log.json"; }

// Counts the saves of the log in this session, so what is worked out from it is worked out again after a save.
unsigned s_log_saves = 0;

// Reads the log into `log`. Returns false, leaving `log` empty, when the file exists but cannot be
// read or is not a log, so that the caller does not overwrite it.
bool load_log(json &log)
{
    log = json::array();
    const boost::filesystem::path path = log_path();
    try {
        if (!boost::filesystem::exists(path))
            return true;
        boost::nowide::ifstream in(path.string());
        json                    parsed = json::parse(in);
        if (!parsed.is_array())
            throw std::runtime_error("not a JSON array");
        log = std::move(parsed);
        return true;
    } catch (const std::exception &e) {
        BOOST_LOG_TRIVIAL(error) << "Print log: cannot read " << path.string() << ": " << e.what();
        return false;
    }
}

// Moves a log that cannot be read aside, so a new one can be started without losing it. Returns
// where it went, or an empty path if it could not be moved.
boost::filesystem::path move_unreadable_log()
{
    const boost::filesystem::path path = log_path();
    const boost::filesystem::path bad  = path.string() + ".bad-" + std::to_string(std::time(nullptr));
    boost::system::error_code     ec;
    boost::filesystem::rename(path, bad, ec);
    if (ec) {
        BOOST_LOG_TRIVIAL(error) << "Print log: cannot move " << path.string() << " aside: " << ec.message();
        return {};
    }
    return bad;
}

bool save_log(const json &log)
{
    const boost::filesystem::path path = log_path();
    boost::filesystem::path       tmp;
    try {
        // Unique, so two instances saving at once do not write into one temporary file.
        tmp = path.string() + "." + boost::filesystem::unique_path().string() + ".tmp";
        {
            boost::nowide::ofstream out(tmp.string());
            // Text that is not valid UTF-8 (such as a project name) is stored with replacement characters.
            out << log.dump(2, ' ', false, json::error_handler_t::replace);
            if (!out)
                throw std::runtime_error("write failed");
        }
        boost::filesystem::rename(tmp, path);
        ++s_log_saves;
        return true;
    } catch (const std::exception &e) {
        BOOST_LOG_TRIVIAL(error) << "Print log: cannot write " << path.string() << ": " << e.what();
        boost::system::error_code ec;
        if (!tmp.empty())
            boost::filesystem::remove(tmp, ec);
        return false;
    }
}

// The settings the plate was sliced with that differ from the selected presets' system parents. Compared
// with the sliced config itself, so edits made after slicing do not show up as what was printed.
json changed_settings(const PresetBundle &bundle, const DynamicPrintConfig &sliced)
{
    json out = json::object();
    auto add = [&out, &sliced](const Preset *parent) {
        if (parent == nullptr)
            return;
        for (const std::string &key : parent->config.keys()) {
            const ConfigOption *was = parent->config.option(key);
            const ConfigOption *now = sliced.option(key);
            if (was != nullptr && now != nullptr && !(*was == *now))
                out[key] = now->serialize();
        }
    };
    add(bundle.printers.get_selected_preset_parent());
    add(bundle.prints.get_selected_preset_parent());
    // The sliced config holds one value per filament, each filament preset one: compare each filament's value
    // with its own preset's parent.
    for (size_t idx = 0; idx < bundle.filament_presets.size(); ++idx) {
        const Preset *preset = bundle.filaments.find_preset(bundle.filament_presets[idx], false);
        const Preset *parent = preset == nullptr || preset->is_system ? preset : bundle.filaments.get_preset_parent(*preset);
        if (parent == nullptr)
            continue;
        for (const std::string &key : parent->config.keys()) {
            const ConfigOption *was = parent->config.option(key);
            const ConfigOption *now = sliced.option(key);
            if (was == nullptr || now == nullptr || out.contains(key))
                continue;
            bool changed;
            if (was->is_vector() && now->is_vector()) {
                const std::vector<std::string> was_values = static_cast<const ConfigOptionVectorBase *>(was)->vserialize();
                const std::vector<std::string> now_values = static_cast<const ConfigOptionVectorBase *>(now)->vserialize();
                changed = !was_values.empty() && idx < now_values.size() && now_values[idx] != was_values.front();
            } else
                changed = !(*was == *now);
            if (changed)
                out[key] = now->serialize();
        }
    }
    return out;
}

class PrintResultDialog : public DPIDialog
{
public:
    // `about` says what is logged; `kind` is the id of the result selected first.
    PrintResultDialog(const wxString &about, const std::string &kind)
        : DPIDialog(static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("Log Print Result"), wxDefaultPosition, wxDefaultSize,
                    wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
    {
        SetBackgroundColour(*wxWHITE);
        SetFont(Label::Body_14);
        auto *sizer = new wxBoxSizer(wxVERTICAL);

        auto *where = new wxStaticText(this, wxID_ANY, about);
        where->Wrap(FromDIP(420));
        sizer->Add(where, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

        auto *row = new wxBoxSizer(wxHORIZONTAL);
        row->Add(new wxStaticText(this, wxID_ANY, _L("Result:")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_kind = new ::ComboBox(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(260), -1), 0, nullptr, wxCB_READONLY);
        int selected = 0;
        for (size_t idx = 0; idx < result_kinds().size(); ++idx) {
            m_kind->Append(_L(result_kinds()[idx].label));
            if (kind == result_kinds()[idx].id)
                selected = int(idx);
        }
        m_kind->SetSelection(selected);
        row->Add(m_kind, 1, wxEXPAND);
        sizer->Add(row, 0, wxEXPAND | wxALL, FromDIP(10));

        sizer->Add(new wxStaticText(this, wxID_ANY, _L("Notes:")), 0, wxLEFT | wxRIGHT, FromDIP(10));
        m_notes = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(420), FromDIP(140)), wxTE_MULTILINE);
        sizer->Add(m_notes, 1, wxEXPAND | wxALL, FromDIP(10));

        auto *btns = new DialogButtons(this, {"OK", "Cancel"});
        btns->GetOK()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_OK); });
        btns->GetCANCEL()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CANCEL); });
        sizer->Add(btns, 0, wxEXPAND);

        SetSizerAndFit(sizer);
        CenterOnParent();
        wxGetApp().UpdateDlgDarkUI(this);
    }

    std::string kind_id() const
    {
        const int sel = m_kind->GetSelection();
        return sel >= 0 && size_t(sel) < result_kinds().size() ? result_kinds()[sel].id : "other";
    }
    std::string notes() const { return into_u8(m_notes->GetValue()); }

protected:
    void on_dpi_changed(const wxRect &) override
    {
        m_kind->Rescale();
        GetSizer()->SetSizeHints(this);
        Refresh();
    }

private:
    ::ComboBox *m_kind{nullptr};
    wxTextCtrl *m_notes{nullptr};
};

// What the log records of the settings `plate` was sliced with: the project, the plate, the presets, every setting
// changed from their system presets and the slicer's estimates.
json plate_settings(Plater &plater, PartPlate &plate)
{
    const PresetBundle   &bundle = *wxGetApp().preset_bundle;
    Print                *print  = nullptr;
    GCodeProcessorResult *result = nullptr;
    plate.get_print((PrintBase **) &print, &result, nullptr);

    json entry        = json::object();
    entry["project"]  = into_u8(plater.get_project_name());
    entry["plate"]    = plate.get_index() + 1;
    entry["printer"]  = bundle.printers.get_selected_preset_name();
    entry["process"]  = bundle.prints.get_selected_preset_name();
    entry["filament"] = bundle.filament_presets;
    if (print != nullptr) {
        const PrintStatistics &ps = print->print_statistics();
        entry["weight_g"]         = ps.total_weight;
        entry["cost"]             = ps.total_cost;
        entry["changed_settings"] = changed_settings(bundle, print->full_print_config());
    }
    if (result != nullptr)
        entry["print_time_s"] = result->print_statistics.modes[static_cast<size_t>(PrintEstimatedStatistics::ETimeMode::Normal)].time;
    return entry;
}

// Adds `entry` to the log, telling the user where it went or why it could not be saved.
void append_to_log(json entry)
{
    json log;
    if (!load_log(log)) {
        const boost::filesystem::path bad = move_unreadable_log();
        if (bad.empty()) {
            show_error(wxGetApp().mainframe,
                       format_wxstr(_L("The print log %1% could not be read. The result was not saved, so that the log is not overwritten."),
                                    from_path(log_path())));
            return;
        }
        show_info(wxGetApp().mainframe,
                  format_wxstr(_L("The print log could not be read. It was renamed to %1% and a new log was started."), from_path(bad)),
                  _L("Print Log"));
    }
    log.push_back(std::move(entry));
    if (!save_log(log))
        show_error(wxGetApp().mainframe, format_wxstr(_L("The print log could not be saved to %1%."), from_path(log_path())));
    else if (Plater *plater = wxGetApp().plater())
        plater->get_notification_manager()->push_notification(_u8L("Print result logged. See File > Print Log."));
}

void log_print_result(int layer_number, double layer_z)
{
    Plater *plater = wxGetApp().plater();
    if (plater == nullptr)
        return;
    PrintResultDialog dlg(format_wxstr(_L("Layer %1% (Z %2% mm) is the layer shown in the preview. Move the layer slider first to log a failure at another layer."),
                                       layer_number, wxString::Format("%.2f", layer_z)),
                          "success");
    if (dlg.ShowModal() != wxID_OK)
        return;

    json entry      = plate_settings(*plater, *plater->get_partplate_list().get_curr_plate());
    entry["time"]   = std::time(nullptr);
    entry["result"] = dlg.kind_id();
    entry["notes"]  = dlg.notes();
    entry["layer"]  = layer_number;
    entry["z"]      = layer_z;
    append_to_log(std::move(entry));
}

// The plates sent to printers in this session, oldest first: the key of the file each was sent as, and its settings.
// UI thread only.
struct SentPrint
{
    std::string key;
    std::string dev_id; // empty: sent through a print host, matched on any printer
    json        settings;
};

std::vector<SentPrint> &sent_prints()
{
    static std::vector<SentPrint> prints;
    return prints;
}

// The settings of the plate sent last to the printer `dev_id` as a file with `key`, or null when none was. The same
// project's plates go to printers under the same name, so the printer is part of the match where it is known.
json find_sent_print(const std::string &key, const std::string &dev_id)
{
    if (key.empty())
        return nullptr;
    const auto &prints = sent_prints();
    const auto  it     = std::find_if(prints.rbegin(), prints.rend(), [&key, &dev_id](const SentPrint &sent) {
        return sent.key == key && (sent.dev_id.empty() || sent.dev_id == dev_id);
    });
    return it != prints.rend() ? it->settings : json();
}

// The file name of a path a printer reports, which separates folders with /
std::string file_name_of(const std::string &path)
{
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string duration_text(double seconds) { return short_time(get_time_dhms(static_cast<float>(seconds))); }

// A print a printer ended, with what is known of it when the prompt shows
struct FinishedPrint
{
    MoonrakerPrintEnd end;
    std::string       printer;  // The printer's name, as the device list shows it
    json              settings; // The settings of the plate sent as the printed file in this session, or null
};

// Asks what came of `print`, with the result `kind` selected first, and logs the answer.
void log_finished_print(const FinishedPrint &print, const std::string &kind)
{
    if (wxGetApp().is_closing() || wxGetApp().mainframe == nullptr)
        return;
    // TRN In the dialog logging a print a printer ended. %1% is the printed file, %2% the printer.
    wxString about = format_wxstr(_L("%1% printed on %2%."), file_name_of(print.end.filename), print.printer);
    if (print.end.total_duration > 0.)
        // TRN In the dialog logging a print a printer ended. %1% is a duration, such as "1h23m".
        about += "\n" + format_wxstr(_L("The print took %1%."), duration_text(print.end.total_duration));
    if (print.settings.is_object())
        // TRN In the dialog logging a print a printer ended. %1% is a plate number, %2% the project.
        about += "\n" + format_wxstr(_L("The settings of plate %1% of %2%, sent as this file in this session, are logged with the result."),
                                     print.settings.value("plate", 1), print.settings.value("project", std::string()));
    else
        about += "\n" + _L("No plate was sent as this file in this session, so the result is logged without settings.");
    PrintResultDialog dlg(about, kind);
    if (dlg.ShowModal() != wxID_OK)
        return;

    json entry      = print.settings.is_object() ? print.settings : json::object();
    entry["time"]   = std::time(nullptr);
    entry["result"] = dlg.kind_id();
    entry["notes"]  = dlg.notes();
    entry["file"]   = print.end.filename;
    entry["device"] = print.printer;
    entry["ended"]  = print.end.end_time;
    if (print.end.total_duration >= 0.) {
        entry["started"]    = print.end.end_time - static_cast<std::int64_t>(print.end.total_duration);
        entry["duration_s"] = print.end.total_duration;
    }
    if (print.end.print_duration >= 0.)
        entry["printing_s"] = print.end.print_duration;
    switch (print.end.end) {
    case PrintEndDetector::End::Complete: entry["end_state"] = "complete"; break;
    case PrintEndDetector::End::Error: entry["end_state"] = "error"; break;
    case PrintEndDetector::End::Cancelled: entry["end_state"] = "cancelled"; break;
    case PrintEndDetector::End::None: break;
    }
    append_to_log(std::move(entry));
}

// Shows the notification asking how the print `end` reports went. Runs on the UI thread, some time after the printer
// reported the end.
void prompt_print_result(const MoonrakerPrintEnd &end)
{
    GUI_App &app = wxGetApp();
    if (app.is_closing() || app.app_config == nullptr || !app.app_config->get_bool("ask_print_result"))
        return;
    Plater              *plater        = app.plater();
    NotificationManager *notifications = plater != nullptr ? plater->get_notification_manager() : nullptr;
    if (notifications == nullptr)
        return;

    auto print     = std::make_shared<FinishedPrint>();
    print->end     = end;
    print->printer = end.printer_name;
    // Looked up again, as the printer may have been disconnected or removed since it reported the end
    if (DeviceManager *devices = app.getDeviceManager())
        if (MachineObject *obj = devices->get_my_machine(end.dev_id); obj != nullptr && !obj->get_dev_name().empty())
            print->printer = obj->get_dev_name();
    if (print->printer.empty())
        print->printer = end.dev_id;
    const std::string file = file_name_of(end.filename);
    // Matched now, so that a plate sent after the print ended is not taken for it
    print->settings = find_sent_print(sent_print_key(file), end.dev_id);

    const auto worked = [print] { log_finished_print(*print, "success"); };
    const auto failed = [print] { log_finished_print(*print, "other"); };
    if (end.end == PrintEndDetector::End::Complete) {
        // TRN A notification. %1% is the printed file, %2% the printer.
        notifications->push_print_result_notification(format(_u8L("Print finished: %1% on %2%. How did it go?"), file, print->printer),
                                                      _u8L("It worked"), worked, _u8L("It failed"), failed);
        return;
    }
    const std::string text = end.end == PrintEndDetector::End::Cancelled ?
                                 // TRN A notification. %1% is the printed file, %2% the printer.
                                 format(_u8L("Print cancelled: %1% on %2%. Log what went wrong?"), file, print->printer) :
                                 // TRN A notification. %1% is the printed file, %2% the printer.
                                 format(_u8L("Print stopped with an error: %1% on %2%. Log what went wrong?"), file, print->printer);
    // Offered first, as a print that did not complete most likely failed
    notifications->push_print_result_notification(text, _u8L("It failed"), failed, _u8L("It worked"), worked);
}

// When `e` was logged, as "2026-12-07 14:30", or empty
std::string when_text(const json &e)
{
    char when[32] = "";
    if (e.contains("time") && e["time"].is_number()) {
        const std::time_t t = e["time"].get<std::time_t>();
        std::tm           tm_local{};
#ifdef _WIN32
        localtime_s(&tm_local, &t);
#else
        localtime_r(&t, &tm_local);
#endif
        std::strftime(when, sizeof(when), "%Y-%m-%d %H:%M", &tm_local);
    }
    return when;
}

std::string format_entry(const json &e)
{
    std::string text = when_text(e) + "  " + kind_label(e.value("result", std::string("other")));
    // A result logged when a printer ended a print has no project unless the plate sent as its file was found
    if (e.contains("project"))
        text += "  -  " + e.value("project", std::string()) + ", " + format(_u8L("plate %1%"), e.value("plate", 1));
    if (e.contains("file"))
        // TRN In the print log. %1% is the file a printer printed, %2% the printer.
        text += "\n    " + format(_u8L("%1% printed on %2%."), e.value("file", std::string()), e.value("device", std::string()));
    if (e.contains("duration_s") && e["duration_s"].is_number())
        // TRN In the print log. %1% is how long the printer took, such as "1h23m".
        text += "\n    " + format(_u8L("The print took %1%."), duration_text(e["duration_s"].get<double>()));
    if (e.contains("layer"))
        text += "\n    " + format(_u8L("Layer %1% (Z %2% mm)"), e.value("layer", 0), e.value("z", 0.));
    if (e.contains("printer"))
        // TRN In the print log. %1% is the printer preset, %2% the process preset.
        text += "\n    " + format(_u8L("Printer: %1%   Process: %2%"), e.value("printer", std::string()), e.value("process", std::string()));
    if (e.contains("filament") && e["filament"].is_array()) {
        std::string filaments;
        for (const json &f : e["filament"])
            if (f.is_string())
                filaments += (filaments.empty() ? "" : ", ") + f.get<std::string>();
        // TRN In the print log. %1% lists the filament presets.
        text += "\n    " + format(_u8L("Filament: %1%"), filaments);
    }
    if (e.contains("print_time_s") && e["print_time_s"].is_number())
        // TRN In the print log. %1% is the print time, %2% the filament weight, such as "12.3 g", or empty.
        text += "\n    " + format(_u8L("Time: %1%   %2%"), short_time(get_time_dhms(e["print_time_s"].get<float>())),
                                    e.contains("weight_g") && e["weight_g"].is_number() ? format("%.1f g", e["weight_g"].get<double>()) : std::string());
    const std::string notes = e.value("notes", std::string());
    if (!notes.empty())
        // TRN In the print log. %1% is the user's notes on a print.
        text += "\n    " + format(_u8L("Notes: %1%"), notes);
    if (e.contains("changed_settings") && e["changed_settings"].is_object() && !e["changed_settings"].empty()) {
        text += "\n    " + _u8L("Changed from system presets:");
        for (auto it = e["changed_settings"].begin(); it != e["changed_settings"].end(); ++it) {
            const ConfigOptionDef *def   = print_config_def.get(it.key());
            const std::string      label = def != nullptr && !def->label.empty() ? _u8L(def->label.c_str()) : it.key();
            std::string            value = it.value().is_string() ? it.value().get<std::string>() : it.value().dump();
            if (value.size() > 60) {
                size_t cut = 57;
                while (cut > 0 && (static_cast<unsigned char>(value[cut]) & 0xC0) == 0x80) // inside a UTF-8 character
                    --cut;
                value = value.substr(0, cut) + "...";
            }
            text += "\n        " + label + " = " + value;
        }
    }
    return text;
}

std::string string_value(const json &e, const char *key)
{
    const auto it = e.find(key);
    return it != e.end() && it->is_string() ? it->get<std::string>() : std::string();
}

// Whether `e` records the presets its print was sliced with
bool has_settings(const json &e)
{
    if (!e.is_object())
        return false;
    const auto filament = e.find("filament");
    return !string_value(e, "printer").empty() || !string_value(e, "process").empty() ||
           (filament != e.end() && filament->is_array() && !filament->empty());
}

// The print of an entry as the list shows it: its project and plate, or the file the printer printed
std::string print_text(const json &e)
{
    if (e.contains("project"))
        // TRN In the print log's list. %1% is a project name, %2% a plate number.
        return format(_u8L("%1%, plate %2%"), string_value(e, "project"), e.value("plate", 1));
    return file_name_of(string_value(e, "file"));
}

// Settings that name or link presets rather than decide how a plate prints
bool is_preset_bookkeeping(const std::string &key)
{
    static const std::set<std::string> keys{"inherits", "inherits_group", "different_settings_to_system", "compatible_printers",
                                            "compatible_printers_condition", "compatible_printers_condition_cummulative",
                                            "compatible_prints", "compatible_prints_condition", "print_settings_id",
                                            "filament_settings_id", "printer_settings_id", "setting_id", "filament_ids", "name", "from",
                                            "version"};
    return keys.count(key) > 0;
}

// Whether presets hold `key` once per extruder variant (nozzle type, extruder of a multi-extruder printer)
bool is_variant_option(const std::string &key)
{
    return print_options_with_variant.count(key) > 0 || filament_options_with_variant.count(key) > 0 ||
           printer_options_with_variant_1.count(key) > 0 || printer_options_with_variant_2.count(key) > 0;
}

// Sets `option` to `value` as the log serialized it. With `first_only`, a vector takes the value the log has for the
// first filament in each of its items, as a filament preset holds one value where the log has one per filament.
bool set_logged_value(ConfigOption &option, const std::string &value, bool first_only)
{
    try {
        std::unique_ptr<ConfigOption> logged(option.clone());
        if (!logged->deserialize(value))
            return false;
        if (first_only && option.is_vector() && logged->is_vector()) {
            auto &values = static_cast<ConfigOptionVectorBase &>(option);
            if (static_cast<const ConfigOptionVectorBase &>(*logged).empty())
                return false;
            for (size_t idx = 0; idx < values.size(); ++idx)
                values.set_at(logged.get(), idx, 0);
        } else
            option.set(logged.get());
        return true;
    } catch (const std::exception &) {
        return false;
    }
}

// Selects the presets `entry` was sliced with and sets the settings it records as changed from their system presets,
// as restoring a slice from the slice history does. The model and the object settings are left as they are. Presets
// that no longer exist are reported and left out, with their settings.
void use_logged_settings(const json &entry)
{
    Plater       *plater  = wxGetApp().plater();
    PresetBundle *presets = wxGetApp().preset_bundle;
    if (plater == nullptr || presets == nullptr || !has_settings(entry))
        return;
    plater->take_snapshot(_u8L("Use the settings of a logged print"));

    std::vector<std::string> problems;
    std::set<std::string>    missing;
    auto report_missing = [&problems, &missing](const std::string &name) {
        if (missing.insert(name).second)
            problems.push_back(format(_u8L("The preset \"%1%\" no longer exists, so its settings were not used."), name));
    };
    // Selects the saved preset `name`, dropping its unsaved changes; false when there is none
    auto select = [&report_missing](PresetCollection &collection, const std::string &name) {
        if (name.empty())
            return false;
        if (collection.find_preset(name, false) == nullptr) {
            report_missing(name);
            return false;
        }
        collection.select_preset_by_name(name, true);
        collection.get_edited_preset().config = collection.get_selected_preset().config;
        return true;
    };
    std::vector<std::string> filaments;
    if (const auto it = entry.find("filament"); it != entry.end() && it->is_array())
        for (const json &name : *it)
            filaments.push_back(name.is_string() ? name.get<std::string>() : std::string());
    const bool printer_ok  = select(presets->printers, string_value(entry, "printer"));
    const bool process_ok  = select(presets->prints, string_value(entry, "process"));
    const bool filament_ok = !filaments.empty() && select(presets->filaments, filaments.front());
    for (const std::string &name : filaments)
        if (!name.empty() && presets->filaments.find_preset(name, false) == nullptr)
            report_missing(name);

    // The log keeps the full config's values; each goes to the preset that holds it, or to the project
    size_t                             skipped         = 0;
    bool                               filament_values = false;
    std::map<std::string, std::string> project_values;
    if (const auto changed = entry.find("changed_settings"); changed != entry.end() && changed->is_object())
        for (auto it = changed->begin(); it != changed->end(); ++it) {
            const std::string &key = it.key();
            if (is_preset_bookkeeping(key))
                continue;
            if (!it.value().is_string()) {
                ++skipped;
                continue;
            }
            const std::string   value    = it.value().get<std::string>();
            DynamicPrintConfig *config   = nullptr;
            bool                usable   = false;
            bool                filament = false;
            if (DynamicPrintConfig &c = presets->printers.get_edited_preset().config; c.has(key)) {
                config = &c;
                usable = printer_ok;
            } else if (DynamicPrintConfig &c = presets->prints.get_edited_preset().config; c.has(key)) {
                config = &c;
                usable = process_ok;
            } else if (DynamicPrintConfig &c = presets->filaments.get_edited_preset().config; c.has(key)) {
                config   = &c;
                usable   = filament_ok;
                filament = true;
            } else if (presets->project_config.has(key)) {
                project_values[key] = value;
                continue;
            } else {
                ++skipped;
                continue;
            }
            // The settings of a missing preset were reported with it
            if (!usable)
                continue;
            // A preset holds one value per extruder variant of these, the sliced config one per extruder; where the
            // two can differ, the logged value doesn't fit the preset
            if (is_variant_option(key) && config->option(key)->is_vector() &&
                static_cast<const ConfigOptionVectorBase *>(config->option(key))->size() != 1) {
                ++skipped;
                continue;
            }
            if (set_logged_value(*config->option(key), value, filament))
                filament_values |= filament;
            else
                ++skipped;
        }
    presets->printers.update_dirty();
    presets->prints.update_dirty();
    presets->filaments.update_dirty();

    bool other_filament_count = false;
    reload_restored_presets(
        [&filaments, &other_filament_count](PresetBundle &bundle) {
            other_filament_count = !filaments.empty() && filaments.size() != bundle.filament_presets.size();
            for (size_t idx = 0; idx < filaments.size() && idx < bundle.filament_presets.size(); ++idx)
                if (bundle.filaments.find_preset(filaments[idx], false) != nullptr)
                    bundle.filament_presets[idx] = filaments[idx];
        },
        [&project_values, &skipped, &other_filament_count](DynamicPrintConfig &project_config) {
            for (const auto &[key, value] : project_values) {
                ConfigOption *option = project_config.option(key);
                // A project's per-filament values only fit a project with the print's number of filaments
                if (option == nullptr || (other_filament_count && option->is_vector()) || !set_logged_value(*option, value, false))
                    ++skipped;
            }
        });

    if (other_filament_count)
        problems.push_back(_u8L("The print used a different number of filaments than the project has, so only the filaments both have were set."));
    if (filament_values && std::set<std::string>(filaments.begin(), filaments.end()).size() > 1)
        problems.push_back(_u8L("The filament settings changed from their presets were applied to the preset of the first filament only."));
    if (skipped > 0)
        problems.push_back(into_u8(format_wxstr(_L_PLURAL("%1% setting could not be applied, so it was skipped.",
                                                          "%1% settings could not be applied, so they were skipped.", skipped),
                                                skipped)));

    plater->update_project_dirty_from_presets();
    plater->update();
    if (!problems.empty()) {
        std::string text;
        for (const std::string &problem : problems)
            text += problem + "\n";
        MessageDialog(wxGetApp().mainframe, from_u8(text), _L("Use These Settings"), wxOK | wxICON_WARNING).ShowModal();
    }
}

class PrintLogDialog : public DPIDialog
{
public:
    PrintLogDialog()
        : DPIDialog(static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("Print Log"), wxDefaultPosition, wxDefaultSize,
                    wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
    {
        SetBackgroundColour(*wxWHITE);
        SetFont(Label::Body_14);
        auto *sizer = new wxBoxSizer(wxVERTICAL);

        auto *where = new wxStaticText(this, wxID_ANY, format_wxstr(_L("Saved in %1%"), from_path(log_path())));
        sizer->Add(where, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

        json       log;
        const bool readable = load_log(log);
        for (auto it = log.rbegin(); it != log.rend(); ++it)
            if (it->is_object())
                m_entries.push_back(*it);

        m_tabs = new TabCtrl(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                             wxTR_NO_BUTTONS | wxTR_HIDE_ROOT | wxTR_SINGLE | wxTR_NO_LINES | wxBORDER_NONE | wxWANTS_CHARS | wxTR_FULL_ROW_HIGHLIGHT);
        m_tabs->Bind(wxEVT_RIGHT_DOWN, [](wxMouseEvent &) {});
        m_tabs->SetFont(Label::Body_14);
        m_book = new wxSimplebook(this, wxID_ANY);

        auto *prints_page = new wxPanel(m_book);
        prints_page->SetBackgroundColour(*wxWHITE);
        auto *prints = new wxBoxSizer(wxHORIZONTAL);
        m_list       = add_list(prints_page, {{_L("Logged"), 130}, {_L("Result"), 150}, {_L("Print"), 200}}, kListWidth, kHeight);
        for (const json &e : m_entries) {
            wxString when, result, print;
            try {
                when   = from_u8(when_text(e));
                result = from_u8(kind_label(e.value("result", std::string("other"))));
                print  = from_u8(print_text(e));
            } catch (const std::exception &) {
                // An entry edited by hand (a value of the wrong type) is listed, not fatal
                print = _L("(An entry of the log could not be read.)");
            }
            wxVector<wxVariant> row;
            row.push_back(wxVariant(when));
            row.push_back(wxVariant(result));
            row.push_back(wxVariant(print));
            m_list->AppendItem(row);
        }
        prints->Add(m_list, 0, wxEXPAND | wxRIGHT, FromDIP(10));
        m_text = new wxTextCtrl(prints_page, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(kTextWidth), FromDIP(kHeight)),
                                wxTE_MULTILINE | wxTE_READONLY | wxTE_DONTWRAP);
        prints->Add(m_text, 1, wxEXPAND);
        prints_page->SetSizer(prints);

        m_book->AddPage(prints_page, _L("Prints"));
        m_tabs->AppendItem(_L("Prints"));
        m_book->AddPage(create_summary(m_book, log), _L("Summary"));
        m_tabs->AppendItem(_L("Summary"));
        const StateColor tab_colour(std::make_pair(wxColour("#6B6B6C"), (int) StateColor::NotChecked),
                                    std::make_pair(wxColour("#363636"), (int) StateColor::Normal));
        for (size_t idx = 0; idx < m_tabs->GetCount(); ++idx)
            m_tabs->SetItemTextColour(idx, tab_colour);
        sizer->Add(m_tabs, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(5));
        sizer->Add(m_book, 1, wxEXPAND | wxALL, FromDIP(10));

        auto *btns = new DialogButtons(this, {L("Use these settings"), "OK"}, "", 1 /*left_aligned*/);
        m_use      = btns->GetFIRST();
        m_use->SetToolTip(_L("Select the presets this print was sliced with and set the settings it changed from them, as it printed. "
                             "The model is not changed."));
        m_use->Disable(); // Until a print with settings is selected
        m_use->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { on_use(); });
        btns->GetOK()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_OK); });
        sizer->Add(btns, 0, wxEXPAND);

        m_list->Bind(wxEVT_DATAVIEW_SELECTION_CHANGED, [this](wxDataViewEvent &) { show_selected(); });
        if (!m_entries.empty())
            m_list->SelectRow(0);
        if (!readable)
            m_text->SetValue(_L("The print log could not be read."));
        else if (m_entries.empty())
            m_text->SetValue(_L("Nothing logged yet. Use \"Log print result\" in the preview after a print."));
        else
            show_selected();

        // "Use these settings" acts on the selected print, so it shows with the list of prints only
        m_tabs->Bind(wxEVT_TAB_SEL_CHANGED, [this, btns](wxCommandEvent &e) {
            for (size_t idx = 0; idx < m_tabs->GetCount(); ++idx)
                m_tabs->SetItemBold(idx, int(idx) == e.GetSelection());
            m_book->SetSelection(e.GetSelection());
            m_use->Show(e.GetSelection() == 0);
            btns->Layout();
        });
        m_tabs->SelectItem(0);

        SetSizerAndFit(sizer);
        CenterOnParent();
        wxGetApp().UpdateDlgDarkUI(this);
        for (const List &list : m_lists)
            wxGetApp().UpdateDVCDarkUI(list.ctrl);
    }

    // The entry whose settings the user chose to use, or null
    const json &entry_to_use() const { return m_entry_to_use; }

protected:
    void on_dpi_changed(const wxRect &) override
    {
        m_tabs->Rescale();
        for (const List &list : m_lists) {
            list.ctrl->SetMinSize(wxSize(FromDIP(list.width), FromDIP(list.height)));
            for (size_t idx = 0; idx < list.column_widths.size() && idx < list.ctrl->GetColumnCount(); ++idx)
                list.ctrl->GetColumn(unsigned(idx))->SetWidth(FromDIP(list.column_widths[idx]));
        }
        m_text->SetMinSize(wxSize(FromDIP(kTextWidth), FromDIP(kHeight)));
        GetSizer()->SetSizeHints(this);
        Refresh();
    }

    void on_sys_color_changed() override
    {
        wxGetApp().UpdateDlgDarkUI(this);
        for (const List &list : m_lists)
            wxGetApp().UpdateDVCDarkUI(list.ctrl);
    }

private:
    static constexpr int kListWidth  = 490;
    static constexpr int kTextWidth  = 520;
    static constexpr int kHeight     = 420;
    // The lists of the summary
    static constexpr int kSummaryHeight = 170;

    // A list of rows of text and its sizes in DIP, kept to scale them when the DPI changes
    struct List
    {
        wxDataViewListCtrl *ctrl;
        std::vector<int>    column_widths;
        int                 width;
        int                 height;
    };

    // Adds a list to `parent` with columns of the given labels and widths, `width` and `height` in DIP
    wxDataViewListCtrl *add_list(wxWindow *parent, const std::vector<std::pair<wxString, int>> &columns, int width, int height)
    {
        auto *ctrl = new wxDataViewListCtrl(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxDV_SINGLE | wxDV_ROW_LINES);
        List  list{ctrl, {}, width, height};
        for (const auto &[label, column_width] : columns) {
#ifdef _WIN32
            // Draws the selected row readable in dark mode, as in PrintHostQueueDialog
            ctrl->AppendColumn(new wxDataViewColumn(label, new TextRenderer(), ctrl->GetColumnCount(), FromDIP(column_width), wxALIGN_LEFT,
                                                    wxDATAVIEW_COL_RESIZABLE));
#else
            ctrl->AppendTextColumn(label, wxDATAVIEW_CELL_INERT, FromDIP(column_width), wxALIGN_LEFT, wxDATAVIEW_COL_RESIZABLE);
#endif
            list.column_widths.push_back(column_width);
        }
        ctrl->SetMinSize(wxSize(FromDIP(width), FromDIP(height)));
        m_lists.push_back(std::move(list));
        return ctrl;
    }

    // A section of the summary: a title over a list
    wxDataViewListCtrl *add_section(wxWindow *parent, wxSizer *sizer, const wxString &title, const std::vector<std::pair<wxString, int>> &columns)
    {
        auto *column = new wxBoxSizer(wxVERTICAL);
        auto *label  = new wxStaticText(parent, wxID_ANY, title);
        label->SetFont(Label::Head_14);
        column->Add(label, 0, wxBOTTOM, FromDIP(4));
        int width = 0;
        for (const auto &c : columns)
            width += c.second;
        wxDataViewListCtrl *list = add_list(parent, columns, width + 10, kSummaryHeight);
        column->Add(list, 1, wxEXPAND);
        sizer->Add(column, 1, wxEXPAND | wxALL, FromDIP(5));
        return list;
    }

    // The summary page: how many prints printed fine, overall and by preset, the most common failures, the filament
    // used per month and how the print time estimate compares with the real times
    wxWindow *create_summary(wxWindow *parent, const json &log)
    {
        auto *page = new wxPanel(parent);
        page->SetBackgroundColour(*wxWHITE);
        auto *sizer = new wxBoxSizer(wxVERTICAL);

        PrintLogSummary summary;
        try {
            summary = summarize_print_log(log);
        } catch (const std::exception &) {
            // Left empty for a log edited by hand into a shape it cannot be read in
        }
        const auto percent = [](double fraction) { return wxString::Format("%.0f%%", fraction * 100.); };
        wxString   overview;
        if (summary.total.prints == 0)
            overview = _L("No print results logged yet.");
        else
            // TRN In the print log summary. %1% is the number of logged prints, %2% how many of them printed fine, %3% that
            // as a percentage, such as "83%".
            overview = format_wxstr(_L_PLURAL("%1% print logged, %2% printed fine (%3%).", "%1% prints logged, %2% printed fine (%3%).",
                                              summary.total.prints),
                                    summary.total.prints, summary.total.successes, percent(summary.total.success_rate()));
        auto *overview_text = new wxStaticText(page, wxID_ANY, overview);
        overview_text->SetFont(Label::Head_14);
        sizer->Add(overview_text, 0, wxALL, FromDIP(5));

        const auto add_counts = [&percent](wxDataViewListCtrl *list, const std::vector<std::pair<std::string, PrintLogCount>> &counts) {
            for (const auto &[name, count] : counts) {
                wxVector<wxVariant> row;
                row.push_back(wxVariant(from_u8(name)));
                row.push_back(wxVariant(wxString::Format("%d", int(count.prints))));
                row.push_back(wxVariant(wxString::Format("%d (%s)", int(count.successes), percent(count.success_rate()))));
                list->AppendItem(row);
            }
        };
        auto *top = new wxBoxSizer(wxHORIZONTAL);
        add_counts(add_section(page, top, _L("By filament preset"), {{_L("Filament preset"), 190}, {_L("Prints"), 60}, {_L("Printed fine"), 100}}),
                   summary.by_filament);
        add_counts(add_section(page, top, _L("By process preset"), {{_L("Process preset"), 190}, {_L("Prints"), 60}, {_L("Printed fine"), 100}}),
                   summary.by_process);
        sizer->Add(top, 1, wxEXPAND);

        auto *bottom   = new wxBoxSizer(wxHORIZONTAL);
        auto *failures = add_section(page, bottom, _L("Most common failures"), {{_L("Failure"), 210}, {_L("Prints"), 60}});
        for (const auto &[kind, count] : summary.failure_reasons) {
            wxVector<wxVariant> row;
            row.push_back(wxVariant(from_u8(kind_label(kind))));
            row.push_back(wxVariant(wxString::Format("%d", int(count))));
            failures->AppendItem(row);
        }
        auto *months = add_section(page, bottom, _L("Filament used per month"), {{_L("Month"), 90}, {_L("Filament"), 90}});
        months->SetToolTip(_L("The filament weight of the logged prints that are linked to a slice, failed ones included, by the month they were logged in."));
        for (const auto &[month, grams] : summary.filament_g_by_month) {
            wxVector<wxVariant> row;
            row.push_back(wxVariant(from_u8(month)));
            row.push_back(wxVariant(wxString::Format("%.1f g", grams)));
            months->AppendItem(row);
        }
        auto *times = add_section(page, bottom, _L("Print time estimate"), {{_L("Printer preset"), 150}, {_L("Compared with real prints"), 260}});
        for (const auto &[printer, correction] : summary.time_corrections) {
            wxString status;
            if (correction.valid()) {
                const wxString change = percent(std::abs(correction.typical_change));
                if (correction.typical_change >= 0.005)
                    // TRN In the print log summary. %1% is a percentage, such as "7%", %2% the number of prints it is learned from.
                    status = format_wxstr(_L_PLURAL("Prints take %1% longer than estimated (%2% print).",
                                                    "Prints take %1% longer than estimated (%2% prints).", correction.prints),
                                          change, correction.prints);
                else if (correction.typical_change <= -0.005)
                    // TRN In the print log summary. %1% is a percentage, such as "7%", %2% the number of prints it is learned from.
                    status = format_wxstr(_L_PLURAL("Prints take %1% less time than estimated (%2% print).",
                                                    "Prints take %1% less time than estimated (%2% prints).", correction.prints),
                                          change, correction.prints);
                else
                    // TRN In the print log summary. %1% is the number of prints compared.
                    status = format_wxstr(_L_PLURAL("Prints take as long as estimated (%1% print).",
                                                    "Prints take as long as estimated (%1% prints).", correction.prints),
                                          correction.prints);
            } else if (correction.usable < kMinPrintsForTimeCorrection)
                // TRN In the print log summary. %1% is the number of successful prints with both an estimated and a real
                // print time, %2% how many are needed.
                status = format_wxstr(_L_PLURAL("Not enough prints yet: %1% with a known print time, %2% needed.",
                                                "Not enough prints yet: %1% with a known print time, %2% needed.", correction.usable),
                                      correction.usable, kMinPrintsForTimeCorrection);
            else
                status = _L("The print times vary too much to correct the estimate.");
            wxVector<wxVariant> row;
            row.push_back(wxVariant(from_u8(printer)));
            row.push_back(wxVariant(status));
            times->AppendItem(row);
        }
        sizer->Add(bottom, 1, wxEXPAND);

        page->SetSizer(sizer);
        return page;
    }

    const json *selected() const
    {
        const int row = m_list->GetSelectedRow();
        return row >= 0 && size_t(row) < m_entries.size() ? &m_entries[size_t(row)] : nullptr;
    }

    void show_selected()
    {
        const json *e = selected();
        m_use->Enable(e != nullptr && has_settings(*e));
        if (e == nullptr)
            return;
        try {
            m_text->SetValue(from_u8(format_entry(*e)));
        } catch (const std::exception &) {
            // An entry edited by hand or written with a NaN (stored as null) is shown as unreadable, not fatal.
            m_text->SetValue(_L("(An entry of the log could not be read.)"));
        }
    }

    void on_use()
    {
        const json *e = selected();
        if (e == nullptr || !has_settings(*e))
            return;
        MessageDialog dlg(this, _L("Replace the current settings with the ones this print used? Unsaved changes to your presets will be overwritten."),
                          _L("Use These Settings"), wxYES_NO | wxICON_QUESTION);
        if (dlg.ShowModal() != wxID_YES)
            return;
        // Applied once the log is closed, so the tabs and the sidebar reload under no modal dialog
        m_entry_to_use = *e;
        EndModal(wxID_OK);
    }

    std::vector<json>   m_entries; // Newest first, as the list shows them
    json                m_entry_to_use;
    std::vector<List>   m_lists;
    TabCtrl            *m_tabs{nullptr};
    wxSimplebook       *m_book{nullptr};
    wxDataViewListCtrl *m_list{nullptr};
    wxTextCtrl         *m_text{nullptr};
    Button             *m_use{nullptr};
};

} // namespace

void render_print_log_legend(ImGuiWrapper &imgui, float window_padding, int layer_number, double layer_z)
{
    ImGui::Dummy({window_padding, window_padding});
    ImGui::SameLine();
    if (imgui.button(_L("Log print result"), _L("Record how a print of this plate came out, and at which layer it failed, with the settings it was sliced with.")))
        wxGetApp().CallAfter([layer_number, layer_z]() { log_print_result(layer_number, layer_z); });
}

const PrintTimeCorrection &logged_print_time_correction(const std::string &printer_preset)
{
    // Read again when the log was saved here, written by another instance (its time changed) or the printer changed.
    static struct
    {
        bool                valid{false};
        unsigned            saves{0};
        std::time_t         written{0};
        std::string         printer;
        PrintTimeCorrection correction;
    } cache;
    boost::system::error_code ec;
    std::time_t               written = boost::filesystem::last_write_time(log_path(), ec);
    if (ec)
        written = 0;
    if (!cache.valid || cache.saves != s_log_saves || cache.written != written || cache.printer != printer_preset) {
        json log;
        load_log(log);
        cache.valid      = true;
        cache.saves      = s_log_saves;
        cache.written    = written;
        cache.printer    = printer_preset;
        cache.correction = print_time_correction(log, printer_preset);
    }
    return cache.correction;
}

void render_print_time_correction(ImGuiWrapper &imgui, float window_padding, double estimate_s)
{
    GUI_App &app = wxGetApp();
    if (app.app_config == nullptr || !app.app_config->get_bool("correct_print_time_from_log") || app.preset_bundle == nullptr || estimate_s <= 0.)
        return;
    const PrintTimeCorrection &correction = logged_print_time_correction(app.preset_bundle->printers.get_selected_preset_name());
    if (!correction.valid())
        return;
    ImGui::Dummy({window_padding, window_padding});
    ImGui::SameLine();
    // TRN In the G-code preview, under the estimated print time. %1% is a print time such as "2h14m", %2% the number of
    // logged prints it was learned from.
    imgui.text(format_wxstr(_L_PLURAL("Estimated from your prints: %1% (%2% print)", "Estimated from your prints: %1% (%2% prints)", correction.prints),
                            short_time(get_time_dhms(static_cast<float>(correction.corrected(estimate_s)))), correction.prints));
    if (ImGui::IsItemHovered())
        imgui.tooltip(_L("The estimate corrected by how long your completed prints with this printer preset really took, as the print log "
                         "records them. The G-code and the print time it exports are not changed. You can turn this off in the preferences."),
                      ImGui::GetFontSize() * 30.f);
}

void show_print_log()
{
    json entry;
    {
        PrintLogDialog dlg;
        dlg.ShowModal();
        entry = dlg.entry_to_use();
    }
    if (!entry.is_null())
        use_logged_settings(entry);
}

std::string sent_print_key(const std::string &file_name)
{
    std::string key = file_name;
    for (bool stripped = true; stripped;) {
        stripped = false;
        for (const std::string extension : {".3mf", ".gcode"})
            if (boost::iends_with(key, extension)) {
                key.erase(key.size() - extension.size());
                stripped = true;
            }
    }
    // As MoonrakerPrinterAgent names an upload after its job
    std::replace_if(key.begin(), key.end(), [](char c) {
        const auto byte = static_cast<unsigned char>(c);
        return byte < 0x20 || byte == 0x7F || std::string_view("\"#;*/\\").find(c) != std::string_view::npos;
    }, '_');
    key.erase(0, key.find_first_not_of(". "));
    boost::to_lower(key);
    return key;
}

std::string sent_print_settings(int plate_idx)
{
    Plater    *plater = wxGetApp().plater();
    PartPlate *plate  = plater != nullptr && plate_idx >= 0 ? plater->get_partplate_list().get_plate(plate_idx) : nullptr;
    return plate != nullptr ? plate_settings(*plater, *plate).dump() : std::string();
}

void remember_sent_print(const std::string &file_name, const std::string &dev_id, const std::string &settings)
{
    const std::string key = sent_print_key(file_name);
    if (settings.empty() || key.empty())
        return;
    json parsed = json::parse(settings, nullptr, false);
    if (!parsed.is_object())
        return;
    auto &prints = sent_prints();
    prints.push_back({key, dev_id, std::move(parsed)});
    // A session sends a few prints; past this many the oldest are forgotten
    if (prints.size() > 100)
        prints.erase(prints.begin());
}

void register_print_end_prompt()
{
    MoonrakerPrinterAgent::set_print_end_handler([](const MoonrakerPrintEnd &end) { prompt_print_result(end); });
}

}} // namespace Slic3r::GUI
