#include "core/i18n/po.hpp"

#include <cstddef>
#include <utility>

namespace stc::i18n {

namespace {

constexpr std::size_t kMaxText = 8 * 1024;
constexpr std::size_t kMaxForms = 6;

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

// Appends the text of a quoted literal. False when `s` is not one.
bool append_quoted(std::string_view s, std::string& out) {
    s = trim(s);
    if (s.size() < 2 || s.front() != '"' || s.back() != '"') return false;
    s = s.substr(1, s.size() - 2);
    for (std::size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (c == '\\' && i + 1 < s.size()) {
            c = s[++i];
            if (c == 'n') c = '\n';
            else if (c == 't') c = '\t';
            else if (c == 'r') c = '\r';
        }
        if (out.size() < kMaxText) out.push_back(c);
    }
    return true;
}

bool take_prefix(std::string_view& s, std::string_view prefix) {
    if (!s.starts_with(prefix)) return false;
    s.remove_prefix(prefix.size());
    return true;
}

void write_quoted(std::string& out, std::string_view keyword, std::string_view text) {
    out.append(keyword).append(" \"");
    for (const char c : text) {
        switch (c) {
            case '\n': out += "\\n"; break;
            case '\t': out += "\\t"; break;
            case '\r': out += "\\r"; break;
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            default: out.push_back(c); break;
        }
    }
    out += "\"\n";
}

}  // namespace

std::vector<PoEntry> parse_po(std::string_view text) {
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    std::vector<PoEntry> out;
    PoEntry entry;
    std::string* target = nullptr;  // what a continuation line adds to
    bool has_str = false;

    const auto finish = [&] {
        if (has_str && !entry.id.empty()) out.push_back(std::move(entry));
        entry = PoEntry{};
        target = nullptr;
        has_str = false;
    };

    while (!text.empty()) {
        const std::size_t eol = text.find('\n');
        std::string_view line = trim(text.substr(0, eol));
        text.remove_prefix(eol == std::string_view::npos ? text.size() : eol + 1);

        if (line.empty()) {
            finish();
            continue;
        }
        if (line.front() == '#') {
            // A comment after a msgstr starts the next entry, also without an empty line between.
            if (has_str) finish();
            if (take_prefix(line, "#,") && line.find("fuzzy") != std::string_view::npos) entry.fuzzy = true;
            else if (take_prefix(line, "#.") && trim(line) == "message") entry.message = true;
            continue;
        }
        if (line.front() == '"') {
            if (target != nullptr) (void)append_quoted(line, *target);
            continue;
        }
        bool ok = false;
        if (take_prefix(line, "msgctxt")) {
            if (has_str) finish();
            target = &entry.context;
            ok = append_quoted(line, *target);
        } else if (take_prefix(line, "msgid_plural")) {
            target = &entry.id_plural;
            ok = append_quoted(line, *target);
        } else if (take_prefix(line, "msgid")) {
            if (has_str) {
                finish();
            }
            target = &entry.id;
            ok = append_quoted(line, *target);
        } else if (take_prefix(line, "msgstr")) {
            std::size_t form = 0;
            if (line.size() >= 3 && line[0] == '[' && line[1] >= '0' && line[1] <= '9' && line[2] == ']') {
                form = static_cast<std::size_t>(line[1] - '0');
                line.remove_prefix(3);
            }
            if (form < kMaxForms) {
                if (entry.str.size() <= form) entry.str.resize(form + 1);
                target = &entry.str[form];
                ok = append_quoted(line, *target);
                has_str = has_str || ok;
            }
        }
        if (!ok) target = nullptr;
    }
    finish();
    return out;
}

std::string write_po(std::span<const PoEntry> entries) {
    std::string out;
    for (const PoEntry& e : entries) {
        if (!out.empty()) out += "\n";
        if (e.message) out += "#. message\n";
        if (e.fuzzy) out += "#, fuzzy\n";
        if (!e.context.empty()) write_quoted(out, "msgctxt", e.context);
        write_quoted(out, "msgid", e.id);
        if (e.id_plural.empty()) {
            write_quoted(out, "msgstr", e.str.empty() ? std::string_view{} : std::string_view(e.str.front()));
        } else {
            write_quoted(out, "msgid_plural", e.id_plural);
            for (std::size_t i = 0; i < e.str.size(); ++i) {
                write_quoted(out, "msgstr[" + std::to_string(i) + "]", e.str[i]);
            }
        }
    }
    return out;
}

}  // namespace stc::i18n
