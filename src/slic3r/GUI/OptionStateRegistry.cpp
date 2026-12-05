#include "OptionStateRegistry.hpp"

#include "I18N.hpp"
#include "format.hpp"
#include "libslic3r/PrintConfig.hpp"

#include <algorithm>
#include <cctype>
#include <string>
#include <unordered_map>
#include <vector>
#include <wx/string.h>

namespace Slic3r::GUI {

namespace {

// Chinese, Japanese and Thai are written without spaces between words: there a match may start or end next to
// any other letter.
bool is_unspaced_script(wxUniChar c)
{
    const auto v = c.GetValue();
    return (v >= 0x0E00 && v <= 0x0E7F) ||  // Thai
           (v >= 0x2E80 && v <= 0x9FFF) ||  // CJK radicals and punctuation, kana, CJK ideographs
           (v >= 0xF900 && v <= 0xFAFF) ||  // CJK compatibility ideographs
           (v >= 0xFF00 && v <= 0xFFEF);    // full-width forms
}

bool is_word_char(wxUniChar c)
{
    if (c.IsAscii())
        return std::isalnum(int(c.GetValue())) != 0;
    return !is_unspaced_script(c);
}

} // namespace

size_t find_setting_label(const wxString& text, const wxString& label)
{
    // Labels of one generic word ("Speed", "Type") would match almost any reason, so a label needs two words or
    // ten letters, or, in a script without spaces, three letters.
    const bool unspaced = std::any_of(label.begin(), label.end(), [](wxUniChar c) { return is_unspaced_script(c); });
    if (unspaced ? label.length() < 3 : label.Find(' ') == wxNOT_FOUND && label.length() < 10)
        return wxString::npos;
    const wxString lower  = text.Lower();
    const wxString needle = label.Lower();
    for (size_t pos = lower.find(needle); pos != wxString::npos; pos = lower.find(needle, pos + 1)) {
        const size_t end = pos + needle.length();
        if ((pos == 0 || !is_word_char(lower[pos - 1])) && (end >= lower.length() || !is_word_char(lower[end])))
            return pos;
    }
    return wxString::npos;
}

namespace {

// The settings a reason names, found by their labels, longest first and without overlaps, so that
// "Set wall loops above zero" leads to "Wall loops". Cached per reason text, which also keys the cache
// by language, as reasons are translated.
wxString controlling_settings(const wxString& reason, const std::string& own_key)
{
    static std::unordered_map<std::wstring, std::vector<std::pair<std::string, wxString>>> cache;
    const std::wstring cache_key = reason.ToStdWstring();
    auto it = cache.find(cache_key);
    if (it == cache.end()) {
        struct Match { size_t pos, len; std::string key; wxString label; };
        std::vector<Match> matches;
        for (const auto& [key, def] : print_config_def.options) {
            if (def.label.empty())
                continue;
            const wxString label = _L(def.label.c_str());
            if (const size_t pos = find_setting_label(reason, label); pos != wxString::npos)
                matches.push_back({pos, label.length(), key, label});
        }
        std::sort(matches.begin(), matches.end(), [](const Match& a, const Match& b) { return a.len > b.len; });
        std::vector<Match> kept;
        for (const Match& m : matches) {
            const bool overlaps = std::any_of(kept.begin(), kept.end(), [&m](const Match& k) { return m.pos < k.pos + k.len && k.pos < m.pos + m.len; });
            // One entry per label: several options share labels such as "Sparse infill density".
            const bool same_label = std::any_of(kept.begin(), kept.end(), [&m](const Match& k) { return k.label == m.label; });
            if (!overlaps && !same_label)
                kept.push_back(m);
        }
        std::sort(kept.begin(), kept.end(), [](const Match& a, const Match& b) { return a.pos < b.pos; });
        std::vector<std::pair<std::string, wxString>> found;
        for (const Match& m : kept)
            found.emplace_back(m.key, m.label);
        it = cache.emplace(cache_key, std::move(found)).first;
    }
    wxString names;
    for (const auto& [key, label] : it->second) {
        if (key == own_key)
            continue;
        if (!names.empty())
            names += ", ";
        names += label;
    }
    // TRN %1% is a list of setting names that decide whether this setting can be used.
    return names.empty() ? wxString() : format_wxstr(_L("Controlled by: %1%"), names);
}

} // namespace

wxString OptionStateRegistry::description(const std::string& key) const
{
    wxString text;
    auto append_cause = [&text, &key](const wxString& reason) {
        const wxString cause = controlling_settings(reason, key);
        if (!cause.empty())
            text += "\n" + cause;
    };
    if (const wxString* reason = hidden_reason(key)) {
        text = reason->empty() ? _L("Hidden by the current configuration.") : format_wxstr(_L("Hidden: %1%"), *reason);
        append_cause(*reason);
    }
    if (const wxString* reason = disabled_reason(key)) {
        if (!text.empty())
            text += "\n\n";
        text += reason->empty() ? _L("Disabled by the current configuration.") : format_wxstr(_L("Disabled: %1%"), *reason);
        append_cause(*reason);
    }
    return text;
}

} // namespace Slic3r::GUI
