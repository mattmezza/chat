"""Fail when C code writes markup around the HTML builder.

Files that write HTML (they call bare_html_* or html()) must not pass markup to the
plain buf() writer, bare_html_format() formats must be string literals, and trusted
markup from a variable may only reach bare_html_raw()/html_raw() in reviewed functions.
"""
from pathlib import Path
import re
import sys

# Functions whose html_raw() argument has been reviewed: view output or the message
# renderer.
REVIEWED_RAW = {
    "chat.c": {"timeline_html"},
    "db.c": {"html_raw"},
    "delivery.c": {"smtp_rendered_mail"},  # Inserts the escaped HTML from bare_mail_render.
    "jobs.c": {"scheduled_card"},
    "panel_views.c": {"view_page", "field", "view_dialog"},
}
LITERALS = r'(?:\s*"(?:[^"\\\n]|\\.)*")+\s*'
LITERAL = re.compile(LITERALS + r"$", re.S)
CHOICE = re.compile(r"[^\"?]*\?" + LITERALS + ":" + LITERALS + r"$", re.S)


def calls(source, name):
    """Yield (line, function, first two arguments) for each call of name."""
    for match in re.finditer(r"(?<![\w.>])" + name + r"\s*\(", source):
        depth, start, cursor, args, quote = 1, match.end(), match.end(), [], None
        while depth and cursor < len(source):
            char = source[cursor]
            if quote:
                if char == "\\": cursor += 1
                elif char == quote: quote = None
            elif char in "\"'": quote = char
            elif char in "([{": depth += 1
            elif char in ")]}":
                depth -= 1
                if not depth: args.append(source[start:cursor])
            elif char == "," and depth == 1:
                args.append(source[start:cursor]); start = cursor + 1
            cursor += 1
        head = source[:match.start()]
        if re.search(r"\b(void|bare_response \*)\s*$", head):
            continue  # a declaration or definition, not a call
        functions = re.findall(r"^[A-Za-z][^;{}()]*?\b(\w+)\s*\([^;{}]*\)\s*\{", head, re.M)
        args = [re.sub(r"^\s*#.*$", "", a, flags=re.M).strip() for a in args]
        yield head.count("\n") + 1, functions[-1] if functions else "", args


def check(path, source=None):
    source = path.read_text() if source is None else source
    if "bare_html_" not in source and "html(r" not in source:
        return []
    failures = []
    for line, _, args in calls(source, "buf"):
        if len(args) > 1 and re.search(r"<[A-Za-z/!]", "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', args[1]))):
            failures.append(f"{path.name}:{line}: markup through buf(); use bare_html_format()")
    for line, _, args in calls(source, "bare_html_format"):
        if len(args) > 1 and not (LITERAL.match(args[1]) or CHOICE.match(args[1])):
            failures.append(f"{path.name}:{line}: bare_html_format() needs a literal format")
    for line, function, args in calls(source, "bare_html_raw"):
        if args and not re.fullmatch(r"BARE_STR\(" + LITERALS + r"\)", args[-1], re.S) and \
                function not in REVIEWED_RAW.get(path.name, ()):
            failures.append(f"{path.name}:{line}: bare_html_raw() of a non-literal in {function}()")
    for line, function, args in calls(source, "html_raw"):
        if function == "html_raw" or (args and LITERAL.match(args[-1])):
            continue
        if function not in REVIEWED_RAW.get(path.name, ()):
            failures.append(f"{path.name}:{line}: html_raw() of a non-literal in unreviewed {function}()")
    return failures


if __name__ == "__main__":
    root = Path(__file__).resolve().parent.parent
    failures = [f for path in sorted((root / "backend").glob("*.c")) for f in check(path)]
    sample = 'bare_response *v(void)\n{\n    buf(&b, "<p>%s</p>", x);\n    html_raw(&b, x);\n    return html(r, &b, 200);\n}\n'
    assert len(check(Path("sample.c"), sample)) == 2, check(Path("sample.c"), sample)
    print("\n".join(failures) or "HTML writers ok")
    sys.exit(1 if failures else 0)
