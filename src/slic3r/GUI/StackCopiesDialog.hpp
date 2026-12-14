#pragma once

#include "GUI_Utils.hpp"
#include "libslic3r/StackCopies.hpp"

#include <wx/string.h>

#include <vector>

class ComboBox;
class SpinInput;
class wxStaticText;

namespace Slic3r { namespace GUI {

// Asks how to stack copies of an object: how many, on separators of which filament and how many layers thick, and
// shows the stack's height against the printer's.
class StackCopiesDialog : public DPIDialog
{
public:
    // `filaments` names each filament in the project, first to last; `separator_filament` (1-based) is selected first.
    StackCopiesDialog(wxWindow *parent, double object_height, double layer_height, double first_layer_height, double printable_height,
                      const std::vector<wxString> &filaments, unsigned separator_filament);

    StackCopiesParams params() const;

protected:
    void on_dpi_changed(const wxRect &) override;

private:
    void update_height();

    double        m_object_height;
    double        m_layer_height;
    double        m_first_layer_height;
    double        m_printable_height;
    SpinInput    *m_copies{nullptr};
    ComboBox     *m_filament{nullptr};
    SpinInput    *m_layers{nullptr};
    wxStaticText *m_height{nullptr};
    wxWindow     *m_ok{nullptr};
};

}} // namespace Slic3r::GUI
