#include <doctest/doctest.h>

#include <span>
#include <string>
#include <vector>

#include "core/i18n/i18n.hpp"
#include "core/i18n/po.hpp"

using namespace stc;

namespace {

// Shows `code` with these .po texts, the later one winning, and English again at the end.
struct Shown {
    Shown(const char* code, std::initializer_list<const char*> files) {
        std::vector<std::vector<i18n::PoEntry>> layers;
        for (const char* file : files) {
            layers.push_back(i18n::parse_po(file));
        }
        i18n::install(code, layers);
    }
    ~Shown() { i18n::install("en", {}); }
};

}  // namespace

TEST_CASE("po: entries, plurals, contexts and escapes are read") {
    const auto entries = i18n::parse_po(R"(msgid ""
msgstr ""
"Language: de\n"

#: ui/pages/backups_page.cpp
msgid "Restore"
msgstr "Wiederherstellen"

msgctxt "window"
msgid "Restore"
msgstr "Verkleinern"

#, fuzzy
msgid "Close"
msgstr "Zu"

msgid "{n} item"
msgid_plural "{n} items"
msgstr[0] "{n} Element"
msgstr[1] "{n} Elemente"

msgid ""
"First line\n"
"with a \"quote\" and a \\ backslash"
msgstr "x"
)");
    REQUIRE(entries.size() == 5);  // the header is not an entry
    CHECK(entries[0].id == "Restore");
    CHECK(entries[0].str == std::vector<std::string>{"Wiederherstellen"});
    CHECK(entries[1].context == "window");
    CHECK(entries[2].fuzzy);
    CHECK(entries[3].id_plural == "{n} items");
    CHECK(entries[3].str.size() == 2);
    CHECK(entries[4].id == "First line\nwith a \"quote\" and a \\ backslash");
}

TEST_CASE("po: what is written is read back the same") {
    std::vector<i18n::PoEntry> entries(2);
    entries[0].context = "theme";
    entries[0].id = "Light";
    entries[0].str = {"Hell"};
    entries[1].id = "{n} \"file\"\n";
    entries[1].id_plural = "{n} \"files\"\n";
    entries[1].str = {"{n} Datei\\", "{n} Dateien\\"};
    const auto again = i18n::parse_po(i18n::write_po(entries));
    REQUIRE(again.size() == 2);
    for (std::size_t i = 0; i < 2; ++i) {
        CHECK(again[i].context == entries[i].context);
        CHECK(again[i].id == entries[i].id);
        CHECK(again[i].id_plural == entries[i].id_plural);
        CHECK(again[i].str == entries[i].str);
    }
}

TEST_CASE("po: broken files do not break the reader") {
    for (const char* text : {"", "msgid", "msgid \"", "msgstr \"x\"", "msgid \"a\"\nmsgstr[99] \"b\"", "msgid \"a\\",
                             "\xff\xfe\x00", "msgid \"a\"\nmsgstr \"b\"\nmsgstr \"c\""}) {
        (void)i18n::parse_po(text);
    }
    const auto entries = i18n::parse_po("msgid \"broken\nmsgstr \"x\"\n\nmsgid \"Good\"\nmsgstr \"Gut\"\n");
    REQUIRE(!entries.empty());
    CHECK(entries.back().id == "Good");
}

TEST_CASE("i18n: English without a file") {
    CHECK(std::string(tr("Restore")) == "Restore");
    CHECK(trf("{a} of {b}", 3, "ten") == "3 of ten");
    CHECK(trn("{n} item", "{n} items", 1) == "1 item");
    CHECK(trn("{n} item", "{n} items", 12345) == "12,345 items");
    CHECK(i18n::format_number(1234567) == "1,234,567");
    CHECK(i18n::format_decimal(18.62, 1) == "18.6");
}

TEST_CASE("i18n: decimals follow the language") {
    {
        const Shown shown("de", {"msgid \"a\"\nmsgstr \"b\"\n"});
        CHECK(i18n::format_decimal(18.62, 1) == "18,6");
        CHECK(i18n::format_decimal(884.4, 0) == "884");
    }
    {
        const Shown shown("ja", {"msgid \"a\"\nmsgstr \"b\"\n"});
        CHECK(i18n::format_decimal(1.255, 2).starts_with("1.2"));
    }
}

TEST_CASE("i18n: a translation keeps ids, names values and picks the plural form") {
    const Shown shown("de", {R"(msgid "Restore"
msgstr "Wiederherstellen"

msgid "Move {file} to {folder}"
msgstr "Nach {folder}: {file}"

msgid "{n} item"
msgid_plural "{n} items"
msgstr[0] "{n} Element"
msgstr[1] "{n} Elemente"
)"});
    CHECK(i18n::current_language() == "de");
    CHECK(std::string(tr("Restore")) == "Wiederherstellen");
    const std::string label = trl("Restore###restore-button");
    CHECK(label.starts_with("Wiederherstellen###"));
    CHECK(label.ends_with("restore-button"));
    CHECK(trf("Move {file} to {folder}", "a.cfg", "cfg") == "Nach cfg: a.cfg");
    CHECK(trn("{n} item", "{n} items", 1) == "1 Element");
    CHECK(trn("{n} item", "{n} items", 12345) == "12.345 Elemente");
    CHECK(std::string(tr("Not in the file")) == "Not in the file");
}

TEST_CASE("i18n: a value cannot bring in a placeholder") {
    CHECK(trf("{a} and {b}", "{b}", "x") == "{b} and x");
}

TEST_CASE("i18n: a correction wins, an unusable one does not") {
    const char* shipped = "msgid \"Hello {name}\"\nmsgstr \"Hallo {name}\"\n";
    {
        const Shown shown("de", {shipped, "msgid \"Hello {name}\"\nmsgstr \"Servus {name}\"\n"});
        CHECK(trf("Hello {name}", "Ada") == "Servus Ada");
    }
    {
        const Shown shown("de", {shipped, "msgid \"Hello {name}\"\nmsgstr \"Servus {nome}\"\n"});
        CHECK(trf("Hello {name}", "Ada") == "Hallo Ada");
    }
}

TEST_CASE("i18n: a finished English message is translated with its values") {
    const Shown shown("de", {R"(#. message
msgid "{path} could not be deleted: {error}"
msgstr "{path} wurde nicht gelöscht: {error}"
)"});
    const std::string message = en("{path} could not be deleted: {error}", "C:\\x", "Access is denied");
    CHECK(message == "C:\\x could not be deleted: Access is denied");
    CHECK(tr_msg(message) == "C:\\x wurde nicht gelöscht: Access is denied");
    CHECK(tr_msg("Something else") == "Something else");
}

TEST_CASE("i18n: a message in the singular without a number gets its count") {
    const Shown shown("ru", {R"(#. message
msgid "One file is missing"
msgid_plural "{n} files are missing"
msgstr[0] "{n} f0"
msgstr[1] "{n} f1"
msgstr[2] "{n} f2"

#. message
msgid "A file of {game} is missing"
msgid_plural "{n} files of {game} are missing"
msgstr[0] "{game}: {n} g0"
msgstr[1] "{game}: {n} g1"
msgstr[2] "{game}: {n} g2"
)"});
    CHECK(tr_msg("One file is missing") == "1 f0");
    CHECK(tr_msg("21 files are missing") == "21 f0");
    CHECK(tr_msg("3 files are missing") == "3 f1");
    CHECK(tr_msg("A file of CS2 is missing") == "CS2: 1 g0");
    CHECK(tr_msg("5 files of CS2 are missing") == "CS2: 5 g2");
}

TEST_CASE("i18n: plural rules") {
    CHECK(i18n::plural_index("fr", 0) == 0);
    CHECK(i18n::plural_index("de", 0) == 1);
    CHECK(i18n::plural_index("ja", 5) == 0);
    for (const char* code : {"ru", "uk"}) {
        CHECK(i18n::plural_index(code, 1) == 0);
        CHECK(i18n::plural_index(code, 21) == 0);
        CHECK(i18n::plural_index(code, 3) == 1);
        CHECK(i18n::plural_index(code, 11) == 2);
        CHECK(i18n::plural_index(code, 14) == 2);
        CHECK(i18n::plural_index(code, 25) == 2);
    }
    CHECK(i18n::plural_index("pl", 1) == 0);
    CHECK(i18n::plural_index("pl", 21) == 2);
    CHECK(i18n::plural_index("pl", 22) == 1);
}

TEST_CASE("i18n: the Windows language picks a supported one") {
    CHECK(i18n::match_language("de-AT") == "de");
    CHECK(i18n::match_language("pt-PT") == "pt-BR");
    CHECK(i18n::match_language("zh-Hans-CN") == "zh-CN");
    CHECK(i18n::match_language("nl-NL") == "en");
    CHECK(i18n::match_language("") == "en");
    CHECK(i18n::find_language("xx") == nullptr);
}
