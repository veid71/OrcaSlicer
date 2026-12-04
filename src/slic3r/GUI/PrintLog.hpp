#pragma once

#include <string>

namespace Slic3r { namespace GUI {

class ImGuiWrapper;

// A log of how prints came out, kept in print_log.json in the data directory. Each entry records the
// result (success or a kind of failure), the layer it was noticed at, notes, the presets and every setting
// changed from their system presets, so failures can be traced back to the settings that printed them.

// The "Log print result" button of the G-code preview legend, for the plate shown, at the given layer.
void render_print_log_legend(ImGuiWrapper &imgui, float window_padding, int layer_number, double layer_z);

// File > Print Log: shows the logged results, newest first.
void show_print_log();

}} // namespace Slic3r::GUI
