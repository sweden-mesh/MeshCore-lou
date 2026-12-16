#!/usr/bin/env python3
"""Fail the build on a large or unbounded stack frame in the fork's own code.

Reads every GCC `.su` file (from `-fstack-usage`) under a build directory. A frame belongs to the
fork when its source file's name is one of the files in scripts/fork-files.txt.

- A fork frame of LIMIT bytes or more fails (default 2048).
- A fork frame marked `dynamic` (a VLA or alloca) fails.
- An upstream frame of LIMIT bytes or more is listed, not failed: as "allowed" when
  scripts/stack-allowlist.txt names it with a reason, as "new" otherwise, so it is seen.
- An allowlist line without a reason is an error.

    PLATFORMIO_BUILD_FLAGS=-fstack-usage pio run -e Heltec_v3_repeater_observer_mqtt
    python3 scripts/check_stack_frames.py .pio/build/Heltec_v3_repeater_observer_mqtt

The check guards single frames only. The overflow on record was call depth (OTA's TLS work on the
loop task), which a chain check on the call graph covers, not this one.
"""
import argparse
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LIMIT = 2048


def fork_basenames(path):
    names = set()
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if line and not line.startswith("#"):
                names.add(os.path.basename(line))
    return names


def read_allowlist(path):
    """Lines: <file name> <TAB> <function name> <TAB> <reason>. Returns [(file, func)]; raises on a
    line with no reason."""
    entries = []
    if not os.path.exists(path):
        return entries
    with open(path, encoding="utf-8") as f:
        for n, line in enumerate(f, 1):
            line = line.rstrip("\n")
            if not line.strip() or line.startswith("#"):
                continue
            parts = line.split("\t")
            if len(parts) < 3 or not parts[2].strip():
                raise ValueError(f"{path}:{n}: an allowlist line needs file, function and a reason")
            entries.append((parts[0].strip(), parts[1].strip()))
    return entries


def parse_su_line(line):
    """'file.cpp:12:6:void f(int)<TAB>176<TAB>static' -> (file, function, bytes, qualifiers)."""
    where, size, qual = line.rstrip("\n").split("\t")
    file, _line, _col, func = where.split(":", 3)
    return os.path.basename(file), func, int(size), qual


def matches(func, name):
    """The allowlisted name is the function's name, without return type or parameters."""
    i = func.find(name)
    while i >= 0:
        before = func[i - 1] if i > 0 else " "
        after = func[i + len(name)] if i + len(name) < len(func) else "("
        if before in " *&:" and after == "(":
            return True
        i = func.find(name, i + 1)
    return False


def check(frames, fork, allow, limit=LIMIT):
    """frames: iterable of (file, func, bytes, qual). Returns (failures, allowed, new)."""
    failures, allowed, new = [], [], []
    for file, func, size, qual in frames:
        if file in fork:
            if size >= limit:
                failures.append(f"{size} B  {file}: {func}  (limit {limit})")
            elif "dynamic" in qual:
                failures.append(f"dynamic  {file}: {func}")
        elif size >= limit:
            row = f"{size} B  {file}: {func}"
            if any(file == a_file and matches(func, a_func) for a_file, a_func in allow):
                allowed.append(row)
            else:
                new.append(row)
    return failures, allowed, new


def read_build(build_dir):
    for dirpath, _dirs, files in os.walk(build_dir):
        for name in files:
            if name.endswith(".su"):
                with open(os.path.join(dirpath, name), encoding="utf-8", errors="replace") as f:
                    for line in f:
                        if line.strip():
                            yield parse_su_line(line)


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("build_dir")
    p.add_argument("--limit", type=int, default=LIMIT)
    p.add_argument("--fork-files", default=os.path.join(ROOT, "scripts", "fork-files.txt"))
    p.add_argument("--allowlist", default=os.path.join(ROOT, "scripts", "stack-allowlist.txt"))
    a = p.parse_args(argv)
    frames = list(read_build(a.build_dir))
    if not frames:
        print(f"no .su files under {a.build_dir}: build with -fstack-usage first", file=sys.stderr)
        return 2
    try:
        allow = read_allowlist(a.allowlist)
    except ValueError as e:
        print(e, file=sys.stderr)
        return 2
    failures, allowed, new = check(frames, fork_basenames(a.fork_files), allow, a.limit)
    print(f"{len(frames)} frames read, limit {a.limit} B")
    for title, rows in (("upstream, allowed", allowed), ("upstream, new (add to the allowlist)", new),
                        ("FAIL, fork code", failures)):
        if rows:
            print(f"{title}:")
            for r in rows:
                print("  " + r)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
