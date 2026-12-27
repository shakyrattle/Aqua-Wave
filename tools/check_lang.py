#!/usr/bin/env python3
"""Checks the languages in lang/ against the app's code (make lang).

Errors: a text the code doesn't have (so its translation is never shown), or a
translation whose %s, %d... aren't the English ones in the same order (which
could crash the app). It also lists what a language still leaves in English.
"""
import glob
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
STRING = r'"(?:[^"\\\n]|\\.)*"'
SPECIFIER = re.compile(r"%(?:%|[-+ 0#]*[0-9]*(?:\.[0-9*]+)?(?:hh|h|ll|l|z)?[a-zA-Z])")


def unescape(text):
    out = bytearray()
    i = 0
    raw = text.encode()
    while i < len(raw):
        if raw[i : i + 2] == b"\\x":
            out.append(int(raw[i + 2 : i + 4], 16))
            i += 4
        elif raw[i : i + 1] == b"\\":
            out += {b"n": b"\n", b"t": b"\t"}.get(raw[i + 1 : i + 2], raw[i + 1 : i + 2])
            i += 2
        else:
            out.append(raw[i])
            i += 1
    return out.decode("utf-8", "replace")


def code_strings():
    """Every string in the code, and those given to T() or TN(), which are certainly shown."""
    every, shown = set(), set()
    for path in glob.glob(os.path.join(ROOT, "source", "*.[ch]")):
        code = open(path, encoding="utf-8").read()
        code = re.sub(r"/\*.*?\*/", " ", code, flags=re.S)
        code = code.replace(" WITH_OPUS ", ' ", Opus" ')  # a macro of formats.c
        for match in re.finditer(STRING + r"(?:\s*" + STRING + ")*", code):
            text = unescape("".join(s[1:-1] for s in re.findall(STRING, match.group())))
            every.add(text)
            if re.search(r"\bTN?\($", code[: match.start()].rstrip()[-8:]):
                shown.add(text)
    return every, shown


def read(path):
    texts, english = {}, None
    for line in open(path, encoding="utf-8").read().split("\n"):
        if line.startswith("= "):
            english = line[2:]
        elif english and line:
            if english in texts:
                print(f"{os.path.basename(path)}: twice: {english}")
            texts[english] = line
            english = None
    return texts


def main():
    every, shown = code_strings()
    languages = {os.path.basename(p)[:-4]: read(p) for p in sorted(glob.glob(os.path.join(ROOT, "lang", "*.txt")))}
    known = set().union(*languages.values())
    errors = 0
    for name, texts in languages.items():
        for english, text in texts.items():
            if english not in every:
                print(f"{name}: not in the code: {english}")
                errors += 1
            if SPECIFIER.findall(english) != SPECIFIER.findall(re.sub(r"(\d|d) %%", r"\1%%", text)):
                print(f"{name}: the % parts differ: {english} -> {text}")
                errors += 1
        for english in sorted(known - set(texts)):
            print(f"{name}: missing: {english}")
    for english in sorted(shown - known):
        if re.search(r"[A-Za-z]{2}", SPECIFIER.sub("", english)):
            print(f"in no language: {english}")
    print(f"{len(languages)} languages, {len(known)} texts, {errors} errors")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
