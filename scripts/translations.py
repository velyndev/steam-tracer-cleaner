#!/usr/bin/env python3
"""Collects the app's texts and keeps translations/*.po in step with them.

    python scripts/translations.py update            texts from the source into every .po file
    python scripts/translations.py check             fails when a file is out of step or unusable
    python scripts/translations.py apply de FILE     takes the entries of a .po text (a correction
                                                     sent as an issue) into translations/de.po
    python scripts/translations.py status            how much of each language is translated
    python scripts/translations.py unmarked [PATH]   texts in the source that no call translates
    python scripts/translations.py similar           texts that nearly repeat another one

Needs Python 3.9 or newer and nothing else. How a text is marked: core/i18n/i18n.hpp.
"""
import argparse
import difflib
import io
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FOLDER = os.path.join(ROOT, "translations")
SOURCES = ("ui", "app", "core", "platform")

# code: (English name, Plural-Forms header, number of forms). The app has the same rules in
# core/i18n/i18n.cpp (plural_index), where a new language also needs its line.
SLAVIC = ("nplurals=3; plural=(n%10==1 && n%100!=11 ? 0 : n%10>=2 && n%10<=4 && "
          "(n%100<12 || n%100>14) ? 1 : 2);")
LANGUAGES = {
    "de": ("German", "nplurals=2; plural=(n != 1);", 2),
    "es": ("Spanish", "nplurals=2; plural=(n != 1);", 2),
    "fr": ("French", "nplurals=2; plural=(n > 1);", 2),
    "it": ("Italian", "nplurals=2; plural=(n != 1);", 2),
    "pl": ("Polish", "nplurals=3; plural=(n==1 ? 0 : n%10>=2 && n%10<=4 && "
                     "(n%100<12 || n%100>14) ? 1 : 2);", 3),
    "pt-BR": ("Portuguese (Brazil)", "nplurals=2; plural=(n > 1);", 2),
    "tr": ("Turkish", "nplurals=2; plural=(n != 1);", 2),
    "ru": ("Russian", SLAVIC, 3),
    "uk": ("Ukrainian", SLAVIC, 3),
    "zh-CN": ("Chinese (Simplified)", "nplurals=1; plural=0;", 1),
    "ja": ("Japanese", "nplurals=1; plural=0;", 1),
    "ko": ("Korean", "nplurals=1; plural=0;", 1),
}

# Call: which arguments hold (context, text, plural); None when the call has no such argument.
CALLS = {
    "tr": (None, 0, None), "trl": (None, 0, None), "trf": (None, 0, None), "N_": (None, 0, None),
    "en": (None, 0, None), "trc": (0, 1, None), "trn": (None, 0, 1), "en_n": (None, 0, 1),
}
MESSAGE_CALLS = {"en", "en_n"}
LABEL_CALLS = {"trl", "N_"}
PLACEHOLDER = re.compile(r"\{([a-z_]+)\}")


class Problem(Exception):
    pass


# --- C++ -------------------------------------------------------------------------------------

TOKEN = re.compile(r"""
    (?P<comment>//[^\n]*|/\*.*?\*/)
  | (?P<raw>(?:u8|L|u|U)?R"(?P<delim>[^(\s]*)\(.*?\)(?P=delim)")
  | (?P<string>(?:u8|L|u|U)?"(?:[^"\\\n]|\\.)*")
  | (?P<char>L?'(?:[^'\\\n]|\\.)+')
  | (?P<ident>[A-Za-z_]\w*)
  | (?P<number>\d[\w.']*)
  | (?P<space>\s+)
  | (?P<punct>.)
""", re.X | re.S)
ESCAPES = {"n": "\n", "t": "\t", "r": "\r", "0": "\0", '"': '"', "'": "'", "\\": "\\"}


def unescape(body):
    def one(m):
        if m.group(1):  # \xNN, a UTF-8 byte
            return chr(0xDC00 + int(m.group(1), 16))
        return ESCAPES.get(m.group(2), m.group(2))
    text = re.sub(r"\\(?:x([0-9A-Fa-f]{2})|(.))", one, body)
    raw = b"".join(bytes([ord(c) - 0xDC00]) if 0xDC00 <= ord(c) <= 0xDCFF else c.encode("utf-8") for c in text)
    return raw.decode("utf-8")


def tokens_of(source):
    """(kind, text, line) without comments and spaces; the text of a string is its value."""
    out, line = [], 1
    for m in TOKEN.finditer(source):
        kind, text = m.lastgroup, m.group()
        if kind == "delim":
            kind = "raw"
        if kind == "string":
            out.append(("wide" if text[0] in "LuU" and not text.startswith("u8") else "string",
                        unescape(text[text.index('"') + 1:-1]), line))
        elif kind == "raw":
            out.append(("code", text, line))
        elif kind not in ("comment", "space"):
            out.append((kind, text, line))
        line += text.count("\n")
    return out


def arguments(toks, i):
    """The arguments of the call whose "(" is toks[i], and the index after its ")"."""
    args, depth, j = [[]], 0, i
    while j < len(toks):
        text = toks[j][1] if toks[j][0] in ("punct",) else None
        if text and text in "([{":
            depth += 1
            if depth > 1:
                args[-1].append(toks[j])
        elif text and text in ")]}":
            depth -= 1
            if depth == 0:
                return ([] if args == [[]] else args), j + 1
            args[-1].append(toks[j])
        elif text == "," and depth == 1:
            args.append([])
        else:
            args[-1].append(toks[j])
        j += 1
    return args, j


def literal(arg, where):
    """The joined literals of an argument, None when it has none; mixed arguments are an error."""
    strings = [t for t in arg if t[0] in ("string", "wide")]
    if not strings:
        return None
    if len(strings) != len(arg) or any(t[0] == "wide" for t in strings):
        raise Problem(f"{where}: a translated text must be one plain literal; "
                      f"write (a ? tr(\"x\") : tr(\"y\")) instead of tr(a ? \"x\" : \"y\")")
    return "".join(t[1] for t in strings)


def source_files(paths=None):
    for top in paths or SOURCES:
        top = os.path.join(ROOT, top)
        if os.path.isfile(top):
            yield top
            continue
        for folder, dirs, files in os.walk(top):
            dirs.sort()
            rel = os.path.relpath(folder, ROOT).replace("\\", "/")
            if rel.startswith("core/i18n"):
                continue
            for name in sorted(files):
                # The dev modes show English only.
                if name.endswith((".cpp", ".hpp")) and not re.search("capture|fixture|dev_states", name):
                    yield os.path.join(folder, name)


class Text:
    def __init__(self, context, text, plural):
        self.context, self.id, self.plural = context, text, plural
        self.refs, self.message, self.str, self.fuzzy = [], False, [], False

    @property
    def key(self):
        return (self.context, self.id)


def extract():
    texts, problems = {}, []
    for path in source_files():
        rel = os.path.relpath(path, ROOT).replace("\\", "/")
        with io.open(path, encoding="utf-8") as f:
            toks = tokens_of(f.read())
        for i, (kind, name, line) in enumerate(toks[:-1]):
            if kind != "ident" or name not in CALLS or toks[i + 1][:2] != ("punct", "("):
                continue
            if i and toks[i - 1][:2] == ("punct", "."):
                continue
            where = f"{rel}:{line}"
            args, _ = arguments(toks, i + 1)
            at_context, at_text, at_plural = CALLS[name]
            try:
                if len(args) <= max(at_text, at_plural or 0):
                    continue
                text = literal(args[at_text], where)
                if text is None:
                    continue
                context = literal(args[at_context], where) if at_context is not None else ""
                plural = literal(args[at_plural], where) if at_plural is not None else ""
                if name in LABEL_CALLS:
                    text = text.split("##")[0]
                elif "##" in text:
                    raise Problem(f'{where}: "##" in a text; labels go through trl()')
                if not text:
                    continue
                if text != text.strip():
                    raise Problem(f"{where}: {text!r} starts or ends with a space; "
                                  "build the whole sentence with trf()")
                if re.search(r"%[sdu]|%zu|%l", text):
                    raise Problem(f"{where}: {text!r} holds a printf format; use {{name}} and trf()")
                named = set(PLACEHOLDER.findall(plural or text))
                if name in ("trf", "en") and len(args) - 1 != len(named) and at_plural is None:
                    raise Problem(f"{where}: {text!r} has {len(named)} placeholder(s) and {len(args) - 1} value(s)")
                if at_plural is not None and len(args) - 3 != len(named - {"n"}):
                    raise Problem(f"{where}: {plural!r} has {len(named - {'n'})} placeholder(s) beside {{n}} "
                                  f"and {len(args) - 3} value(s)")
                if at_plural is None and name not in ("trf", "en", "N_", "tr", "trc") and named:
                    raise Problem(f"{where}: {text!r} has placeholders; use trf()")
                known = texts.setdefault((context, text), Text(context, text, plural))
                if known.plural != plural:
                    if known.plural and plural:
                        raise Problem(f"{where}: {text!r} is used with two different plurals")
                    raise Problem(f"{where}: {text!r} is used with and without a count")
                if rel not in known.refs:
                    known.refs.append(rel)
                known.message = known.message or name in MESSAGE_CALLS
            except Problem as p:
                problems.append(str(p))
    return texts, problems


# --- .po -------------------------------------------------------------------------------------

def quote(text):
    return '"' + (text.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n")
                  .replace("\t", "\\t").replace("\r", "\\r")) + '"'


def parse_po(source):
    out, now, target, done = {}, None, None, False
    for line in source.lstrip("\ufeff").splitlines() + [""]:
        line = line.strip()
        if now and (not line or (done and (line.startswith("#") or line.startswith(("msgctxt", "msgid "))))):
            if now.id:
                out[now.key] = now
            now, target, done = None, None, False
        if not line:
            continue
        now = now or Text("", "", "")
        if line.startswith("#"):
            now.fuzzy = now.fuzzy or (line.startswith("#,") and "fuzzy" in line)
            now.message = now.message or line == "#. message"
            continue
        m = re.match(r'(?:(msgctxt|msgid_plural|msgid|msgstr)(?:\[(\d)\])?\s*)?"((?:[^"\\]|\\.)*)"$', line)
        if not m:
            raise Problem(f"cannot read this line: {line}")
        word, form, body = m.groups()
        if word:
            target = (word, int(form or 0))
        body = re.sub(r"\\(.)", lambda e: ESCAPES.get(e.group(1), e.group(1)), body)
        if target is None:
            raise Problem(f"a text without a keyword: {line}")
        if target[0] == "msgctxt":
            now.context += body
        elif target[0] == "msgid":
            now.id += body
        elif target[0] == "msgid_plural":
            now.plural += body
        else:
            done = True
            while len(now.str) <= target[1]:
                now.str.append("")
            now.str[target[1]] += body
    return out


def write_po(path, texts, code):
    name, plurals, forms = LANGUAGES[code] if code else ("", "nplurals=2; plural=(n != 1);", 2)
    head = [f"# {name} translation of Steam Tracer Cleaner." if code
            else "# Every text of Steam Tracer Cleaner, made by scripts/translations.py.",
            "# Correct a msgstr line and send the change: translations/README.md says how."
            if code else "# Do not edit: a new language starts as a copy of this file.",
            'msgid ""', 'msgstr ""', '"Project-Id-Version: steam-tracer-cleaner\\n"',
            '"MIME-Version: 1.0\\n"', '"Content-Type: text/plain; charset=UTF-8\\n"',
            '"Content-Transfer-Encoding: 8bit\\n"', f'"Language: {(code or "").replace("-", "_")}\\n"',
            f'"Plural-Forms: {plurals}\\n"']
    blocks = ["\n".join(head)]
    for t in texts:
        lines = ["#. message"] if t.message else []
        lines += [f"#: {ref}" for ref in t.refs[:3]]
        if t.fuzzy:
            lines.append("#, fuzzy")
        if t.context:
            lines.append("msgctxt " + quote(t.context))
        lines.append("msgid " + quote(t.id))
        if t.plural:
            lines.append("msgid_plural " + quote(t.plural))
            for i in range(forms):
                lines.append(f"msgstr[{i}] " + quote(t.str[i] if i < len(t.str) else ""))
        else:
            lines.append("msgstr " + quote(t.str[0] if t.str else ""))
        blocks.append("\n".join(lines))
    body = "\n\n".join(blocks) + "\n"
    old = None
    if os.path.exists(path):
        with io.open(path, encoding="utf-8", newline="") as f:
            old = f.read()
    if old == body:
        return False
    with io.open(path, "w", encoding="utf-8", newline="") as f:
        f.write(body)
    return True


def po_path(code):
    return os.path.join(FOLDER, code + ".po")


def read_language(code):
    if not os.path.exists(po_path(code)):
        return {}
    with io.open(po_path(code), encoding="utf-8") as f:
        try:
            return parse_po(f.read())
        except Problem as p:
            raise Problem(f"translations/{code}.po: {p}")


def fault(t, code):
    """Why the app would not use this translation; the same rules as i18n::usable()."""
    forms = LANGUAGES[code][2] if t.plural else 1
    if len(t.str) != forms:
        return f"needs {forms} plural form(s)"
    wanted = set(PLACEHOLDER.findall(t.plural or t.id))
    for s in t.str:
        if not s:
            return "is empty"
        if "##" in s:
            return 'contains "##"'
        have = set(PLACEHOLDER.findall(s))
        if t.plural and "n" in wanted:
            have.add("n")
        if have != wanted:
            return "has other placeholders than the English text: " + ", ".join(
                "{" + n + "}" for n in sorted(have ^ wanted))
    return None


# --- Commands --------------------------------------------------------------------------------

def merged(texts, old):
    out = []
    for key, t in texts.items():
        n = Text(t.context, t.id, t.plural)
        n.refs, n.message = t.refs, t.message
        was = old.get(key)
        if was and bool(was.plural) == bool(t.plural):
            n.str, n.fuzzy = was.str, was.fuzzy or was.plural != t.plural
        out.append(n)
    return out


def extract_or_stop():
    texts, problems = extract()
    if problems:
        print("\n".join(problems), file=sys.stderr)
        sys.exit(1)
    return texts


def cmd_update(_):
    texts = extract_or_stop()
    os.makedirs(FOLDER, exist_ok=True)
    write_po(os.path.join(FOLDER, "template.pot"), list(texts.values()), None)
    for code in LANGUAGES:
        write_po(po_path(code), merged(texts, read_language(code)), code)
    print(f"{len(texts)} texts")
    cmd_status(None)


def cmd_status(_):
    for code in LANGUAGES:
        entries = read_language(code)
        good = sum(1 for t in entries.values() if not t.fuzzy and fault(t, code) is None)
        print(f"{code:6} {good} of {len(entries)}")


def cmd_check(args):
    texts, problems = extract()
    for code in LANGUAGES:
        try:
            entries = read_language(code)
        except Problem as p:
            problems.append(str(p))
            continue
        gone = [k for k in entries if k not in texts]
        new = [k for k in texts if k not in entries]
        if gone or new:
            example = (new or gone)[0][1]
            problems.append(f"translations/{code}.po is out of step ({len(new)} new, {len(gone)} gone, "
                            f"like {example!r}): run python scripts/translations.py update")
        for t in entries.values():
            why = fault(t, code)
            if why and (any(t.str) or args.complete):
                problems.append(f"translations/{code}.po: {t.id!r} {why}")
    if problems:
        print("\n".join(problems), file=sys.stderr)
        print(f"{len(problems)} problem(s)", file=sys.stderr)
        sys.exit(1)
    print(f"{len(texts)} texts, {len(LANGUAGES)} languages: in step")


def cmd_apply(args):
    entries = read_language(args.code)
    with io.open(args.file, encoding="utf-8") as f:
        source = f.read()
    # An issue may carry the entries in a code block.
    block = re.search(r"```[a-z]*\n(.*?)```", source, re.S)
    taken = 0
    for key, t in parse_po(block.group(1) if block else source).items():
        if key not in entries:
            print(f"not a text of the app: {t.id!r}")
            continue
        t.plural = entries[key].plural
        why = fault(t, args.code)
        if why:
            print(f"left out, {why}: {t.id!r}")
            continue
        entries[key].str, entries[key].fuzzy = t.str, False
        taken += 1
    # Written through the source, so the order and the references stay as update makes them.
    write_po(po_path(args.code), merged(extract_or_stop(), entries), args.code)
    print(f"{taken} entries taken into translations/{args.code}.po")


NOT_SHOWN = re.compile(r"spdlog|^(?:trace|debug|info|warn|error|critical)$|PushID|GetID|^Icon$|OpenPopup|hash|Hash|getenv|SetNextWindow|contains|"
                       r"static_assert|to_json|from_json|FindIcon|RegisterIcon")


def cmd_unmarked(args):
    count = 0
    for path in source_files(args.paths or ("ui", "app")):
        rel = os.path.relpath(path, ROOT).replace("\\", "/")
        with io.open(path, encoding="utf-8") as f:
            source = f.read()
        lines = source.split("\n")
        toks = tokens_of(source)
        calls, last = [], None
        for i, (kind, text, line) in enumerate(toks):
            if kind == "punct" and text in "([{":
                calls.append(last if text == "(" else (calls[-1] if calls else None))
            elif kind == "punct" and text in ")]}":
                if calls:
                    calls.pop()
            elif kind in ("string", "wide"):
                name = calls[-1] if calls else None
                shown = text.split("##")[0]
                if (name in CALLS or (name and NOT_SHOWN.search(name)) or "i18n: not shown" in lines[line - 1]
                        or not re.search(r"[A-Za-z]{2}", re.sub(r"%[-+.\d]*[a-z]+", "", shown))
                        or not re.search(r"^[A-Z]|[a-z,.:] |^ [a-z]| [a-z]", shown)
                        or (i > 1 and toks[i - 1][1] == "=" and toks[i - 2][1] == "keywords")
                        or (i and toks[i - 1][1] in ("include", "["))):
                    pass
                else:
                    print(f"{rel}:{line}: {text!r}")
                    count += 1
            last = text if kind == "ident" else (last if kind == "punct" and text in "<>:" else None)
    print(f"{count} text(s) without a translation call")


def cmd_similar(_):
    texts = extract_or_stop()
    plain = {}
    for t in texts.values():
        plain.setdefault(re.sub(r"[^a-z0-9{}]+", " ", t.id.lower()).strip(), []).append(t)
    for same in plain.values():
        if len(same) > 1:
            print("same but for case or punctuation: " + " | ".join(repr(t.id) for t in same))
            for t in same:
                print(f"    {t.id!r}: {', '.join(t.refs)}")
    keys = sorted(k for k in plain if len(k) > 14)
    for i, a in enumerate(keys):
        for b in keys[i + 1:i + 60]:
            if a[:5] != b[:5]:
                break
            if difflib.SequenceMatcher(None, a, b).ratio() > 0.88:
                x, y = plain[a][0], plain[b][0]
                print(f"close: {x.id!r} ({x.refs[0]}) | {y.id!r} ({y.refs[0]})")


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    sys.stderr.reconfigure(encoding="utf-8")
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="command", required=True)
    sub.add_parser("update").set_defaults(run=cmd_update)
    check = sub.add_parser("check")
    check.add_argument("--complete", action="store_true", help="also fail on texts without a translation")
    check.set_defaults(run=cmd_check)
    apply = sub.add_parser("apply")
    apply.add_argument("code", choices=sorted(LANGUAGES))
    apply.add_argument("file")
    apply.set_defaults(run=cmd_apply)
    sub.add_parser("status").set_defaults(run=cmd_status)
    unmarked = sub.add_parser("unmarked")
    unmarked.add_argument("paths", nargs="*")
    unmarked.set_defaults(run=cmd_unmarked)
    sub.add_parser("similar").set_defaults(run=cmd_similar)
    args = p.parse_args()
    try:
        args.run(args)
    except Problem as e:
        print(e, file=sys.stderr)
        sys.exit(1)


if __name__ == "__main__":
    main()
