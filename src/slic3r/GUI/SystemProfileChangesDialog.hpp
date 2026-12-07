#pragma once

namespace Slic3r { namespace GUI {

// Compares the system presets the user depends on with the snapshot saved by the previous check (in
// data_dir()), and when values changed, shows a notification that opens the list of changes. Then
// saves the new snapshot. The first check only saves the snapshot. Call it once the presets are
// loaded: at startup and after the profile updater installed an update.
void check_system_profile_changes();

}} // namespace Slic3r::GUI
