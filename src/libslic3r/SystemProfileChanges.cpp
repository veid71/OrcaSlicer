#include "SystemProfileChanges.hpp"

#include <cstdint>
#include <cstdio>
#include <exception>
#include <initializer_list>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <boost/algorithm/string/predicate.hpp>
#include "nlohmann/json.hpp"

#include "Config.hpp"
#include "Preset.hpp"
#include "PresetBundle.hpp"
#include "PrintConfig.hpp"
#include "Semver.hpp"

namespace Slic3r {

namespace {

// Bumped when the meaning of the recorded values changes; a snapshot of another version is ignored.
constexpr int kSnapshotVersion = 1;

std::string fingerprint(const std::string &text)
{
    // FNV-1a: stable across builds and platforms, unlike std::hash.
    uint64_t hash = 14695981039346656037ull;
    for (unsigned char c : text) {
        hash ^= c;
        hash *= 1099511628211ull;
    }
    char buf[32];
    std::snprintf(buf, sizeof(buf), "#%016llx", static_cast<unsigned long long>(hash));
    return buf;
}

const char *type_name(Preset::Type type)
{
    switch (type) {
    case Preset::TYPE_PRINT: return "print";
    case Preset::TYPE_FILAMENT: return "filament";
    case Preset::TYPE_PRINTER: return "printer";
    default: return "";
    }
}

} // namespace

bool system_profile_key_ignored(const std::string &key)
{
    static const std::set<std::string> keys{"inherits", "inherits_group", "version", "setting_id", "filament_id", "base_id", "name", "from",
                                            "instantiation", "renamed_from", "different_settings_to_system", "printer_model", "printer_variant",
                                            "default_print_profile", "default_filament_profile", "upward_compatible_machine", "is_custom_defined"};
    return keys.count(key) > 0 || boost::starts_with(key, "compatible_") || boost::ends_with(key, "_settings_id");
}

bool system_profile_key_multiline(const std::string &key)
{
    const ConfigOptionDef *def = print_config_def.get(key);
    return def != nullptr && def->multiline;
}

std::string system_profile_snapshot_value(const std::string &key, const std::string &serialized)
{
    return system_profile_key_multiline(key) ? fingerprint(serialized) : serialized;
}

std::string SystemProfileSnapshot::to_json() const
{
    nlohmann::json j;
    j["version"] = kSnapshotVersion;
    j["vendors"] = vendors;
    j["presets"] = presets;
    return j.dump();
}

bool SystemProfileSnapshot::from_json(const std::string &text)
{
    vendors.clear();
    presets.clear();
    try {
        const nlohmann::json j = nlohmann::json::parse(text);
        if (!j.is_object() || j.value("version", 0) != kSnapshotVersion)
            return false;
        vendors = j.at("vendors").get<std::map<std::string, std::string>>();
        presets = j.at("presets").get<std::map<std::string, std::map<std::string, Values>>>();
        return true;
    } catch (const std::exception &) {
        vendors.clear();
        presets.clear();
        return false;
    }
}

void SystemProfileSnapshot::keep_unused_from(const SystemProfileSnapshot &older)
{
    for (const auto &[type, by_name] : older.presets)
        for (const auto &[name, values] : by_name)
            presets[type].emplace(name, values);
}

SystemProfileDiff diff_system_profiles(const SystemProfileSnapshot &before, const SystemProfileSnapshot &after, const SystemProfileOverrides &overrides)
{
    SystemProfileDiff diff;
    for (const auto &[vendor, version] : after.vendors)
        if (auto it = before.vendors.find(vendor); it != before.vendors.end() && it->second != version)
            diff.vendors.push_back({vendor, it->second, version});

    for (const auto &[type, by_name] : after.presets) {
        const auto old_type = before.presets.find(type);
        if (old_type == before.presets.end())
            continue;
        const auto overrides_type = overrides.find(type);
        for (const auto &[name, values] : by_name) {
            const auto old_values = old_type->second.find(name);
            if (old_values == old_type->second.end())
                continue;
            const std::map<std::string, std::vector<std::string>> *preset_overrides = nullptr;
            if (overrides_type != overrides.end())
                if (auto it = overrides_type->second.find(name); it != overrides_type->second.end())
                    preset_overrides = &it->second;
            for (const auto &[key, value] : values) {
                if (system_profile_key_ignored(key))
                    continue;
                const auto old_value = old_values->second.find(key);
                if (old_value == old_values->second.end() || old_value->second == value)
                    continue;
                SystemProfileChange change{type, name, key, old_value->second, value, system_profile_key_multiline(key), {}};
                if (preset_overrides != nullptr)
                    if (auto it = preset_overrides->find(key); it != preset_overrides->end())
                        change.overridden_by = it->second;
                diff.changes.push_back(std::move(change));
            }
        }
    }
    return diff;
}

SystemProfileSnapshot capture_system_profiles(const PresetBundle &bundle, SystemProfileOverrides *overrides)
{
    SystemProfileSnapshot snap;
    for (const auto &[id, vendor] : bundle.vendors)
        snap.vendors[id] = vendor.config_version.to_string();

    auto record = [&snap](const Preset &preset) {
        auto &values = snap.presets[type_name(preset.type)][preset.name];
        if (!values.empty())
            return;
        for (const std::string &key : preset.config.keys())
            if (!system_profile_key_ignored(key))
                values[key] = system_profile_snapshot_value(key, preset.config.opt_serialize(key));
    };
    // The system preset `preset` is or inherits from, if any.
    auto system_of = [](const PresetCollection &collection, const Preset *preset) -> const Preset * {
        if (preset == nullptr || preset->is_system)
            return preset;
        const Preset *parent = collection.get_preset_parent(*preset);
        return parent != nullptr && parent->is_system ? parent : nullptr;
    };

    for (const PresetCollection *collection : {static_cast<const PresetCollection *>(&bundle.prints), &bundle.filaments,
                                               static_cast<const PresetCollection *>(&bundle.printers)}) {
        if (const Preset *selected = system_of(*collection, &collection->get_selected_preset()))
            record(*selected);
        for (const Preset &preset : *collection) {
            if (!preset.is_user())
                continue;
            const Preset *parent = system_of(*collection, &preset);
            if (parent == nullptr)
                continue;
            record(*parent);
            if (overrides == nullptr)
                continue;
            auto &by_key = (*overrides)[type_name(parent->type)][parent->name];
            for (const std::string &key : parent->config.diff(preset.config))
                if (!system_profile_key_ignored(key))
                    by_key[key].push_back(preset.name);
        }
    }
    for (const std::string &name : bundle.filament_presets)
        if (const Preset *system = system_of(bundle.filaments, bundle.filaments.find_preset(name)))
            record(*system);
    return snap;
}

} // namespace Slic3r
