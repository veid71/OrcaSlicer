#pragma once

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "libslic3r/PrintConfig.hpp"

namespace Slic3r {

class ModelObject;
class Print;
class PresetBundle;
struct GCodeProcessorResult;

namespace GUI {

class ImGuiWrapper;

// Everything the user can edit that decides how a plate slices: the selected presets with their
// unsaved edits, and the per-object and per-part overrides. Restoring it puts the settings back
// without touching the model's geometry or placement.
struct SliceSettingsSnapshot
{
    struct Collection
    {
        std::string        selected;
        DynamicPrintConfig edited;
    };
    Collection                          prints, filaments, printers;
    std::vector<std::string>            filament_presets;
    DynamicPrintConfig                  project_config;
    // The objects on the sliced plate, keyed by ObjectID, which stays stable while the object exists.
    std::map<size_t, DynamicPrintConfig> object_configs;
    std::map<size_t, DynamicPrintConfig> volume_configs;
    std::map<size_t, std::string>        object_names;
    // Height range modifiers, by ObjectID of their object.
    std::map<size_t, std::map<std::pair<double, double>, DynamicPrintConfig>> layer_range_configs;
    // The plate's own settings (print sequence, bed type and so on).
    DynamicPrintConfig                   plate_config;
};

// One finished slice of one plate.
struct SliceRecord
{
    uint64_t              seq{0};
    // The plate's ObjectID, which, unlike its index, survives deleting or moving other plates.
    size_t                plate{0};
    std::time_t           when{0};
    double                time_s{0.};
    double                weight_g{0.};
    double                length_mm{0.};
    double                cost{0.};
    // The config the print ran with, for listing what changed between two slices.
    DynamicPrintConfig    full_config;
    SliceSettingsSnapshot settings;
};

// The translated label of a print, filament or printer setting, with its category where the label alone is
// ambiguous ("Speed", "Acceleration", "Jerk"); the key itself when the setting has no label.
std::string setting_label(const std::string &key);

// One line of a settings comparison: "Wall loops: 2 -> 3".
struct SettingChange
{
    std::string key;
    std::string label;
    std::string from;
    std::string to;
};

// The slices of the open project, oldest first, and for each plate the slice that later slices
// are compared against (the "original"). The first slice of a plate becomes its original until the
// user picks another one.
class SliceHistory
{
public:
    static constexpr size_t kMaxRecords = 30;

    // Adds a finished slice. `objects` are the objects on the sliced plate: only their overrides are
    // recorded, so comparing and restoring a slice leaves the objects of other plates alone.
    // `gcode_stamp` identifies the G-code the run produced (the timestamp of its G-code export step):
    // a run that only exported or uploaded the plate's existing G-code reports the stamp again and
    // adds nothing, even if a setting that re-slices nothing (such as the file name format) changed.
    // Returns false when it repeats the plate's latest slice (same G-code, or same settings and same
    // results), which happens when a plate that is already sliced is reported again.
    bool record(size_t plate, size_t gcode_stamp, const DynamicPrintConfig &plate_config, const Print &print, const GCodeProcessorResult &result,
                const PresetBundle &presets, const std::vector<ModelObject *> &objects);
    void clear();

    const std::deque<SliceRecord> &records() const { return m_records; }
    const SliceRecord             *find(uint64_t seq) const;
    const SliceRecord             *latest(size_t plate) const;
    const SliceRecord             *original(size_t plate) const;
    void                           set_original(size_t plate, uint64_t seq);

    // What differs between two slices' settings, global settings first, then per-object overrides.
    static std::vector<SettingChange> changed_settings(const SliceRecord &from, const SliceRecord &to);
    static bool                       same_settings(const SliceRecord &a, const SliceRecord &b);

    // same_settings() and changed_settings() of two recorded slices, worked out once per pair, as the
    // preview legend shows them every frame. Records do not change once recorded.
    struct Comparison
    {
        bool                       same{false};
        std::vector<SettingChange> changes;
    };
    const Comparison &compare(const SliceRecord &from, const SliceRecord &to) const;

    // The settings the last restore replaced, so the restore can be undone as a whole: the undo stack holds the
    // object and plate settings but not the presets. Its plate is the plate the restore was for.
    void               set_before_restore(SliceRecord before) { m_before_restore = std::move(before); }
    const SliceRecord *before_restore(size_t plate) const { return m_before_restore && m_before_restore->plate == plate ? &*m_before_restore : nullptr; }
    void               clear_before_restore() { m_before_restore.reset(); }

private:
    void trim();

    std::deque<SliceRecord> m_records;
    // By the slices' seq; cleared with the records they were worked out from.
    mutable std::map<std::pair<uint64_t, uint64_t>, Comparison> m_comparisons;
    std::map<size_t, uint64_t> m_originals;
    // By plate, the gcode_stamp of the last run reported, recorded or not.
    std::map<size_t, size_t>   m_gcode_stamps;
    uint64_t                m_next_seq{1};
    std::optional<SliceRecord> m_before_restore;
};

// After presets were selected and edited in the preset bundle to put settings back, brings the rest of the app in
// line: `set_filaments` sets the filament presets once the printer's filament slots are known, the tabs and the
// sidebar reload, and `set_project_config` edits the project config last, as switching printers re-derives some of it.
void reload_restored_presets(const std::function<void(PresetBundle &)>       &set_filaments,
                             const std::function<void(DynamicPrintConfig &)> &set_project_config);

// Puts the settings of a recorded slice back into the presets, the sidebar and the objects.
// Objects deleted since the slice are skipped, and presets deleted since leave that part as it is;
// both are reported in `problems`. Returns false if nothing could be restored.
bool restore_slice_settings(const SliceRecord &record, std::vector<std::string> &problems);

// The "Compared to original" and "Slice history" sections of the G-code preview legend.
void render_slice_history_legend(ImGuiWrapper &imgui, float window_padding);

}} // namespace Slic3r::GUI
