#!/usr/bin/env python3
# Copyright (C) 2026 s25coop contributors
# SPDX-License-Identifier: GPL-2.0-or-later
"""Fetch Debian packages (with their library dependencies) and unpack them into a directory.

Used to build the aarch64 sysroot and the host cross tools for the PortMaster port without root:
  debfetch.py --suite bullseye --arch arm64 --cache DIR --dest SYSROOT pkg...
Dependencies are followed only for lib*/-dev packages (and those named on the command line); --no-deps
unpacks just the named packages. Downloads are checked against the index's SHA256 and cached in --cache.
"""
import argparse, hashlib, lzma, os, re, subprocess, sys, urllib.request

MIRRORS = ("https://deb.debian.org/debian", "https://archive.debian.org/debian")  # old suites move to the archive
SKIP = re.compile(r"^(libc-bin|libc-dev-bin|libc-l10n|locales|debconf.*|dpkg.*|perl.*|python.*|install-info|"
                  r"sensible-utils|lsb-base|gcc-\d+-base|libgcc-s1|libcrypt1|adduser|init-system-helpers|"
                  r"x11-common|libpam.*|libsystemd0|libudev1|libselinux1|libsemanage.*|libaudit.*)$")


def fetch(rel, path):
    """Download MIRROR/rel to path unless it is cached; tries each mirror in turn."""
    if not os.path.exists(path):
        tmp, err = path + ".part", None
        for mirror in MIRRORS:
            try:
                with urllib.request.urlopen(f"{mirror}/{rel}", timeout=60) as r, open(tmp, "wb") as f:
                    f.write(r.read())
                break
            except OSError as e:
                err = e
        else:
            sys.exit(f"debfetch: cannot download {rel}: {err}")
        os.rename(tmp, path)
    return path


def index(suite, arch, cache):
    pk = {}
    for comp in ("main",):
        path = fetch(f"dists/{suite}/{comp}/binary-{arch}/Packages.xz",
                     os.path.join(cache, f"Packages-{suite}-{comp}-{arch}.xz"))
        for stanza in lzma.open(path, "rt", encoding="utf-8").read().split("\n\n"):
            fields, key = {}, None
            for line in stanza.splitlines():
                if line[:1] in (" ", "\t"):
                    continue
                key, _, val = line.partition(":")
                fields[key] = val.strip()
            if "Package" in fields:
                pk.setdefault(fields["Package"], fields)
                for prov in fields.get("Provides", "").split(","):
                    name = prov.strip().split(" ")[0]
                    if name:
                        pk.setdefault("virtual:" + name, fields)
    return pk


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--suite", required=True)
    ap.add_argument("--arch", required=True)
    ap.add_argument("--cache", required=True)
    ap.add_argument("--dest", required=True)
    ap.add_argument("--no-deps", action="store_true")
    ap.add_argument("pkgs", nargs="+")
    a = ap.parse_args()
    cache = os.path.join(a.cache, f"{a.suite}-{a.arch}")
    os.makedirs(cache, exist_ok=True)
    pk = index(a.suite, a.arch, cache)
    todo, seen = list(a.pkgs), set()
    while todo:
        name = todo.pop()
        if name in seen:
            continue
        seen.add(name)
        st = pk.get(name) or pk.get("virtual:" + name)
        if not st:
            sys.exit(f"debfetch: no package {name} in {a.suite}/{a.arch}")
        seen.add(st["Package"])
        if a.no_deps:
            continue
        for dep in (st.get("Depends", "") + "," + st.get("Pre-Depends", "")).split(","):
            dep = dep.split("|")[0].strip().split(" ")[0].split(":")[0]
            if dep and not SKIP.match(dep) and (dep.startswith("lib") or dep.endswith("-dev")):
                todo.append(dep)
    names = sorted(n for n in seen if n in pk)
    os.makedirs(a.dest, exist_ok=True)
    for n in names:
        st = pk[n]
        deb = fetch(st["Filename"], os.path.join(cache, os.path.basename(st["Filename"])))
        if hashlib.sha256(open(deb, "rb").read()).hexdigest() != st["SHA256"]:
            os.remove(deb)
            sys.exit(f"debfetch: checksum mismatch for {n}")
        subprocess.run(["dpkg-deb", "-x", deb, a.dest], check=True)
    # Absolute symlinks (/usr/lib/x/libfoo.so -> /lib/x/libfoo.so.1) must point into the sysroot, not the host.
    for root, dirs, files in os.walk(a.dest):
        for f in dirs + files:
            p = os.path.join(root, f)
            if os.path.islink(p) and os.readlink(p).startswith("/"):
                target = os.path.join(a.dest, os.readlink(p).lstrip("/"))
                os.remove(p)
                os.symlink(os.path.relpath(target, root), p)
    print(f"debfetch: {len(names)} packages into {a.dest}")


if __name__ == "__main__":
    main()
