#pragma once

// The gettext .po files in translations/: reading them, and writing entries back for corrections.

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace stc::i18n {

struct PoEntry {
    std::string context;              // msgctxt, empty for none
    std::string id;                   // msgid, the English text
    std::string id_plural;            // msgid_plural, empty for a text without a count
    std::vector<std::string> str;     // msgstr, or msgstr[0..]
    bool fuzzy = false;               // "#, fuzzy": not trusted, shown in English
    bool message = false;             // "#. message": made by core/ or app/ with en()
};

// Reads every entry but the header. Never throws; a broken line ends its entry and reading goes on
// at the next one. Texts are limited to 8 KiB each.
std::vector<PoEntry> parse_po(std::string_view text);

// The entries as .po text, without a header.
std::string write_po(std::span<const PoEntry> entries);

}  // namespace stc::i18n
