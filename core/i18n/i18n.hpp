#pragma once

// Translation of every text the app shows.
//
// The English text in the source is the key. translations/<code>.po holds one file per language
// (gettext format), so an identical text is translated once and shared by every place using it.
// scripts/translations.py collects the texts from the calls below; it needs the text as a plain
// literal in the call.
//
//   tr("Remove account")                         a text to draw
//   trl("Remove##menu")                          a widget label: the visible part is translated and
//                                                the id stays the English one in every language
//   trf("Items go to {name}", name)              a sentence with values
//   trn("{n} account", "{n} accounts", count)    a sentence with a count
//   trc("verb", "Open")                          one English word with two meanings
//   N_("Weekly drop")                            marks a constant; translate it where it is drawn
//
// core/ and app/ make English texts, because those also go to the log, to files and into
// comparisons, and the UI translates them when it draws them:
//
//   en("The mailbox refused: {reason}", reason)  English, marked for translation
//   en_n("{n} offer", "{n} offers", count)       the same with a count
//   tr_msg(text)                                 the finished English text in the user's language
//
// Placeholders are names in braces. The values are given in the order the names first appear in
// the English text; a translation may put them in any order. Nothing here is a printf format, so
// a wrong translation file can show a wrong word but never read memory it should not.

#include <cstdint>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "core/i18n/po.hpp"

#define N_(text) text

namespace stc::i18n {

namespace detail {

template <class T>
inline constexpr bool kUnsupported = false;

template <class T>
std::string arg(const T& value) {
    if constexpr (std::is_same_v<T, bool> || std::is_same_v<T, char> || std::is_floating_point_v<T>) {
        static_assert(kUnsupported<T>, "format this value into a string first");
    } else if constexpr (std::is_integral_v<T>) {
        return std::to_string(value);
    } else {
        return std::string(std::string_view(value));
    }
}

std::string format(const char* shown, const char* english, std::span<const std::string> args);
std::string plural(bool translated, const char* one, const char* other, std::int64_t n,
                   std::span<const std::string> args);

}  // namespace detail

// Returned pointers stay valid until the app ends, also across a language change. Every function
// here may be called from any thread.
const char* tr(const char* text);
const char* trc(const char* context, const char* text);
const char* trl(const char* label);
std::string tr_msg(std::string_view english);

template <class... A>
std::string trf(const char* text, const A&... args) {
    const std::string values[] = {detail::arg(args)..., std::string()};
    return detail::format(tr(text), text, std::span<const std::string>(values, sizeof...(A)));
}

// `{n}` is the count, written with the language's thousands separator; the other names take `args`
// in the order they appear in `other`.
template <class... A>
std::string trn(const char* one, const char* other, std::int64_t n, const A&... args) {
    const std::string values[] = {detail::arg(args)..., std::string()};
    return detail::plural(true, one, other, n, std::span<const std::string>(values, sizeof...(A)));
}

template <class... A>
std::string en(const char* text, const A&... args) {
    const std::string values[] = {detail::arg(args)..., std::string()};
    return detail::format(text, text, std::span<const std::string>(values, sizeof...(A)));
}

template <class... A>
std::string en_n(const char* one, const char* other, std::int64_t n, const A&... args) {
    const std::string values[] = {detail::arg(args)..., std::string()};
    return detail::plural(false, one, other, n, std::span<const std::string>(values, sizeof...(A)));
}

// `value` with the thousands separator of the current language: 11280 -> "11,280" or "11.280".
std::string format_number(std::int64_t value);
// `value` with `digits` digits after the decimal sign of the current language: 18.6 or 18,6.
std::string format_decimal(double value, int digits);

// --- Languages -------------------------------------------------------------------------------

struct Language {
    const char* code;          // "de", "pt-BR": the name of its file in translations/
    const char* native_name;   // "Deutsch", never translated
    const char* english_name;  // "German"
    const char* steam_name;    // "german", as Steam's web pages call it
    int plural_forms;
    const char* thousands;     // UTF-8 thousands separator
};

// English first, then the translated languages ordered by their own name.
std::span<const Language> languages();
// Null for an unknown code.
const Language* find_language(std::string_view code);
// The supported language closest to a Windows language name ("de-AT" -> "de"), else "en".
std::string match_language(std::string_view windows_name);
// Index of the plural form for `n` in `code`, in the order of the .po files.
int plural_index(std::string_view code, std::int64_t n);

// --- Loading ---------------------------------------------------------------------------------

// Shows `code` from now on. `layers` are the parsed files, the most trusted last: an entry of a
// later layer replaces the same entry of an earlier one. Entries that are empty, marked fuzzy, or
// whose placeholders differ from the English ones are left out, so those texts stay English.
void install(std::string_view code, std::span<const std::vector<PoEntry>> layers);
// The code shown now ("en" before the first install).
std::string current_language();
// Counts up at every install, for caches of translated texts.
std::uint32_t generation();

// Whether a translation can stand in for its English text: every plural form filled, the same
// placeholders, and no "##" (which would cut a label). `why` gets the reason in English.
bool usable(const PoEntry& entry, std::string_view code, std::string* why = nullptr);

// Development: "qps" shows every translated text as ‹Ĺôñğér ţéхţ›, so an untranslated text and a
// layout that is too tight stand out in the screenshots.
inline constexpr std::string_view kPseudoLanguage = "qps";
// Texts asked for that the current language has no entry for, since the last call.
std::set<std::string> take_missing();

}  // namespace stc::i18n

namespace stc {
using i18n::en;
using i18n::en_n;
using i18n::tr;
using i18n::tr_msg;
using i18n::trc;
using i18n::trf;
using i18n::trl;
using i18n::trn;
}  // namespace stc
