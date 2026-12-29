# Translations

Every text of Steam Tracer Cleaner, one file per language. The translations were AI generated, so
some of them are wrong or sound odd. Corrections from people who speak the language are welcome.

| File | Language | | File | Language |
|---|---|---|---|---|
| [de.po](de.po) | Deutsch | | [ru.po](ru.po) | Русский |
| [es.po](es.po) | Español | | [uk.po](uk.po) | Українська |
| [fr.po](fr.po) | Français | | [zh-CN.po](zh-CN.po) | 简体中文 |
| [it.po](it.po) | Italiano | | [ja.po](ja.po) | 日本語 |
| [pl.po](pl.po) | Polski | | [ko.po](ko.po) | 한국어 |
| [pt-BR.po](pt-BR.po) | Português (Brasil) | | [tr.po](tr.po) | Türkçe |

## Correcting a translation

**In the app.** Click the flag at the top right, then **Correct a translation**. Search for the text as
you see it, change it, and it shows at once on your PC. **Send to GitHub** opens an issue with your
corrections filled in.

**On GitHub.** Open the file above, click the pencil, change the `msgstr` line and propose the
change. The build checks the file for you.

```po
#: ui/pages/backups_page.cpp
msgid "Delete backup"
msgstr "Sicherung löschen"
```

- `msgid` is the English text. Leave it as it is.
- Keep the names in braces: `{file}` is replaced by the name of a file. They may stand anywhere
  in the sentence.
- `msgstr[0]`, `msgstr[1]` and so on are the forms for different counts. The `Plural-Forms` line at the
  top of the file says which form belongs to which count.
- A text that is left empty shows in English.

A merged correction reaches everyone at the next start of the app, without a new release. The names of
games are not in these files: they stay as Steam writes them.

## For maintainers

`scripts/translations.py` needs Python 3.9 or newer and nothing else.

| Command | What it does |
|---|---|
| `python scripts/translations.py apply de FILE` | Takes the corrections of an issue (its text saved as FILE) into `de.po` |
| `python scripts/translations.py update` | Brings every file in step with the texts in the source |
| `python scripts/translations.py check` | What the build runs: files in step, placeholders and plural forms intact |
| `python scripts/translations.py status` | How much of each language is translated |

### Adding a language

1. Add its line to `LANGUAGES` in `scripts/translations.py` and run `update`, which creates the file.
2. Add it to `kLanguages` in `core/i18n/i18n.cpp`, and its plural rule to `plural_index` there when it
   is not "one, other".
3. Add the file to `app.rc`. The resource numbers follow the order of `kLanguages`.
4. Draw its flag in `ui/flags.cpp`.

Languages written from right to left, and scripts whose letters join or stack (Arabic, Hebrew, Hindi,
Thai), do not work: the UI library draws letter by letter.
