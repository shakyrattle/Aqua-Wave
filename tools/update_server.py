#!/usr/bin/env python3
"""Offers the newest build of Aqua Wave to a 3DS on the same Wi-Fi network.

    make update        builds the app, then runs this until Ctrl+C

On the 3DS: Settings > Help & about > Update. It can stay running while the app
is built again: the files are read afresh each time a 3DS asks. The protocol is
described in source/update.h. Only the two app files are offered, nothing else.
"""
import http.server
import socket
import sys
import threading
import zlib
from pathlib import Path

PORT = 27841
ROOT = Path(__file__).resolve().parent.parent
FILES = {"3dsx": ROOT / "aqua-wave.3dsx", "cia": ROOT / "aqua-wave.cia"}
BUILD_ID = ROOT / "build" / "build_id.txt"


def answer():
    """What to tell a 3DS, or None while there is no build."""
    try:
        build = BUILD_ID.read_text().strip()
    except OSError:
        return None
    lines = ["AQUA WAVE UPDATE 1", "computer = " + socket.gethostname().split(".")[0][:40],
             "build = " + build, "port = %d" % PORT]
    found = False
    for kind, path in FILES.items():
        # A .cia made before the newest build would put an older app back.
        if path.is_file() and path.stat().st_mtime >= BUILD_ID.stat().st_mtime:
            data = path.read_bytes()
            lines.append("%s = %d %08x" % (kind, len(data), zlib.crc32(data)))
            found = True
    return ("\n".join(lines) + "\n").encode() if found else None


def answer_questions(sock):
    while True:
        try:
            text, sender = sock.recvfrom(256)
            if text.strip() != b"AQUA WAVE UPDATE?":
                continue
            reply = answer()
            if reply:
                sock.sendto(reply, sender)
                print("A 3DS asked (%s)." % sender[0], flush=True)
        except OSError as error:
            print("Couldn't answer:", error, file=sys.stderr)


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        path = {"/" + p.name: p for p in FILES.values()}.get(self.path)
        if not path or not path.is_file():
            self.send_error(404)
            return
        data = path.read_bytes()
        self.send_response(200)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)
        print("Sent %s (%.1f MB)." % (path.name, len(data) / 1048576), flush=True)

    def log_message(self, *args):
        pass


def main():
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        sock.bind(("", PORT))
        server = http.server.ThreadingHTTPServer(("", PORT), Handler)
    except OSError as error:
        sys.exit("Couldn't start (is it running already?): %s" % error)
    threading.Thread(target=answer_questions, args=(sock,), daemon=True).start()
    print("Ready. On the 3DS: Settings > Help & about > Update. Ctrl+C stops this.", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print()


if __name__ == "__main__":
    main()
