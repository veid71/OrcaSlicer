#pragma once

#include <string>

#include "libslic3r/PrintLogStats.hpp"

namespace Slic3r { namespace GUI {

class ImGuiWrapper;

// A log of how prints came out, kept in print_log.json in the data directory. Each entry records the
// result (success or a kind of failure), the layer it was noticed at, notes, the presets and every setting
// changed from their system presets, so failures can be traced back to the settings that printed them.
// An entry logged when a monitored printer ends a print records the file, the printer and the print's times
// instead of a layer, and the settings only when a plate was sent as that file in this session.

// The "Log print result" button of the G-code preview legend, for the plate shown, at the given layer.
void render_print_log_legend(ImGuiWrapper &imgui, float window_padding, int layer_number, double layer_z);

// The "Estimated from your prints" line under the G-code preview's time estimate: `estimate_s`, Orca's normal mode
// estimate, corrected by how long the prints logged for the selected printer preset really took. Nothing when the
// preference is off or the log holds no correction for that printer.
void render_print_time_correction(ImGuiWrapper &imgui, float window_padding, double estimate_s);

// The time correction the log holds for `printer_preset`, worked out again only when the log changed. UI thread.
const PrintTimeCorrection &logged_print_time_correction(const std::string &printer_preset);

// File > Print Log: shows the logged results, newest first.
void show_print_log();

// The settings plate `plate_idx` (0-based) was sliced with, serialized for remember_sent_print(), or empty where there is
// no such plate. Taken when a print is sent, as presets and plates may change while it uploads. UI thread.
std::string sent_print_settings(int plate_idx);

// Remembers, for this session, `settings` from sent_print_settings() as those of the print sent to the printer `dev_id`
// (empty where unknown: matched on any printer) under `file_name`, so that a result logged when the printer reports that
// file ended is linked to them. UI thread.
void remember_sent_print(const std::string &file_name, const std::string &dev_id, const std::string &settings);

// The name a file sent to a printer and the file a printer reports are matched by: `file_name` (with no folder) without
// its .gcode and .3mf extensions and leading dots and spaces, the characters a Moonraker upload replaces replaced as it
// does, in lower case.
std::string sent_print_key(const std::string &file_name);

// Asks, unless turned off in the preferences, how a print went when a monitored Moonraker printer ends it, and logs the
// answer. Called once the main frame exists.
void register_print_end_prompt();

}} // namespace Slic3r::GUI
