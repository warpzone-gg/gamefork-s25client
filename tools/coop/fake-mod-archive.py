#!/usr/bin/env python3
# Copyright (C) 2026 s25coop contributors
#
# SPDX-License-Identifier: GPL-2.0-or-later
"""A Warpzone server that only knows the mod archive, for testing the game's "Get more" page against the real
libwarpzone (ROADMAP 13e M2b/M3). Serves the endpoints wz_mods_list/wz_mod_detail/wz_mods_add/wz_mods_remove and
wz_sync_mods use (docs/api.md of the platform): /info, /auth/challenge + /auth/login (any signature is accepted),
/games/<game> (the descriptor JSON given with --descriptor), /games/<game>/mods, /mods/<name>, /mods/resolve,
/mods/<name>/<version>/download and /lockfiles/<hash>.

  fake-mod-archive.py --port 8765 --descriptor s25coop.json  map:island-pack:Island_pack:<dir with maps> ...

Each mod is category:name:title:folder; the folder's files become the mod's zip. Prints "READY <url>" when up.
Requests are logged to stderr.
"""
import argparse
import hashlib
import io
import json
import os
import sys
import zipfile
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

GAME = "s25coop"
VERSION = "1.0.0"


def build_mods(specs):
    mods = {}
    for spec in specs:
        category, name, title, folder = spec.split(":", 3)
        buf = io.BytesIO()
        with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
            for root, _dirs, files in sorted(os.walk(folder)):
                for f in sorted(files):
                    path = os.path.join(root, f)
                    z.write(path, os.path.relpath(path, folder))
        data = buf.getvalue()
        mods[name] = {
            "category": category,
            "title": title.replace("_", " "),
            "zip": data,
            "sha256": hashlib.sha256(data).hexdigest(),
        }
    return mods


def summary(name, m):
    return {"game": GAME, "name": name, "title": m["title"], "category": m["category"], "author": "Tester",
            "latest": VERSION, "description": "A test mod served by fake-mod-archive.py", "downloads": 0,
            "updated": 0, "tags": []}


def lock_entry(name, m):
    return {"name": name, "version": VERSION, "sha256": m["sha256"], "size": len(m["zip"]), "category": m["category"]}


def lockfile(game_version, names, mods):
    entries = sorted((lock_entry(n, mods[n]) for n in set(names)), key=lambda e: e["name"])
    h = hashlib.sha256()
    h.update(b"warpzone-lock-1\n" + GAME.encode() + b"\n")
    for e in entries:
        h.update(f"{e['name']}@{e['version']}={e['sha256']}\n".encode())
    return {"format": 1, "game": GAME, "game_version": game_version, "mods": entries,
            "order": [e["name"] for e in entries], "hash": h.hexdigest()}


def make_handler(mods, descriptor, locks):
    prefix = "/api/v1"

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, fmt, *args):
            sys.stderr.write("fake-mod-archive: " + (fmt % args) + "\n")

        def reply(self, status, body, content_type="application/json"):
            data = body if isinstance(body, bytes) else json.dumps(body).encode()
            self.send_response(status)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def error(self, status, code, message):
            self.reply(status, {"error": {"code": code, "message": message}})

        def body(self):
            n = int(self.headers.get("Content-Length") or 0)
            return json.loads(self.rfile.read(n) or b"{}")

        def route(self):
            url = urlparse(self.path)
            if not url.path.startswith(prefix):
                return None, []
            return url, [p for p in url.path[len(prefix):].split("/") if p]

        def do_GET(self):
            url, parts = self.route()
            if parts == ["info"]:
                return self.reply(200, {"name": "Fake", "version": "0.3.73", "server_key": "00" * 32,
                                        "public_url": "http://127.0.0.1", "udp": [], "features": ["mods"],
                                        "limits": {"max_room_players": 64, "max_metadata_bytes": 1024,
                                                   "max_datagram": 1100, "max_mod_mb": 500,
                                                   "max_match_replay_kb": 20480}})
            if parts == ["games", GAME]:
                return self.reply(200, descriptor)
            if parts[:3] == ["games", GAME, "mods"]:
                rest = parts[3:]
                if not rest:
                    q = parse_qs(url.query)
                    category = q.get("category", [None])[0]
                    query = q.get("q", [""])[0].lower()
                    return self.reply(200, [summary(n, m) for n, m in sorted(mods.items())
                                            if (not category or m["category"] == category)
                                            and query in (n + m["title"]).lower()])
                if rest[0] not in mods:
                    return self.error(404, "not_found", "no such mod")
                m = mods[rest[0]]
                if len(rest) == 1:
                    return self.reply(200, {"summary": summary(rest[0], m), "license": "GPL-2.0-or-later",
                                            "homepage": None, "contains_code": False,
                                            "versions": [{"version": VERSION, "game_version": "*", "dependencies": [],
                                                          "sha256": m["sha256"], "size": len(m["zip"]),
                                                          "state": "approved", "yanked": False, "published": 0}]})
                if len(rest) == 3 and rest[1] == VERSION and rest[2] == "download":
                    return self.reply(200, m["zip"], "application/zip")
            if parts[:3] == ["games", GAME, "lockfiles"] and len(parts) == 4:
                if parts[3] in locks:
                    return self.reply(200, locks[parts[3]])
                return self.error(404, "not_found", "no such lockfile")
            self.error(404, "not_found", "not here: " + self.path)

        def do_POST(self):
            _url, parts = self.route()
            if parts == ["auth", "challenge"]:
                self.body()
                return self.reply(200, {"nonce": "fake-nonce", "expires_in": 60})
            if parts == ["auth", "login"]:
                self.body()
                return self.reply(200, {"token": "fake-token", "expires_in": 3600, "account": None, "roles": []})
            if parts == ["games", GAME, "mods", "resolve"]:
                req = self.body()
                names = [s.split()[0] for s in req.get("mods", [])]
                missing = [n for n in names if n not in mods]
                if missing:
                    return self.error(422, "unsatisfiable", "unknown mod " + missing[0])
                lock = lockfile(req.get("game_version", ""), names, mods)
                locks[lock["hash"]] = lock
                return self.reply(200, lock)
            if parts == ["games", GAME, "lockfiles"]:
                lock = self.body()
                locks[lock["hash"]] = lock
                return self.reply(200, lock)
            self.error(404, "not_found", "not here: " + self.path)

    return Handler


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=0)
    ap.add_argument("--descriptor", required=True, help="the game's descriptor as the server serves it (JSON)")
    ap.add_argument("mods", nargs="*")
    args = ap.parse_args()
    with open(args.descriptor) as f:
        descriptor = json.load(f)
    server = ThreadingHTTPServer(("127.0.0.1", args.port), make_handler(build_mods(args.mods), descriptor, {}))
    print("READY http://127.0.0.1:%d" % server.server_address[1], flush=True)
    server.serve_forever()


if __name__ == "__main__":
    main()
