#!/usr/bin/env python3
"""The deepest stack a task can reach, from GCC's call graph (`-fcallgraph-info=su`, GCC 10+).

Reads every `.ci` file under a build directory, sums the frames along the deepest path from
each entry function, and fails when one passes PERCENT of its task's stack.

    PLATFORMIO_BUILD_FLAGS="-fstack-usage -fcallgraph-info=su" pio run -e RAK_4631_repeater
    python3 scripts/check_stack_chain.py .pio/build/RAK_4631_repeater --entry loop=8192 \
        --entry 'loop+mesh::Mesh::onRecvPacket+MyMesh::onAnonDataRecv=8192'

An entry joined with `+` is a chain stated by hand, the way to step over a virtual call the
graph cannot follow (the mesh receive path is one). Each part but the last counts the deepest
path from it to the next part when the graph reaches it, else only its own frame (name the
function that makes the virtual call); the last part counts its deepest path.
A name is a symbol as GCC writes it, or the qualified function name (`MyMesh::onAnonDataRecv`).

Limits of the figure, printed with it rather than hidden:
- calls through a pointer or a virtual function are not in the graph (GCC writes them as
  `__indirect_call`), so the real depth can be larger; each path that makes one is counted;
- precompiled code (the framework, libc) has no frame size and counts as 0;
- recursion is cut at the first repeat and named.
So the figure is a floor, not a bound. The ESP32 loop task (xtensa GCC 8.4) cannot be read
this way; a target with the same fork code stands in for it.
"""
import argparse
import os
import re
import sys

NODE = re.compile(r'^node: \{ title: "([^"]+)" label: "((?:[^"\\]|\\.)*)"')
EDGE = re.compile(r'^edge: \{ sourcename: "([^"]+)" targetname: "([^"]+)"')
SIZE = re.compile(r'\\n(\d+) bytes \(([^)]*)\)')
PERCENT = 75


def read_graph(lines_by_file):
    """-> (frames {title: bytes}, labels {title: name}, edges {title: set(targets)}, dynamic set)."""
    frames, labels, edges, dynamic = {}, {}, {}, set()
    for lines in lines_by_file:
        for line in lines:
            m = NODE.match(line)
            if m:
                title, label = m.groups()
                labels.setdefault(title, label.split("\\n")[0])
                s = SIZE.search(label)
                if s:
                    frames[title] = max(frames.get(title, 0), int(s.group(1)))
                    if "dynamic" in s.group(2):
                        dynamic.add(title)
                continue
            m = EDGE.match(line)
            if m:
                edges.setdefault(m.group(1), set()).add(m.group(2))
    return frames, labels, edges, dynamic


def deepest(entry, frames, edges):
    """-> (bytes, path, recursive set, indirect: whether the path makes an indirect call)."""
    memo, recursive = {}, set()

    def walk(node, stack):
        if node in memo:
            return memo[node]
        if node in stack:
            recursive.add(node)
            return (0, [], False)
        stack.add(node)
        best = (0, [], False)
        indirect_here = False
        for t in sorted(edges.get(node, ())):
            if t == "__indirect_call":
                indirect_here = True
                continue
            r = walk(t, stack)
            if r[0] > best[0]:
                best = r
        stack.discard(node)
        out = (frames.get(node, 0) + best[0], [node] + best[1], indirect_here or best[2])
        memo[node] = out
        return out

    sys.setrecursionlimit(100000)
    total, path, indirect = walk(entry, set())
    return total, path, recursive, indirect


def path_to(src, dst, frames, edges):
    """The largest stack from src down to (not including) dst, or None if dst is not reached."""
    memo = {}

    def walk(node, stack):
        if node == dst:
            return (0, [])
        if node in memo:
            return memo[node]
        if node in stack:
            return None
        stack.add(node)
        best = None
        for t in edges.get(node, ()):
            r = walk(t, stack)
            if r is not None and (best is None or r[0] > best[0]):
                best = r
        stack.discard(node)
        out = None if best is None else (frames.get(node, 0) + best[0], [node] + best[1])
        memo[node] = out
        return out

    return walk(src, set())


def resolve(name, frames, labels, edges):
    """A symbol, or a qualified name matched against the labels; None when absent or ambiguous."""
    if name in frames or name in edges:
        return name
    hits = [t for t, l in labels.items() if re.search(r"(^|[ *&])" + re.escape(name) + r"\(", l)]
    return hits[0] if len(hits) == 1 else None


def read_build(build_dir):
    for dirpath, _dirs, files in os.walk(build_dir):
        for name in files:
            if name.endswith(".ci"):
                with open(os.path.join(dirpath, name), encoding="utf-8", errors="replace") as f:
                    yield f.readlines()


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("build_dir")
    p.add_argument("--entry", action="append", required=True,
                   help="<function>=<task stack bytes>, e.g. loop=8192; repeat for each task")
    p.add_argument("--percent", type=int, default=PERCENT)
    a = p.parse_args(argv)
    frames, labels, edges, _dyn = read_graph(read_build(a.build_dir))
    if not frames:
        print(f"no .ci files under {a.build_dir}: build with -fcallgraph-info=su first", file=sys.stderr)
        return 2
    failed = False
    for spec in a.entry:
        names, _, size = spec.rpartition("=")
        stack = int(size)
        total, path, recursive, indirect = 0, [], set(), False
        titles = []
        for name in names.split("+"):
            title = resolve(name, frames, labels, edges)
            if title is None:
                print(f"entry {name} is not in the call graph, or names more than one function", file=sys.stderr)
                return 2
            titles.append(title)
        for here, nxt in zip(titles, titles[1:]):
            r = path_to(here, nxt, frames, edges) or (frames.get(here, 0), [here])
            total, path = total + r[0], path + r[1]
        t, pa, recursive, indirect = deepest(titles[-1], frames, edges)
        total, path = total + t, path + pa
        indirect = indirect or len(titles) > 1
        limit = stack * a.percent // 100
        verdict = "FAIL" if total > limit else "ok"
        failed |= total > limit
        print(f"{verdict}  {names}: {total} B of {stack} B (limit {limit} B, {a.percent} %)"
              f"{'; makes indirect calls, so a floor' if indirect else ''}")
        for t in path:
            print(f"    {frames.get(t, 0):5d}  {labels.get(t, t)}")
        if recursive:
            print("    recursion cut at: " + ", ".join(sorted(labels.get(r, r) for r in recursive)))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
