#include "PrintLog.hpp"

#include <ctime>
#include <exception>
#include <stdexcept>
#include <string>
#include <vector>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>
#include <nlohmann/json.hpp>
#include <imgui/imgui.h>

#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include "libslic3r/GCode/GCodeProcessor.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/Utils.hpp"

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
#include "Widgets/ComboBox.hpp"
#include "Widgets/DialogButtons.hpp"
#include "Widgets/Label.hpp"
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
    PrintResultDialog(int layer_number, double layer_z)
        : DPIDialog(static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("Log Print Result"), wxDefaultPosition, wxDefaultSize,
                    wxCAPTION | wxCLOSE_BOX | wxRESIZE_BORDER)
    {
        SetBackgroundColour(*wxWHITE);
        SetFont(Label::Body_14);
        auto *sizer = new wxBoxSizer(wxVERTICAL);

        auto *where = new wxStaticText(this, wxID_ANY,
                                       format_wxstr(_L("Layer %1% (Z %2% mm) is the layer shown in the preview. Move the layer slider first to log a failure at another layer."),
                                                    layer_number, wxString::Format("%.2f", layer_z)));
        where->Wrap(FromDIP(420));
        sizer->Add(where, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

        auto *row = new wxBoxSizer(wxHORIZONTAL);
        row->Add(new wxStaticText(this, wxID_ANY, _L("Result:")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
        m_kind = new ::ComboBox(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(260), -1), 0, nullptr, wxCB_READONLY);
        for (const ResultKind &kind : result_kinds())
            m_kind->Append(_L(kind.label));
        m_kind->SetSelection(0);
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

void log_print_result(int layer_number, double layer_z)
{
    Plater *plater = wxGetApp().plater();
    if (plater == nullptr)
        return;
    PrintResultDialog dlg(layer_number, layer_z);
    if (dlg.ShowModal() != wxID_OK)
        return;

    PartPlate                  *plate  = plater->get_partplate_list().get_curr_plate();
    const PresetBundle         &bundle = *wxGetApp().preset_bundle;
    Print                      *print  = nullptr;
    GCodeProcessorResult       *result = nullptr;
    plate->get_print((PrintBase **) &print, &result, nullptr);

    json entry;
    entry["time"]     = std::time(nullptr);
    entry["result"]   = dlg.kind_id();
    entry["notes"]    = dlg.notes();
    entry["layer"]    = layer_number;
    entry["z"]        = layer_z;
    entry["project"]  = into_u8(plater->get_project_name());
    entry["plate"]    = plate->get_index() + 1;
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
    else
        plater->get_notification_manager()->push_notification(_u8L("Print result logged. See File > Print Log."));
}

std::string format_entry(const json &e)
{
    std::string text;
    char        when[32] = "";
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
    text += std::string(when) + "  " + kind_label(e.value("result", std::string("other")));
    text += "  -  " + e.value("project", std::string()) + ", " + format(_u8L("plate %1%"), e.value("plate", 1));
    text += "\n    " + format(_u8L("Layer %1% (Z %2% mm)"), e.value("layer", 0), e.value("z", 0.));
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

        json        log;
        std::string text;
        if (!load_log(log))
            text = _u8L("The print log could not be read.") + "\n\n";
        for (auto it = log.rbegin(); it != log.rend(); ++it) {
            if (!it->is_object())
                continue;
            try {
                text += format_entry(*it) + "\n\n";
            } catch (const std::exception &) {
                // An entry edited by hand or written with a NaN (stored as null) is skipped, not fatal.
                text += _u8L("(An entry of the log could not be read.)") + "\n\n";
            }
        }
        if (text.empty())
            text = _u8L("Nothing logged yet. Use \"Log print result\" in the preview after a print.");
        m_text = new wxTextCtrl(this, wxID_ANY, from_u8(text), wxDefaultPosition, wxSize(FromDIP(640), FromDIP(420)),
                                wxTE_MULTILINE | wxTE_READONLY | wxTE_DONTWRAP);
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

} // namespace

void render_print_log_legend(ImGuiWrapper &imgui, float window_padding, int layer_number, double layer_z)
{
    ImGui::Dummy({window_padding, window_padding});
    ImGui::SameLine();
    if (imgui.button(_L("Log print result"), _L("Record how a print of this plate came out, and at which layer it failed, with the settings it was sliced with.")))
        wxGetApp().CallAfter([layer_number, layer_z]() { log_print_result(layer_number, layer_z); });
}

void show_print_log()
{
    PrintLogDialog dlg;
    dlg.ShowModal();
}

}} // namespace Slic3r::GUI
