#!/usr/bin/env python3
# Copyright 2026, Patrick Carey
# SPDX-License-Identifier: GPL-3.0-or-later
"""The licence notices of everything compiled into the glasses' programs.

    notices.py MONADO BUILD OUT PROGRAM...

MONADO is Monado's source, BUILD its ninja build folder, OUT the "glasses" folder; each PROGRAM is the file name of one
installed program. Writes OUT/licences: NOTICES.txt, the licence texts, and each bundled part's own licence file.

Nothing here is a list of parts kept by hand. ninja is asked which files went into each program: its sources, what
they were generated from, and every header a compiler read. Each file's licence is then taken, in this order, from its
own SPDX line, from a `.license` file beside it, or from Monado's own map of the files that have neither
(`.reuse/dep5`). A file whose licence cannot be named that way stops the build, and so does a licence whose text
cannot be found. So a newer Monado that compiles in something new either gets its notice by itself or fails here.

More is named than a linker may have kept; less never. What is not named, and why:
- headers of the system's shared libraries (libc, Vulkan, X11 and so on): they declare what those libraries have and
  are no part of the programs. Only the families in SYSTEM pass as such, and headers straight in an include folder.
  Eigen is all headers and is compiled in whole, so it is a part.
- shared libraries the programs are linked to. A static library of the system stops the build unless it is empty.
- tools that ran during the build.
"""
import fnmatch
import os
import re
import shutil
import subprocess
import sys

HEAD = 12000  # bytes of a file that are read for its notice

# System header families that only declare what a shared library has: the first folder under an include folder.
SYSTEM = {
    "c++", "linux", "asm", "asm-generic", "bits", "gnu", "sys", "arpa", "net", "netinet", "rpc",
    "vulkan", "vk_video", "X11", "xcb", "GL", "EGL", "GLES", "GLES2", "GLES3", "KHR", "libdrm", "drm", "libusb-1.0", "bsd",
}
INCLUDE = ("/usr/include/x86_64-linux-gnu/", "/usr/include/aarch64-linux-gnu/", "/usr/include/")
COMPILER = ("/usr/lib/gcc/", "/usr/lib/llvm", "/usr/lib/clang/")
LIBRARIES = ("/usr/lib/", "/lib/")
TOOLS = ("/usr/bin/", "/bin/")
PROTOCOLS = "/usr/share/wayland-protocols/"
COMMON_LICENSES = "/usr/share/common-licenses"
EIGEN_COPYRIGHT = "/usr/share/doc/libeigen3-dev/copyright"
EIGEN_SOURCE = "https://gitlab.com/libeigen/eigen"

TOOLCHAIN = """\
As in every program built with GCC for the GNU C library, the programs also hold small start-up and support parts of
both, and code from the headers of the C++ library: libgcc and libstdc++ (GPL-3.0-or-later with the GCC Runtime Library
Exception 3.1) and the C library's start files (LGPL-2.1-or-later, with its exception for these files). Both exceptions
allow this use without further conditions."""


def stop(why):
    sys.exit(f"notices: {why}\nnotices: nothing may ship without its notice, so the build stops here.")


def ninja(build, *args):
    done = subprocess.run(["ninja", "-C", build, *args], capture_output=True, text=True)
    if done.returncode != 0:
        stop(f"ninja {' '.join(args)} failed: {done.stderr.strip() or done.stdout.strip()}")
    return [line for line in done.stdout.splitlines() if not line.startswith("ninja: Entering directory")]


def headers_read(build):
    """object -> the files its compiler read, from ninja's log of dependencies"""
    read, now = {}, None
    for line in ninja(build, "-t", "deps"):
        if not line.strip():
            now = None
        elif not line.startswith(" "):
            now = line.split(": #deps", 1)[0]
            read[now] = []
        elif now is not None:
            read[now].append(line.strip())
    return read


def target_of(build, program):
    found = []
    for folder, _, files in os.walk(build):
        if program in files:
            found.append(os.path.relpath(os.path.join(folder, program), build))
    if len(found) != 1:
        stop(f"the program {program} is {len(found)} times in the build folder, not once: {sorted(found)}")
    return found[0]


def went_into(build, program, read):
    """every file ninja names for the program: inputs of each step on the way to it, and the headers read on the way"""
    files = set()
    for item in ninja(build, "-t", "inputs", target_of(build, program)):
        files.add(item.strip())
        files.update(read.get(item.strip(), ()))
    return {os.path.realpath(os.path.join(build, f)) for f in files if os.path.isfile(os.path.join(build, f))}


def head_of(path):
    with open(path, "rb") as f:
        return f.read(HEAD).decode("utf-8", "replace")


SPDX = re.compile(r"SPDX-License-Identifier:[ \t]*([^\n\r]*)")
COPYRIGHT = re.compile(r"(?:SPDX-FileCopyrightText:|Copyright)[ \t]*(?:\([cC]\)|©)?[ \t:]*([^\n\r]*)")


def tidy(text):
    return re.sub(r"\s+", " ", text.replace("*/", " ").replace("-->", " ")).strip(" \t*/#;.")


def copyright_in(head):
    return [tidy(c) for c in COPYRIGHT.findall(head) if re.search(r"\d{4}", c)]


def own_words(path):
    """(licence expression or None, copyright lines) as the file itself, or a .license file beside it, says"""
    for source in (path, path + ".license"):
        if not os.path.isfile(source):
            continue
        head = head_of(source)
        licences = [tidy(m) for m in SPDX.findall(head) if tidy(m)]
        if licences:
            return " AND ".join(dict.fromkeys(licences)), copyright_in(head)
    return None, []


class Map:
    """Monado's .reuse/dep5: what it says of files that carry no licence line themselves. The last stanza that matches wins."""

    def __init__(self, monado):
        self.stanzas = []
        path = os.path.join(monado, ".reuse", "dep5")
        if not os.path.isfile(path):
            return
        with open(path, encoding="utf-8") as f:
            blocks = re.split(r"\n\s*\n", f.read())
        for block in blocks:
            fields, key = {}, None
            for line in block.splitlines():
                if line[:1] in " \t" and key:
                    fields[key] += "\n" + line.strip()
                elif ":" in line:
                    key, value = line.split(":", 1)
                    fields[key] = value.strip()
            if "Files" in fields and "License" in fields:
                licence = re.sub(r"\s+and\s+", " AND ", fields["License"].splitlines()[0])
                self.stanzas.append((fields["Files"].split(), licence,
                                     [tidy(c) for c in fields.get("Copyright", "").splitlines() if c.strip()]))

    def of(self, relative):
        found = (None, [])
        for patterns, licence, copyright in self.stanzas:
            if any(fnmatch.fnmatchcase(relative, p) for p in patterns):
                found = (licence, copyright)
        return found


def inside(path, folder):
    return path == folder or path.startswith(folder.rstrip("/") + "/")


def is_object(path):
    return path.endswith((".o", ".obj", ".a", ".so")) or ".so." in os.path.basename(path)


def empty_archive(path):
    with open(path, "rb") as f:
        return f.read(64) == b"!<arch>\n"


def eigen_licence(path):
    head = head_of(path)
    if "Mozilla Public" in head:
        return "MPL-2.0"
    if "Lesser General Public" in head:
        return "LGPL-2.1-or-later"
    if "Redistribution and use in source and binary forms" in head:
        return "BSD-3-Clause"
    if "General Public License" in head:
        stop(f"Eigen's {path.split('/eigen3/', 1)[1]} is under a GPL and is compiled in")
    return "MPL-2.0"  # the short headers that only include others; Eigen as a whole is MPL-2.0


def main():
    if len(sys.argv) < 5:
        sys.exit(__doc__)
    monado, build, out = (os.path.realpath(a) for a in sys.argv[1:4])
    programs = sorted(sys.argv[4:])
    reuse = Map(monado)
    read = headers_read(build)
    if not read:
        stop("ninja's log of dependencies is empty: the programs have to be built with it first")

    parts, system, unnamed, counted = {}, set(), set(), {"made": set(), "own": set()}

    def part(name):
        return parts.setdefault(name, {"licences": set(), "copyright": set(), "files": set(), "own": set(), "programs": set()})

    eigen_version = None
    for program in programs:
        for path in sorted(went_into(build, program, read)):
            if inside(path, monado):
                relative = os.path.relpath(path, monado)
                bits = relative.split(os.sep)
                name = bits[2] if bits[:2] == ["src", "external"] and len(bits) > 3 else "Monado"
                licence, copyright = own_words(path)
                mapped, mapped_copyright = reuse.of(relative)
                licence, copyright = licence or mapped, copyright or mapped_copyright
                if not licence:
                    unnamed.add(relative)
                    continue
                if name == "Monado" and licence == "BSL-1.0":
                    counted["own"].add(relative)  # Monado's own licence, which ships beside this folder
                    continue
                p = part(name)
                root = os.path.join(monado, "src", "external", name) if name != "Monado" else None
                folder = os.path.dirname(path)
                while root and inside(folder, root):  # the part's own licence files, from the file's folder up to the part's
                    for entry in sorted(os.listdir(folder)):
                        if re.match(r"(?i)(licen[sc]e|copying|notice)", entry) and os.path.isfile(os.path.join(folder, entry)):
                            p["own"].add(os.path.join(folder, entry))
                    folder = os.path.dirname(folder)
            elif inside(path, build):
                if is_object(path) or os.access(path, os.X_OK):
                    continue  # what the build made on the way; its sources are in the list themselves
                licence, copyright = own_words(path)
                head = head_of(path)
                relative = "(made by the build) " + os.path.relpath(path, build)
                if not licence and "Generated by wayland-scanner" in head and "Permission is hereby granted, free of charge" in head:
                    p, licence, copyright = part("wayland-protocols (the code wayland-scanner makes from them)"), "MIT", copyright_in(head)
                elif not licence and COPYRIGHT.search(head):
                    unnamed.add(relative + ": it carries a notice that no rule here knows")
                    continue
                elif not licence or licence == "BSL-1.0":
                    counted["made"].add(relative)  # made by Monado's build from files that are in the list themselves
                    continue
                else:
                    p = part("Monado")
            elif "/eigen3/" in path and path.startswith(INCLUDE):
                p, licence, relative = part("Eigen"), eigen_licence(path), path.split("/eigen3/", 1)[1]
                copyright = copyright_in(head_of(path))
                if relative == "Eigen/src/Core/util/Macros.h":
                    with open(path, encoding="utf-8") as f:
                        macros = f.read()
                    eigen_version = ".".join(re.search(rf"#define EIGEN_{w}_VERSION (\d+)", macros).group(1) for w in ("WORLD", "MAJOR", "MINOR"))
            elif path.startswith(COMPILER):
                continue  # TOOLCHAIN says it
            elif path.startswith(INCLUDE):
                rest = next(path[len(root):] for root in INCLUDE if path.startswith(root))
                if "/" in rest and rest.split("/")[0] not in SYSTEM:
                    unnamed.add(f"{path}: a system header of a family not known here. Is it compiled in?")
                system.add(rest.split("/")[0] if "/" in rest else "the C library")
                continue
            elif path.startswith(PROTOCOLS) or path.startswith(TOOLS):
                continue  # what wayland-scanner makes from a protocol carries the protocol's notice and is named above
            elif path.startswith(LIBRARIES):
                if path.endswith(".a") and not empty_archive(path):
                    unnamed.add(f"{path}: a static library of the system is linked in")
                continue
            else:
                unnamed.add(f"{path}: outside Monado, its build and the system's folders")
                continue
            p["licences"].add(licence)
            p["copyright"].update(copyright)
            p["files"].add(relative)
            p["programs"].add(program)

    if unnamed:
        stop("no licence can be named for:\n  " + "\n  ".join(sorted(unnamed)))

    # Written beside its place and moved there when it is whole: a stop on the way leaves no half of it.
    final, folder = os.path.join(out, "licences"), os.path.join(out, "licences.unfinished")
    shutil.rmtree(final, ignore_errors=True)
    shutil.rmtree(folder, ignore_errors=True)
    os.makedirs(folder)
    try:
        write(folder, monado, programs, parts, system, counted, eigen_version)
    except BaseException:
        shutil.rmtree(folder, ignore_errors=True)
        raise
    os.rename(folder, final)
    print(f"notices: {len(parts)} parts, written to licences/ of the glasses folder")


def write(folder, monado, programs, parts, system, counted, eigen_version):

    texts = set()
    for p in parts.values():
        for expression in p["licences"]:
            texts.update(t for t in re.split(r"\s+(?:AND|OR|WITH)\s+|[()\s]+", expression) if t)
    for licence in sorted(texts):
        for source in (os.path.join(monado, "LICENSES", licence + ".txt"), os.path.join(COMMON_LICENSES, licence),
                       os.path.join(COMMON_LICENSES, re.sub(r"-or-later$|-only$", "", licence))):
            if os.path.isfile(source):
                shutil.copyfile(source, os.path.join(folder, licence + ".txt"))
                break
        else:
            stop(f"the text of the licence {licence} is neither in Monado's LICENSES folder nor in {COMMON_LICENSES}")

    lines = ["The glasses' programs in this folder (" + ", ".join(programs) + ") are built from Monado and the",
             "PenguinLens driver. Those two licences are MONADO-LICENSE and PENGUINLENS-LICENSE, one folder up. Compiled into",
             "the programs are also the parts below. The build writes this file from the files that were compiled, each",
             "named with the licence that its own header or Monado's licence map gives it. More may be named than a",
             "program kept. The licence texts are the .txt files beside this one.", ""]
    for name in sorted(parts, key=lambda n: (n != "Monado", n.lower())):
        p = parts[name]
        title = "Monado's own files under another licence than its Boost Software License" if name == "Monado" else name
        lines += [title, "=" * len(title), "In: " + ", ".join(sorted(p["programs"])), "Licence: " + "; ".join(sorted(p["licences"]))]
        for own in sorted(p["own"]):
            kept = name + "-" + os.path.relpath(own, os.path.join(monado, "src", "external", name)).replace(os.sep, "-")
            if not kept.lower().endswith(".txt"):
                kept += ".txt"
            shutil.copyfile(own, os.path.join(folder, kept))
            lines.append(f"Its own licence file: {kept}")
        if name == "Eigen":
            if not os.path.isfile(EIGEN_COPYRIGHT):
                stop(f"Eigen is compiled in and {EIGEN_COPYRIGHT} is not there to take its copyright notices from")
            if not eigen_version:
                stop("Eigen is compiled in and its Macros.h, which has its version, was not among the files")
            shutil.copyfile(EIGEN_COPYRIGHT, os.path.join(folder, "Eigen-copyright.txt"))
            lines += ["Its copyright notices, file by file: Eigen-copyright.txt",
                      f"Source: Eigen {eigen_version}, unchanged, from the build system's package. Its source code is at {EIGEN_SOURCE}"]
        if p["copyright"]:
            lines += ["Copyright:"] + ["  " + c for c in sorted(p["copyright"])]
        lines += [f"Files ({len(p['files'])}):"] + ["  " + f for f in sorted(p["files"])] + [""]
    lines += ["Not listed", "==========",
              f"{len(counted['own'])} files of Monado and the PenguinLens driver under the Boost Software License, and {len(counted['made'])} files that",
              "Monado's build makes from files named here or from those.", "",
              "The headers of the system's shared libraries (" + ", ".join(sorted(system)) + "):",
              "they declare what those libraries have and are no part of the programs.", "", TOOLCHAIN]
    with open(os.path.join(folder, "NOTICES.txt"), "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")


if __name__ == "__main__":
    main()
