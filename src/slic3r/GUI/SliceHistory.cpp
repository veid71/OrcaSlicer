#include "SliceHistory.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <functional>
#include <iterator>
#include <optional>
#include <set>

#include <imgui/imgui.h>

#include "libslic3r/GCode/GCodeProcessor.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/Utils.hpp"

#include "GUI.hpp"
#include "GUI_App.hpp"
#include "GUI_ObjectList.hpp"
#include "I18N.hpp"
#include "ImGuiWrapper.hpp"
#include "MainFrame.hpp"
#include "MsgDialog.hpp"
#include "PartPlate.hpp"
#include "Plater.hpp"
#include "format.hpp"

namespace Slic3r { namespace GUI {

namespace {

// Keys derived from other settings or naming bookkeeping: they change whenever something else
// does, so listing them would only repeat a change already shown.
const std::set<std::string> &ignored_keys()
{
    static const std::set<std::string> keys{"different_settings_to_system", "inherits_group", "inherits", "compatible_printers_condition_cummulative"};
    return keys;
}

SliceSettingsSnapshot capture_settings(const PresetBundle &presets, const std::vector<ModelObject *> &objects, const DynamicPrintConfig &plate_config)
{
    auto capture = [](const PresetCollection &collection, SliceSettingsSnapshot::Collection &out) {
        out.selected = collection.get_selected_preset_name();
        out.edited   = collection.get_edited_preset().config;
    };
    SliceSettingsSnapshot snap;
    capture(presets.prints, snap.prints);
    capture(presets.filaments, snap.filaments);
    capture(presets.printers, snap.printers);
    snap.filament_presets = presets.filament_presets;
    snap.project_config   = presets.project_config;
    for (const ModelObject *object : objects) {
        snap.object_names[object->id().id]   = object->name;
        snap.object_configs[object->id().id] = object->config.get();
        for (const ModelVolume *volume : object->volumes)
            snap.volume_configs[volume->id().id] = volume->config.get();
        for (const auto &[range, config] : object->layer_config_ranges)
            snap.layer_range_configs[object->id().id][range] = config.get();
    }
    snap.plate_config = plate_config;
    return snap;
}

std::string shorten(std::string value)
{
    constexpr size_t kMax = 28;
    if (value.size() > kMax) {
        size_t cut = kMax - 3;
        while (cut > 0 && (static_cast<unsigned char>(value[cut]) & 0xC0) == 0x80) // inside a UTF-8 character
            --cut;
        value = value.substr(0, cut) + "...";
    }
    return value;
}

std::string option_value(const DynamicPrintConfig &config, const std::string &key)
{
    const ConfigOption *opt = config.option(key);
    return opt == nullptr ? std::string("-") : shorten(opt->serialize());
}

void add_config_changes(const DynamicPrintConfig &from, const DynamicPrintConfig &to, const std::string &prefix, std::vector<SettingChange> &out)
{
    std::set<std::string> keys;
    for (const std::string &key : from.keys())
        keys.insert(key);
    for (const std::string &key : to.keys())
        keys.insert(key);
    for (const std::string &key : keys) {
        if (ignored_keys().count(key))
            continue;
        const ConfigOption *a = from.option(key);
        const ConfigOption *b = to.option(key);
        if (a != nullptr && b != nullptr && *a == *b)
            continue;
        out.push_back({key, prefix + setting_label(key), option_value(from, key), option_value(to, key)});
    }
}

bool same_objects(const std::map<size_t, DynamicPrintConfig> &a, const std::map<size_t, DynamicPrintConfig> &b)
{
    // Objects added or removed since are a model change, not a settings change: compare those both have.
    for (const auto &[id, config] : a) {
        auto it = b.find(id);
        if (it != b.end() && !(it->second == config))
            return false;
    }
    return true;
}

bool same_global_settings(const DynamicPrintConfig &a, const DynamicPrintConfig &b)
{
    for (const std::string &key : a.diff(b))
        if (!ignored_keys().count(key))
            return false;
    for (const std::string &key : b.keys())
        if (!a.has(key) && !ignored_keys().count(key))
            return false;
    return true;
}

} // namespace

std::string setting_label(const std::string &key)
{
    const ConfigOptionDef *def = print_config_def.get(key);
    if (def == nullptr || def->label.empty())
        return key;
    std::string label = _u8L(def->label.c_str());
    if (!def->category.empty() && (def->label == "Speed" || def->label == "Acceleration" || def->label == "Jerk"))
        // TRN %1% is a settings category, %2% a setting in it: "Speed", "Acceleration" or "Jerk".
        label = format(_u8L_CONTEXT("%1% %2%", "Setting in category"), _u8L(def->category.c_str()), label);
    return label;
}

bool SliceHistory::record(size_t plate, size_t gcode_stamp, const DynamicPrintConfig &plate_config, const Print &print,
                          const GCodeProcessorResult &result, const PresetBundle &presets, const std::vector<ModelObject *> &objects)
{
    if (auto [it, inserted] = m_gcode_stamps.try_emplace(plate, gcode_stamp); !inserted) {
        if (it->second == gcode_stamp)
            return false;
        it->second = gcode_stamp;
    }

    SliceRecord rec;
    rec.plate     = plate;
    rec.when      = std::time(nullptr);
    rec.time_s    = result.print_statistics.modes[static_cast<size_t>(PrintEstimatedStatistics::ETimeMode::Normal)].time;
    const PrintStatistics &ps = print.print_statistics();
    rec.weight_g    = ps.total_weight;
    rec.length_mm   = ps.total_used_filament;
    rec.cost        = ps.total_cost;
    rec.full_config = print.full_print_config();
    rec.settings    = capture_settings(presets, objects, plate_config);

    if (const SliceRecord *last = latest(plate);
        last != nullptr && same_settings(*last, rec) && std::abs(last->time_s - rec.time_s) < 1. && std::abs(last->weight_g - rec.weight_g) < 0.01)
        return false;

    rec.seq = m_next_seq++;
    m_records.push_back(std::move(rec));
    if (m_originals.find(plate) == m_originals.end())
        m_originals[plate] = m_records.back().seq;
    trim();
    return true;
}

void SliceHistory::trim()
{
    while (m_records.size() > kMaxRecords) {
        // Drop the oldest slice that is no plate's original.
        auto it = std::find_if(m_records.begin(), m_records.end(), [this](const SliceRecord &r) {
            auto orig = m_originals.find(r.plate);
            return orig == m_originals.end() || orig->second != r.seq;
        });
        if (it == m_records.end())
            break;
        const uint64_t seq = it->seq;
        m_records.erase(it);
        for (auto c = m_comparisons.begin(); c != m_comparisons.end();)
            c = c->first.first == seq || c->first.second == seq ? m_comparisons.erase(c) : std::next(c);
    }
}

void SliceHistory::clear()
{
    m_records.clear();
    m_originals.clear();
    m_comparisons.clear();
    m_gcode_stamps.clear();
    m_before_restore.reset();
}

const SliceHistory::Comparison &SliceHistory::compare(const SliceRecord &from, const SliceRecord &to) const
{
    auto [it, inserted] = m_comparisons.try_emplace({from.seq, to.seq});
    if (inserted) {
        it->second.same    = same_settings(from, to);
        it->second.changes = changed_settings(from, to);
    }
    return it->second;
}

const SliceRecord *SliceHistory::find(uint64_t seq) const
{
    auto it = std::find_if(m_records.begin(), m_records.end(), [seq](const SliceRecord &r) { return r.seq == seq; });
    return it == m_records.end() ? nullptr : &*it;
}

const SliceRecord *SliceHistory::latest(size_t plate) const
{
    auto it = std::find_if(m_records.rbegin(), m_records.rend(), [plate](const SliceRecord &r) { return r.plate == plate; });
    return it == m_records.rend() ? nullptr : &*it;
}

const SliceRecord *SliceHistory::original(size_t plate) const
{
    auto it = m_originals.find(plate);
    return it == m_originals.end() ? nullptr : find(it->second);
}

void SliceHistory::set_original(size_t plate, uint64_t seq)
{
    if (const SliceRecord *rec = find(seq); rec != nullptr && rec->plate == plate)
        m_originals[plate] = seq;
}

bool SliceHistory::same_settings(const SliceRecord &a, const SliceRecord &b)
{
    return same_global_settings(a.full_config, b.full_config) && same_objects(a.settings.object_configs, b.settings.object_configs) &&
           same_objects(a.settings.volume_configs, b.settings.volume_configs) &&
           a.settings.layer_range_configs == b.settings.layer_range_configs;
}

std::vector<SettingChange> SliceHistory::changed_settings(const SliceRecord &from, const SliceRecord &to)
{
    std::vector<SettingChange> out;
    add_config_changes(from.full_config, to.full_config, std::string(), out);
    for (const auto &[id, config] : from.settings.object_configs) {
        auto it = to.settings.object_configs.find(id);
        if (it == to.settings.object_configs.end())
            continue;
        auto name = to.settings.object_names.find(id);
        add_config_changes(config, it->second, (name != to.settings.object_names.end() ? name->second : std::string("?")) + ": ", out);
    }
    // Height range modifiers of objects both slices have, range by range.
    for (const auto &[id, from_ranges] : from.settings.layer_range_configs) {
        auto to_ranges = to.settings.layer_range_configs.find(id);
        if (to_ranges == to.settings.layer_range_configs.end())
            continue;
        auto              name   = to.settings.object_names.find(id);
        const std::string object = name != to.settings.object_names.end() ? name->second : std::string("?");
        for (const auto &[range, config] : from_ranges) {
            auto other = to_ranges->second.find(range);
            const std::string prefix = format("%1% %2%-%3% mm: ", object, range.first, range.second);
            add_config_changes(config, other != to_ranges->second.end() ? other->second : DynamicPrintConfig(), prefix, out);
        }
        for (const auto &[range, config] : to_ranges->second)
            if (from_ranges.find(range) == from_ranges.end())
                add_config_changes(DynamicPrintConfig(), config, format("%1% %2%-%3% mm: ", object, range.first, range.second), out);
    }
    return out;
}

void reload_restored_presets(const std::function<void(PresetBundle &)>       &set_filaments,
                             const std::function<void(DynamicPrintConfig &)> &set_project_config)
{
    PresetBundle *presets = wxGetApp().preset_bundle;
    Plater       *plater  = wxGetApp().plater();
    if (presets == nullptr || plater == nullptr)
        return;
    presets->update_compatible(PresetSelectCompatibleType::Never);
    presets->update_multi_material_filament_presets();
    set_filaments(*presets);
    wxGetApp().load_current_presets(false, false);
    // Switching printers re-derives some project settings, so these go back last (as in G-code preview rollback).
    set_project_config(presets->project_config);
    plater->sidebar().update_presets(Preset::TYPE_PRINTER);
}

bool restore_slice_settings(const SliceRecord &record, std::vector<std::string> &problems)
{
    Plater       *plater  = wxGetApp().plater();
    PresetBundle *presets = wxGetApp().preset_bundle;
    if (plater == nullptr || presets == nullptr)
        return false;
    const SliceSettingsSnapshot &snap = record.settings;

    plater->take_snapshot(_u8L("Restore slice settings"));

    bool any = false;
    auto restore = [&problems, &any](PresetCollection &collection, const SliceSettingsSnapshot::Collection &saved) {
        if (collection.find_preset(saved.selected, false) == nullptr) {
            problems.push_back(format(_u8L("The preset \"%1%\" no longer exists, so its settings were not restored."), saved.selected));
            return;
        }
        collection.select_preset_by_name(saved.selected, true);
        collection.get_edited_preset().config = saved.edited;
        collection.update_dirty();
        any = true;
    };
    restore(presets->printers, snap.printers);
    restore(presets->prints, snap.prints);
    restore(presets->filaments, snap.filaments);
    reload_restored_presets([&snap](PresetBundle &bundle) { bundle.filament_presets = snap.filament_presets; },
                            [&snap](DynamicPrintConfig &project_config) { project_config = snap.project_config; });

    ObjectList *obj_list = wxGetApp().obj_list();
    size_t      missing  = 0;
    for (const auto &[id, config] : snap.object_configs) {
        auto it = std::find_if(plater->model().objects.begin(), plater->model().objects.end(), [id = id](const ModelObject *o) { return o->id().id == id; });
        if (it == plater->model().objects.end()) {
            ++missing;
            continue;
        }
        ModelObject *object = *it;
        object->config.assign_config(config);
        if (auto ranges = snap.layer_range_configs.find(id); ranges != snap.layer_range_configs.end()) {
            t_layer_config_ranges restored;
            for (const auto &[range, range_config] : ranges->second)
                restored[range].assign_config(range_config);
            object->layer_config_ranges = std::move(restored);
        } else
            object->layer_config_ranges.clear();
        for (ModelVolume *volume : object->volumes)
            if (auto vc = snap.volume_configs.find(volume->id().id); vc != snap.volume_configs.end()) {
                volume->config.assign_config(vc->second);
                if (obj_list != nullptr)
                    obj_list->object_config_options_changed({object, volume});
            }
        if (obj_list != nullptr)
            obj_list->object_config_options_changed({object, nullptr});
        any = true;
    }
    if (missing > 0)
        problems.push_back(into_u8(format_wxstr(_L_PLURAL("%1% object from that slice has been deleted, so its settings were skipped.",
                                                          "%1% objects from that slice have been deleted, so their settings were skipped.", missing),
                                                missing)));

    for (PartPlate *plate : plater->get_partplate_list().get_plate_list())
        if (plate->id().id == record.plate) {
            *plate->config() = snap.plate_config;
            any = true;
        }
    if (obj_list != nullptr)
        obj_list->reload_all_plates();

    plater->update_project_dirty_from_presets();
    plater->update();
    return any;
}

namespace {

const ImVec4 kColLess{0.35f, 0.80f, 0.45f, 1.f};

std::string signed_time(double seconds)
{
    const char *sign = seconds < 0 ? "-" : "+";
    return sign + short_time(get_time_dhms(float(std::abs(seconds))));
}

// Shows "label: +12m" coloured by direction, or nothing when the difference is negligible.
void delta_line(const std::string &label, double delta, double negligible, const std::string &text, float window_padding, float value_x)
{
    if (std::abs(delta) < negligible)
        return;
    ImGui::Dummy({window_padding, window_padding});
    ImGui::SameLine();
    ImGuiWrapper::text(label + ":");
    ImGui::SameLine(value_x);
    ImGuiWrapper::text_colored(delta > 0 ? ImGuiWrapper::COL_ORANGE_LIGHT : kColLess, text);
}

std::string clock_time(std::time_t when)
{
    char buf[16];
    std::tm  tm_local{};
#ifdef _WIN32
    localtime_s(&tm_local, &when);
#else
    localtime_r(&when, &tm_local);
#endif
    std::strftime(buf, sizeof(buf), "%H:%M:%S", &tm_local);
    return buf;
}

void show_changes_tooltip(ImGuiWrapper &imgui, const std::vector<SettingChange> &changes)
{
    constexpr size_t kMaxLines = 25;
    std::string      text;
    for (size_t i = 0; i < changes.size() && i < kMaxLines; ++i) {
        const SettingChange &c = changes[i];
        text += c.label + ": " + c.from + "  ->  " + c.to + "\n";
    }
    if (changes.size() > kMaxLines)
        text += into_u8(format_wxstr(_L("...and %1% more"), changes.size() - kMaxLines));
    imgui.tooltip(text, ImGui::GetFontSize() * 40.f);
}

void ask_and_restore(uint64_t seq, bool reslice)
{
    wxGetApp().CallAfter([seq, reslice]() {
        Plater *plater = wxGetApp().plater();
        if (plater == nullptr)
            return;
        if (plater->slice_history().find(seq) == nullptr)
            return;
        MessageDialog dlg(wxGetApp().mainframe,
                          _L("Replace the current settings with the settings of that slice?\n\nUnsaved changes to your presets and object settings will be overwritten. The model itself is not changed."),
                          _L("Restore slice settings"), wxYES_NO | wxICON_QUESTION);
        if (dlg.ShowModal() != wxID_YES)
            return;
        // Looked up again: a slice finishing while the dialog was open may have dropped it. Copied, as
        // restoring re-slices, which adds records and may drop others.
        const SliceRecord *rec = plater->slice_history().find(seq);
        if (rec == nullptr)
            return;
        const SliceRecord        copy = *rec;
        // What the restore replaces, for "Undo restore".
        std::optional<SliceRecord> before;
        for (PartPlate *plate : plater->get_partplate_list().get_plate_list())
            if (plate->id().id == copy.plate) {
                before.emplace();
                before->plate    = copy.plate;
                before->when     = std::time(nullptr);
                before->settings = capture_settings(*wxGetApp().preset_bundle, plate->get_objects_on_this_plate(), *plate->config());
            }
        std::vector<std::string> problems;
        const bool               ok = restore_slice_settings(copy, problems);
        if (ok && before)
            plater->slice_history().set_before_restore(std::move(*before));
        if (!problems.empty()) {
            std::string text;
            for (const std::string &p : problems)
                text += p + "\n";
            MessageDialog(wxGetApp().mainframe, from_u8(text), _L("Restore slice settings"), wxOK | wxICON_WARNING).ShowModal();
        }
        if (ok && reslice)
            plater->reslice();
    });
}

// Puts back the settings the last restore of `plate` replaced.
void ask_and_undo_restore(size_t plate)
{
    wxGetApp().CallAfter([plate]() {
        Plater *plater = wxGetApp().plater();
        if (plater == nullptr || plater->slice_history().before_restore(plate) == nullptr)
            return;
        MessageDialog dlg(wxGetApp().mainframe,
                          _L("Put back the settings you had before the last restore?\n\nChanges made since the restore will be overwritten. The model itself is not changed."),
                          _L("Undo restore"), wxYES_NO | wxICON_QUESTION);
        if (dlg.ShowModal() != wxID_YES)
            return;
        const SliceRecord *before = plater->slice_history().before_restore(plate);
        if (before == nullptr)
            return;
        const SliceRecord copy = *before;
        plater->slice_history().clear_before_restore();
        std::vector<std::string> problems;
        const bool               ok = restore_slice_settings(copy, problems);
        if (!problems.empty()) {
            std::string text;
            for (const std::string &p : problems)
                text += p + "\n";
            MessageDialog(wxGetApp().mainframe, from_u8(text), _L("Undo restore"), wxOK | wxICON_WARNING).ShowModal();
        }
        if (ok)
            plater->reslice();
    });
}

} // namespace

void render_slice_history_legend(ImGuiWrapper &imgui, float window_padding)
{
    Plater *plater = wxGetApp().plater();
    if (plater == nullptr)
        return;
    SliceHistory      &history = plater->slice_history();
    const PartPlate   *curr    = plater->get_partplate_list().get_curr_plate();
    if (curr == nullptr)
        return;
    const size_t       plate   = curr->id().id;
    const SliceRecord *cur     = history.latest(plate);
    const SliceRecord *orig    = history.original(plate);
    if (cur == nullptr || orig == nullptr)
        return;

    const std::string time_str   = _u8L("Time");
    const std::string weight_str = _u8L("Filament");
    const std::string cost_str   = _u8L("Cost");
    const float       value_x    = window_padding + 2 * ImGui::GetStyle().ItemSpacing.x +
                          std::max({ImGui::CalcTextSize(time_str.c_str()).x, ImGui::CalcTextSize(weight_str.c_str()).x, ImGui::CalcTextSize(cost_str.c_str()).x}) +
                          ImGui::CalcTextSize(":").x;

    ImGui::Spacing();
    ImGui::Dummy({window_padding, window_padding});
    ImGui::SameLine();
    imgui.title(_u8L("Compared to original"));

    if (cur->seq == orig->seq) {
        ImGui::Dummy({window_padding, window_padding});
        ImGui::SameLine();
        imgui.text(_u8L("This slice is the original. Later slices of this plate are compared with it."));
    } else {
        const SliceHistory::Comparison &comparison = history.compare(*orig, *cur);
        const bool                      same       = comparison.same;
        if (same) {
            ImGui::Dummy({window_padding, window_padding});
            ImGui::SameLine();
            ImGuiWrapper::text_colored(kColLess, _u8L("Matches the original settings"));
        }
        char buf[64];
        delta_line(time_str, cur->time_s - orig->time_s, 1., signed_time(cur->time_s - orig->time_s), window_padding, value_x);
        ::sprintf(buf, "%+.1f g", cur->weight_g - orig->weight_g);
        delta_line(weight_str, cur->weight_g - orig->weight_g, 0.05, buf, window_padding, value_x);
        ::sprintf(buf, "%+.2f", cur->cost - orig->cost);
        delta_line(cost_str, cur->cost - orig->cost, 0.005, buf, window_padding, value_x);

        if (!same) {
            const std::vector<SettingChange> &changes = comparison.changes;
            if (!changes.empty()) {
                ImGui::Dummy({window_padding, window_padding});
                ImGui::SameLine();
                imgui.text(into_u8(format_wxstr(_L_PLURAL("%1% setting changed (hover to list)", "%1% settings changed (hover to list)", changes.size()), changes.size())));
                if (ImGui::IsItemHovered())
                    show_changes_tooltip(imgui, changes);
            }
            ImGui::Dummy({window_padding, window_padding});
            ImGui::SameLine();
            if (imgui.button(_L("Revert to original"), _L("Put every setting back the way it was for the original slice, then slice again.")))
                ask_and_restore(orig->seq, true);
            ImGui::SameLine();
        } else {
            ImGui::Dummy({window_padding, window_padding});
            ImGui::SameLine();
        }
        if (imgui.button(_L("Make this the original"), _L("Compare later slices with this one instead.")))
            history.set_original(plate, cur->seq);
    }
    if (history.before_restore(plate) != nullptr) {
        ImGui::Dummy({window_padding, window_padding});
        ImGui::SameLine();
        if (imgui.button(_L("Undo restore"), _L("Put back the settings you had before the last restore, then slice again.")))
            ask_and_undo_restore(plate);
    }

    // Every slice of this plate, newest first.
    ImGui::Dummy({window_padding, window_padding});
    ImGui::SameLine();
    if (!ImGui::TreeNode(_u8L("Slice history").c_str()))
        return;
    if (ImGui::BeginTable("##slice_history", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn(_u8L("Sliced at").c_str());
        ImGui::TableSetupColumn(time_str.c_str());
        ImGui::TableSetupColumn(weight_str.c_str());
        ImGui::TableSetupColumn(cost_str.c_str());
        ImGui::TableSetupColumn("");
        ImGui::TableHeadersRow();
        const auto &records = history.records();
        for (auto it = records.rbegin(); it != records.rend(); ++it) {
            const SliceRecord &rec = *it;
            if (rec.plate != plate)
                continue;
            ImGui::PushID(int(rec.seq));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            std::string when = clock_time(rec.when);
            if (rec.seq == orig->seq)
                // TRN %1% is the time a slice was made, in the slice history of the preview.
                when = format(_u8L("%1% (original)"), when);
            else if (rec.seq == cur->seq)
                // TRN %1% is the time a slice was made, in the slice history of the preview.
                when = format(_u8L("%1% (current)"), when);
            ImGuiWrapper::text(when);
            if (ImGui::IsItemHovered() && rec.seq != orig->seq) {
                const std::vector<SettingChange> &changes = history.compare(*orig, rec).changes;
                if (!changes.empty())
                    show_changes_tooltip(imgui, changes);
            }
            ImGui::TableNextColumn();
            ImGuiWrapper::text(short_time(get_time_dhms(float(rec.time_s))));
            ImGui::TableNextColumn();
            char buf[64];
            ::sprintf(buf, "%.1f g", rec.weight_g);
            ImGuiWrapper::text(buf);
            ImGui::TableNextColumn();
            ::sprintf(buf, "%.2f", rec.cost);
            ImGuiWrapper::text(buf);
            ImGui::TableNextColumn();
            if (rec.seq != cur->seq) {
                if (ImGui::SmallButton(_u8L("Restore").c_str()))
                    ask_and_restore(rec.seq, true);
                ImGui::SameLine();
            }
            if (rec.seq != orig->seq && ImGui::SmallButton(_u8L("Make original").c_str()))
                history.set_original(plate, rec.seq);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::TreePop();
}

}} // namespace Slic3r::GUI
