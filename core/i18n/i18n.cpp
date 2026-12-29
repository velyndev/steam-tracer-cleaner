#include "core/i18n/i18n.hpp"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <utility>

namespace stc::i18n {

namespace {

constexpr char kContextEnd = '\x04';

// U+202F and U+00A0: the thin and the plain no-break space, so a number never wraps.
constexpr const char* kThinSpace = "\xE2\x80\xAF";
constexpr const char* kHardSpace = "\xC2\xA0";

constexpr Language kLanguages[] = {
    {"en", "English", "English", "english", 2, ","},
    {"de", "Deutsch", "German", "german", 2, "."},
    {"es", "Español", "Spanish", "spanish", 2, "."},
    {"fr", "Français", "French", "french", 2, kThinSpace},
    {"it", "Italiano", "Italian", "italian", 2, "."},
    {"pl", "Polski", "Polish", "polish", 3, kHardSpace},
    {"pt-BR", "Português (Brasil)", "Portuguese (Brazil)", "brazilian", 2, "."},
    {"tr", "Türkçe", "Turkish", "turkish", 2, "."},
    {"ru", "Русский", "Russian", "russian", 3, kHardSpace},
    {"uk", "Українська", "Ukrainian", "ukrainian", 3, kHardSpace},
    {"zh-CN", "简体中文", "Chinese (Simplified)", "schinese", 1, ","},
    {"ja", "日本語", "Japanese", "japanese", 1, ","},
    {"ko", "한국어", "Korean", "koreana", 1, ","},
};

struct Hash {
    using is_transparent = void;
    std::size_t operator()(std::string_view s) const noexcept { return std::hash<std::string_view>{}(s); }
};
template <class V>
using Map = std::unordered_map<std::string, V, Hash, std::equal_to<>>;

struct Text {
    std::vector<std::string> forms;
    std::string plural_id;
};

// A finished English text cut at its placeholders, to recognize messages made with en().
struct Pattern {
    std::string id;               // key into the catalog
    std::vector<std::string> literals;  // names.size() + 1
    std::vector<std::string> names;
    std::size_t weight = 0;       // letters in the literals
};

struct Catalog {
    std::string code;
    const char* thousands = ",";
    bool pseudo = false;
    Map<Text> texts;
    std::vector<Pattern> patterns;  // the most specific first

    // Filled while the app runs; the values never move and never change.
    mutable std::mutex mutex;
    mutable Map<std::string> labels;
    mutable Map<std::string> pseudo_texts;
    mutable Map<std::string> messages;
    mutable std::set<std::string> missing;
};

// Null while the app shows English. Catalogs are never freed, because tr() hands out pointers into
// them; a run sees a handful of language changes.
std::atomic<const Catalog*> g_catalog{nullptr};
std::atomic<std::uint32_t> g_generation{0};
std::mutex g_keep_mutex;
std::vector<std::unique_ptr<const Catalog>>& kept() {
    static auto* catalogs = new std::vector<std::unique_ptr<const Catalog>>();
    return *catalogs;
}

bool name_char(char c) {
    return (c >= 'a' && c <= 'z') || c == '_';
}

// Calls `literal(text)` and `name(text)` for the parts of `text` in order.
template <class L, class N>
void split(std::string_view text, L&& literal, N&& name) {
    std::size_t from = 0;
    std::size_t at = 0;
    while (at < text.size()) {
        if (text[at] != '{') {
            ++at;
            continue;
        }
        std::size_t end = at + 1;
        while (end < text.size() && name_char(text[end])) ++end;
        if (end == at + 1 || end >= text.size() || text[end] != '}') {
            ++at;
            continue;
        }
        literal(text.substr(from, at - from));
        name(text.substr(at + 1, end - at - 1));
        at = from = end + 1;
    }
    literal(text.substr(from));
}

// The placeholder names of `text`, each once, in order.
std::vector<std::string_view> names_of(std::string_view text) {
    std::vector<std::string_view> out;
    split(text, [](std::string_view) {}, [&](std::string_view name) {
        if (std::find(out.begin(), out.end(), name) == out.end()) out.push_back(name);
    });
    return out;
}

// Accents the letters outside placeholders and brackets the text; about a third longer than the
// English one, as German and Russian often are.
std::string pseudo_text(std::string_view text) {
    static constexpr const char* kLower[] = {"á", "ƀ", "ç", "ð", "é", "ƒ", "ğ", "ĥ", "í", "ĵ", "ķ", "ł", "ɱ",
                                             "ñ", "ö", "þ", "ǫ", "ř", "š", "ţ", "ü", "ṽ", "ŵ", "ẋ", "ý", "ž"};
    static constexpr const char* kUpper[] = {"Á", "Ɓ", "Ç", "Ð", "É", "Ƒ", "Ğ", "Ĥ", "Í", "Ĵ", "Ķ", "Ĺ", "Ḿ",
                                             "Ñ", "Ö", "Þ", "Ǫ", "Ř", "Š", "Ţ", "Ü", "Ṽ", "Ŵ", "Ẋ", "Ý", "Ž"};
    std::string out = "‹";
    std::size_t letters = 0;
    split(
        text,
        [&](std::string_view part) {
            for (const char c : part) {
                if (c >= 'a' && c <= 'z') out += kLower[c - 'a'];
                else if (c >= 'A' && c <= 'Z') out += kUpper[c - 'A'];
                else out.push_back(c);
                ++letters;
            }
        },
        [&](std::string_view name) { out.append("{").append(name).append("}"); });
    for (std::size_t i = 0; i < letters / 3; ++i) out += i % 6 == 0 ? " " : "~";
    return out + "›";
}

const std::string& cached_pseudo(const Catalog& c, std::string_view text) {
    std::lock_guard lock(c.mutex);
    auto it = c.pseudo_texts.find(text);
    if (it == c.pseudo_texts.end()) it = c.pseudo_texts.emplace(std::string(text), pseudo_text(text)).first;
    return it->second;
}

const Text* find(const Catalog& c, std::string_view key) {
    const auto it = c.texts.find(key);
    if (it != c.texts.end()) return &it->second;
#ifdef _DEBUG
    std::lock_guard lock(c.mutex);
    if (c.missing.size() < 5000) c.missing.emplace(key);
#endif
    return nullptr;
}

const char* lookup(const Catalog& c, std::string_view key, const char* text) {
    if (*text == '\0') return text;
    if (c.pseudo) return cached_pseudo(c, text).c_str();
    const Text* t = find(c, key);
    return t != nullptr ? t->forms.front().c_str() : text;
}

std::string grouped(std::int64_t value, std::string_view separator) {
    // Unsigned so the most negative value has a magnitude too.
    const std::uint64_t magnitude =
        value < 0 ? 0 - static_cast<std::uint64_t>(value) : static_cast<std::uint64_t>(value);
    const std::string digits = std::to_string(magnitude);
    std::string out;
    if (value < 0) out.push_back('-');
    for (std::size_t i = 0; i < digits.size(); ++i) {
        out.push_back(digits[i]);
        const std::size_t rest = digits.size() - i - 1;
        if (rest > 0 && rest % 3 == 0) out += separator;
    }
    return out;
}

// `value` when the text is a whole number as grouped() writes it in English.
std::optional<std::int64_t> parse_count(std::string_view text) {
    std::string digits;
    for (const char c : text) {
        if (c >= '0' && c <= '9') digits.push_back(c);
        else if (c != ',' && !(c == '-' && digits.empty())) return std::nullopt;
    }
    if (digits.empty() || digits.size() > 18) return std::nullopt;
    const std::int64_t n = std::strtoll(digits.c_str(), nullptr, 10);
    return text.front() == '-' ? -n : n;
}

void add_pattern(std::vector<Pattern>& out, const std::string& key, std::string_view english) {
    Pattern p;
    p.id = key;
    split(
        english,
        [&](std::string_view part) {
            p.literals.emplace_back(part);
            p.weight += static_cast<std::size_t>(std::count_if(part.begin(), part.end(), [](char c) {
                return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
            }));
        },
        [&](std::string_view name) { p.names.emplace_back(name); });
    // A text that is nearly all placeholders would recognize everything.
    if (!p.names.empty() && p.weight >= 3) out.push_back(std::move(p));
}

bool match(const Pattern& p, std::string_view text, std::vector<std::string_view>& values) {
    values.clear();
    if (!text.starts_with(p.literals.front())) return false;
    text.remove_prefix(p.literals.front().size());
    for (std::size_t i = 0; i < p.names.size(); ++i) {
        const std::string& next = p.literals[i + 1];
        std::size_t end = std::string_view::npos;
        if (i + 1 == p.names.size()) {
            if (text.size() < next.size() || !text.ends_with(next)) return false;
            end = text.size() - next.size();
        } else {
            end = next.empty() ? text.size() : text.find(next);
        }
        if (end == std::string_view::npos) return false;
        values.push_back(text.substr(0, end));
        text.remove_prefix(end + next.size());
    }
    return text.empty();
}

std::string fill(std::string_view shown, std::span<const std::string_view> names,
                 std::span<const std::string> values) {
    std::string out;
    split(
        shown, [&](std::string_view part) { out += part; },
        [&](std::string_view name) {
            const auto it = std::find(names.begin(), names.end(), name);
            const auto i = static_cast<std::size_t>(it - names.begin());
            if (it != names.end() && i < values.size()) out += values[i];
            else out.append("{").append(name).append("}");
        });
    return out;
}

// Values that are names of the user's things: an account called "Ready" keeps its name.
bool is_proper_name(std::string_view placeholder) {
    static constexpr std::string_view kNames[] = {"account", "file", "folder", "group", "item",
                                                  "login",   "name", "path",   "tag",   "vault"};
    return std::find(std::begin(kNames), std::end(kNames), placeholder) != std::end(kNames);
}

std::string translate_message(const Catalog& c, std::string_view english, int depth) {
    if (english.empty()) return {};
    if (const auto it = c.texts.find(english); it != c.texts.end()) {
        // The English singular may leave the count out ("Yesterday") where a translation has it.
        static constexpr std::string_view kCount[] = {"n"};
        const std::string one[] = {"1"};
        return it->second.plural_id.empty() ? it->second.forms.front() : fill(it->second.forms.front(), kCount, one);
    }
    if (depth > 3) return std::string(english);
    std::vector<std::string_view> found;
    for (const Pattern& p : c.patterns) {
        if (!match(p, english, found)) continue;
        const Text& text = c.texts.find(p.id)->second;
        std::size_t form = 0;
        std::vector<std::string> values;
        std::vector<std::string_view> names(p.names.begin(), p.names.end());
        bool ok = true;
        for (std::size_t i = 0; i < found.size(); ++i) {
            if (!text.plural_id.empty() && p.names[i] == "n") {
                const std::optional<std::int64_t> n = parse_count(found[i]);
                if (!n) {
                    ok = false;
                    break;
                }
                form = static_cast<std::size_t>(plural_index(c.code, *n));
                values.push_back(grouped(*n, c.thousands));
            } else if (is_proper_name(p.names[i])) {
                values.emplace_back(found[i]);
            } else {
                values.push_back(translate_message(c, found[i], depth + 1));
            }
        }
        if (!ok) continue;
        if (!text.plural_id.empty() && std::find(names.begin(), names.end(), "n") == names.end()) {
            names.emplace_back("n");
            values.emplace_back("1");
        }
        return fill(text.forms[std::min(form, text.forms.size() - 1)], names, values);
    }
    // Several messages in one text: line by line, then sentence by sentence.
    for (const std::string_view gap : {std::string_view("\n"), std::string_view(". ")}) {
        const std::size_t at = english.find(gap);
        if (at == std::string_view::npos) continue;
        const std::size_t first = gap == "\n" ? at : at + 1;
        return translate_message(c, english.substr(0, first), depth + 1) + gap.back() +
               translate_message(c, english.substr(at + gap.size()), depth);
    }
    return std::string(english);
}

}  // namespace

namespace detail {

std::string format(const char* shown, const char* english, std::span<const std::string> args) {
    const std::vector<std::string_view> names = names_of(english);
    return fill(shown, names, args);
}

std::string plural(bool translated, const char* one, const char* other, std::int64_t n,
                   std::span<const std::string> args) {
    const Catalog* c = translated ? g_catalog.load(std::memory_order_acquire) : nullptr;
    std::string_view shown = n == 1 ? one : other;
    std::string_view separator = ",";
    if (c != nullptr) {
        separator = c->thousands;
        if (c->pseudo) {
            shown = cached_pseudo(*c, shown);
        } else if (const Text* t = find(*c, one)) {
            const auto form = static_cast<std::size_t>(plural_index(c->code, n));
            shown = t->forms[std::min(form, t->forms.size() - 1)];
        }
    }
    // The values belong to the names of `other` without the count, which comes first here.
    std::vector<std::string_view> names{"n"};
    for (const std::string_view name : names_of(other)) {
        if (name != "n") names.push_back(name);
    }
    std::vector<std::string> values{grouped(n, separator)};
    values.insert(values.end(), args.begin(), args.end());
    return fill(shown, names, values);
}

}  // namespace detail

const char* tr(const char* text) {
    const Catalog* c = g_catalog.load(std::memory_order_acquire);
    return c == nullptr || text == nullptr ? text : lookup(*c, text, text);
}

const char* trc(const char* context, const char* text) {
    const Catalog* c = g_catalog.load(std::memory_order_acquire);
    if (c == nullptr || text == nullptr) return text;
    return lookup(*c, std::string(context) + kContextEnd + text, text);
}

const char* trl(const char* label) {
    const Catalog* c = g_catalog.load(std::memory_order_acquire);
    if (c == nullptr || label == nullptr) return label;
    const std::string_view whole = label;
    const std::size_t cut = whole.find("##");
    if (cut == 0 || whole.empty()) return label;
    {
        std::lock_guard lock(c->mutex);
        if (const auto it = c->labels.find(whole); it != c->labels.end()) return it->second.c_str();
    }
    const std::string visible(whole.substr(0, cut));
    std::string shown = lookup(*c, visible, visible.c_str());
    // Dear ImGui takes the id from "###" on, so the id of a translated label is its English text.
    if (cut != std::string_view::npos && whole.substr(cut).starts_with("###")) shown += whole.substr(cut);
    else shown.append("###").append(whole);
    std::lock_guard lock(c->mutex);
    return c->labels.emplace(std::string(whole), std::move(shown)).first->second.c_str();
}

std::string tr_msg(std::string_view english) {
    const Catalog* c = g_catalog.load(std::memory_order_acquire);
    if (c == nullptr || english.empty()) return std::string(english);
    if (c->pseudo) return english.starts_with("‹") ? std::string(english) : cached_pseudo(*c, english);
    {
        std::lock_guard lock(c->mutex);
        if (const auto it = c->messages.find(english); it != c->messages.end()) return it->second;
    }
    std::string shown = translate_message(*c, english, 0);
    std::lock_guard lock(c->mutex);
    if (c->messages.size() > 2000) c->messages.clear();
    c->messages.emplace(std::string(english), shown);
    return shown;
}

std::string format_number(std::int64_t value) {
    const Catalog* c = g_catalog.load(std::memory_order_acquire);
    return grouped(value, c != nullptr ? c->thousands : ",");
}

std::string format_decimal(double value, int digits) {
    char text[64];
    std::snprintf(text, sizeof(text), "%.*f", digits, value);
    std::string out = text;
    // Languages that group thousands with a comma write decimals with a point, all others the
    // other way round.
    const Catalog* c = g_catalog.load(std::memory_order_acquire);
    if (c != nullptr && std::string_view(c->thousands) != ",") std::replace(out.begin(), out.end(), '.', ',');
    return out;
}

std::span<const Language> languages() { return kLanguages; }

const Language* find_language(std::string_view code) {
    const auto it = std::find_if(std::begin(kLanguages), std::end(kLanguages),
                                 [&](const Language& l) { return code == l.code; });
    return it != std::end(kLanguages) ? it : nullptr;
}

std::string match_language(std::string_view windows_name) {
    if (find_language(windows_name) != nullptr) return std::string(windows_name);
    const std::string_view base = windows_name.substr(0, windows_name.find('-'));
    for (const Language& l : kLanguages) {
        const std::string_view code = l.code;
        if (code.substr(0, code.find('-')) == base) return l.code;
    }
    return "en";
}

int plural_index(std::string_view code, std::int64_t n) {
    if (n < 0) n = -n;
    const std::int64_t last = n % 10;
    const std::int64_t last_two = n % 100;
    const bool few = last >= 2 && last <= 4 && (last_two < 12 || last_two > 14);
    if (code == "zh-CN" || code == "ja" || code == "ko") return 0;
    if (code == "fr" || code == "pt-BR") return n > 1 ? 1 : 0;
    if (code == "ru" || code == "uk") return last == 1 && last_two != 11 ? 0 : few ? 1 : 2;
    if (code == "pl") return n == 1 ? 0 : few ? 1 : 2;
    return n == 1 ? 0 : 1;
}

bool usable(const PoEntry& entry, std::string_view code, std::string* why) {
    const auto no = [&](const char* reason) {
        if (why != nullptr) *why = reason;
        return false;
    };
    const Language* language = find_language(code);
    if (language == nullptr) return no("unknown language");
    const bool counted = !entry.id_plural.empty();
    const std::size_t forms = counted ? static_cast<std::size_t>(language->plural_forms) : 1;
    if (entry.str.size() != forms) return no("wrong number of plural forms");
    std::vector<std::string_view> wanted = names_of(counted ? entry.id_plural : entry.id);
    std::sort(wanted.begin(), wanted.end());
    for (const std::string& s : entry.str) {
        if (s.empty()) return no("empty");
        if (s.find("##") != std::string::npos) return no("contains ##");
        std::vector<std::string_view> names = names_of(s);
        // A form for one thing may leave the count out ("ein Konto").
        if (counted && std::find(names.begin(), names.end(), "n") == names.end() &&
            std::find(wanted.begin(), wanted.end(), "n") != wanted.end()) {
            names.push_back("n");
        }
        std::sort(names.begin(), names.end());
        if (names != wanted) return no("its placeholders differ from the English text");
    }
    return true;
}

void install(std::string_view code, std::span<const std::vector<PoEntry>> layers) {
    const Language* language = find_language(code);
    const bool pseudo = code == kPseudoLanguage;
    if ((language == nullptr && !pseudo) || code == "en") {
        g_catalog.store(nullptr, std::memory_order_release);
        g_generation.fetch_add(1);
        return;
    }
    auto catalog = std::make_unique<Catalog>();
    catalog->code = code;
    catalog->pseudo = pseudo;
    if (language != nullptr) catalog->thousands = language->thousands;
    std::set<std::string> messages;
    for (const std::vector<PoEntry>& layer : layers) {
        for (const PoEntry& e : layer) {
            if (pseudo || e.fuzzy || !usable(e, code)) continue;
            const std::string key = e.context.empty() ? e.id : e.context + kContextEnd + e.id;
            catalog->texts.insert_or_assign(key, Text{e.str, e.id_plural});
            if (e.message && messages.insert(key).second) {
                add_pattern(catalog->patterns, key, e.id);
                if (!e.id_plural.empty()) add_pattern(catalog->patterns, key, e.id_plural);
            }
        }
    }
    std::stable_sort(catalog->patterns.begin(), catalog->patterns.end(),
                     [](const Pattern& a, const Pattern& b) { return a.weight > b.weight; });
    std::lock_guard lock(g_keep_mutex);
    g_catalog.store(catalog.get(), std::memory_order_release);
    kept().push_back(std::move(catalog));
    g_generation.fetch_add(1);
}

std::string current_language() {
    const Catalog* c = g_catalog.load(std::memory_order_acquire);
    return c != nullptr ? c->code : "en";
}

std::uint32_t generation() { return g_generation.load(); }

std::set<std::string> take_missing() {
    const Catalog* c = g_catalog.load(std::memory_order_acquire);
    if (c == nullptr) return {};
    std::lock_guard lock(c->mutex);
    return std::exchange(c->missing, {});
}

}  // namespace stc::i18n
