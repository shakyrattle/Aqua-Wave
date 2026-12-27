#!/usr/bin/env python3
"""Gathers the files of a GitHub release in release/ (see docs/BUILDING.md).

    make release       builds both versions of the app, then runs this

notes.md is the text for the release's page: that version's part of CHANGELOG.md,
and how to install it, with the QR code.

update.txt is what the app reads to learn about the release (source/update.h).
"""
import os
import re
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "release"


DEVKITPRO = Path(os.environ.get("DEVKITPRO", "/opt/devkitpro")) / "portlibs" / "3ds"

BSD_OPUS = DEVKITPRO / "include" / "opus" / "opus.h"


def write_licenses():
    """Every license the app's files need beside them, in one file."""
    fonts = ROOT / "assets" / "fonts"
    installed = DEVKITPRO / "licenses"
    texts = [("Aqua Wave", ROOT / "LICENSE"),
             ("The parts made by others", ROOT / "THIRD-PARTY.md"),
             ("Fraunhofer FDK AAC", ROOT / "source" / "third_party" / "fdk-aac" / "NOTICE"),
             ("curl", installed / "3ds-curl" / "COPYING"),
             ("Mbed TLS (the Apache License 2.0, also for Permanent Marker and Droid Sans)",
              fonts / "LICENSE-Apache-2.0.txt"),
             ("zlib", installed / "3ds-zlib" / "LICENSE"),
             ("Cherry Bomb One", fonts / "OFL-CherryBombOne.txt"),
             ("Bitstream Vera Sans Mono", fonts / "LICENSE-BitstreamVera.txt")]
    parts = ["%s\n%s\n\n%s\n" % (title, "=" * len(title), path.read_text(errors="replace").strip())
             for title, path in texts]
    # libopus comes without a license file: its text is at the top of its header.
    comment = BSD_OPUS.read_text(errors="replace").split("*/")
    text = "\n".join(line.strip(" /*") for line in "\n".join(comment[:2]).splitlines())
    if "Redistribution and use" not in text:
        sys.exit("libopus's license wasn't found in " + str(BSD_OPUS))
    parts.append("libopus\n=======\n\n%s\n" % text.strip())
    (OUT / "LICENSES.txt").write_text("\n\n".join(parts))


REPOSITORY = "https://github.com/shakyrattle/Aqua-Wave"
INSTALL = """## Install

**From the 3DS:** scan this with [3dsDL](https://github.com/ankushKun/3dsDL): **Scan QR Code**, **Download**, then install it. Or with FBI: **Remote Install**, then **Scan QR Code**. It always installs the latest version, on the Home Menu.

<img src="https://raw.githubusercontent.com/shakyrattle/Aqua-Wave/main/docs/install-qr.png" alt="QR code that installs the latest version of Aqua Wave" width="235">

**From a computer:** install `aqua-wave.cia` with FBI, or copy `aqua-wave.3dsx` into the `3ds` folder of the SD card for the Homebrew Launcher.

**Already have Aqua Wave?** Settings > Help & about > Update.

More in the [README](%s#getting-started). `LICENSES.txt` has the licenses of the parts made by others, and `update.txt` is for the app itself.
""" % REPOSITORY


def write_notes(version):
    changes = (ROOT / "CHANGELOG.md").read_text()
    part = re.search(r"^## %s\n(.*?)(?=^## |\Z)" % re.escape(version), changes, re.S | re.M)
    if not part:
        sys.exit("CHANGELOG.md says nothing about %s yet." % version)
    (OUT / "notes.md").write_text(part.group(1).strip() + "\n\n" + INSTALL)


def main():
    version = sys.argv[1] if len(sys.argv) > 1 else ""
    if not re.fullmatch(r"\d{1,3}\.\d{1,3}\.\d{1,3}", version):
        sys.exit("The version must be three numbers, such as 1.0.0 (VERSION in the Makefile).")
    lines = ["AQUA WAVE UPDATE 1", "version = " + version,
             "build = " + (ROOT / "build" / "build_id.txt").read_text().strip()]
    OUT.mkdir(exist_ok=True)
    for kind in ("3dsx", "cia"):
        source = ROOT / ("aqua-wave." + kind)
        data = source.read_bytes()
        if version.encode() not in data and kind == "3dsx":
            sys.exit("%s isn't version %s: build it again." % (source.name, version))
        (OUT / source.name).write_bytes(data)
        lines.append("%s = %d %08x" % (kind, len(data), zlib.crc32(data)))
    (OUT / "update.txt").write_text("\n".join(lines) + "\n")
    write_licenses()
    write_notes(version)
    print("\n".join(lines[1:]))
    print("\nIn release/: make a release with the tag v%s, notes.md as its text and the other files attached." % version)


main()
