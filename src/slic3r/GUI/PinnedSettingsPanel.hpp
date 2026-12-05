#pragma once

#include <string>
#include <vector>

#include <wx/panel.h>

#include "libslic3r/Preset.hpp"

class wxFlexGridSizer;
class wxStaticText;
class wxWindow;

namespace Slic3r { namespace GUI {

// A sidebar section that edits the settings pinned in the Speed Dial's favourites in place. Hidden while
// nothing is pinned, so it changes nothing for anyone who does not pin settings.
class PinnedSettingsPanel : public wxPanel
{
public:
    explicit PinnedSettingsPanel(wxWindow *parent);

    // Re-reads the pins and the values, after the next event loop pass; cheap to call often.
    void request_refresh();
    void sys_color_changed();
    void msw_rescale();

private:
    struct Row
    {
        // As pinned: "<opt_key>" or "<opt_key>#<index>" for one element of a per-extruder setting.
        std::string   pin;
        std::string   opt_key;
        int           index{-1};
        Preset::Type  type{Preset::TYPE_INVALID};
        wxStaticText *label{nullptr};
        wxWindow     *editor{nullptr};
    };

    void refresh();
    void rebuild(const std::vector<std::pair<std::string, Preset::Type>> &pins);
    void update_values();
    void apply(const Row &row, const std::string &value);

    wxStaticText                                       *m_title{nullptr};
    wxFlexGridSizer                                    *m_grid{nullptr};
    std::vector<Row>                                    m_rows;
    std::vector<std::pair<std::string, Preset::Type>>   m_pins;
    bool                                                m_refresh_pending{false};
    // The last value refused for a pin, so the focus loss the error dialog causes does not commit it again.
    std::string                                         m_rejected;
};

}} // namespace Slic3r::GUI
