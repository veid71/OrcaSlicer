#pragma once

#include <map>
#include <string>
#include <vector>

namespace Slic3r {

class PresetBundle;

// The resolved values of the system presets a user depends on, saved at the end of a run so the next
// run can tell which of them a profile update changed. Only the presets that matter are recorded: the
// selected printer, process and filament presets, or the system presets they inherit from, and every
// system preset a user preset inherits from.
struct SystemProfileSnapshot
{
    // Option key -> serialized value. Multi-line values (G-code templates, notes) are stored as a
    // fingerprint, as only whether they changed is reported.
    using Values = std::map<std::string, std::string>;

    // Vendor bundle id -> its version.
    std::map<std::string, std::string> vendors;
    // Preset type ("print", "filament", "printer") -> system preset name -> values.
    std::map<std::string, std::map<std::string, Values>> presets;

    bool        empty() const { return vendors.empty() && presets.empty(); }
    std::string to_json() const;
    // Returns false and leaves the snapshot empty when the text is not a snapshot.
    bool        from_json(const std::string &text);
    // Adds the presets `older` recorded that this snapshot does not, so a preset the user stops using
    // for a while is still compared against the values they last saw when they come back to it.
    void        keep_unused_from(const SystemProfileSnapshot &older);
};

// Preset type -> system preset name -> option key -> the user presets inheriting from that system
// preset that set the option to a value of their own.
using SystemProfileOverrides = std::map<std::string, std::map<std::string, std::map<std::string, std::vector<std::string>>>>;

struct SystemProfileChange
{
    std::string type;
    std::string preset;
    std::string key;
    std::string old_value;
    std::string new_value;
    // A multi-line value: old_value and new_value are fingerprints, not text.
    bool        multiline{false};
    // The user presets that keep their own value of this option.
    std::vector<std::string> overridden_by;
};

struct VendorVersionChange
{
    std::string vendor;
    std::string old_version;
    std::string new_version;
};

struct SystemProfileDiff
{
    std::vector<VendorVersionChange> vendors;
    // Grouped by preset type and name, keys in alphabetical order.
    std::vector<SystemProfileChange> changes;
};

// Bookkeeping options that name, link or version a preset rather than set how it prints.
bool system_profile_key_ignored(const std::string &key);
// Options whose values are recorded as fingerprints (multi-line text such as G-code templates).
bool system_profile_key_multiline(const std::string &key);
// The value of `key` as a snapshot records it.
std::string system_profile_snapshot_value(const std::string &key, const std::string &serialized);

// What changed between two snapshots: values of options and presets present in both, ignored keys left
// out. Presets or options that appear or disappear (new presets used, settings added in a new release)
// are not changes.
SystemProfileDiff diff_system_profiles(const SystemProfileSnapshot &before, const SystemProfileSnapshot &after,
                                       const SystemProfileOverrides &overrides = {});

// The snapshot of the presets the user currently depends on, and, if asked, which options user presets
// override in them.
SystemProfileSnapshot capture_system_profiles(const PresetBundle &bundle, SystemProfileOverrides *overrides = nullptr);

} // namespace Slic3r
