#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 SECURE CODE METADYNAMICS SL
#
# Tests for plumacode-agent (phase 7), with nothing but Python 3, so they run as they are on
# every server system the agent supports (Linux, macOS, FreeBSD). The protocol is described in
# src/shared/Protocol.h.
#
#   test_agent.py PATH-TO-AGENT

import os
import queue
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time

HELLO, STAT, LIST_DIRECTORY, LIST_FILES, READ_FILE, WRITE_FILE, CREATE_FILE = 1, 2, 3, 4, 5, 6, 7
WATCH, UNWATCH, FIND_IN_FILES, CANCEL, QUIT, READ_RANGE, REMOVE_FILE, RUN_GIT = 8, 9, 10, 11, 12, 13, 14, 15
MAKE_FOLDER, RENAME, REMOVE_TREE, COPY_TREE = 16, 17, 18, 19
OPEN_TERMINAL, TERMINAL_INPUT, TERMINAL_RESIZE, TERMINAL_STATE = 20, 21, 22, 23
TERMINAL_STATE_REPLY = 0x8D
HELLO_REPLY, STAT_REPLY, ENTRIES, PATHS, DATA, DONE, HITS, SEARCH_DONE, ERROR, EVENT, OUTPUT, EXITED = range(0x81, 0x8D)
NOT_FOUND, EXISTS, CONFLICT, INVALID = 1, 2, 7, 8
FILE_CHANGED, FOLDER_CHANGED = 0, 1


def s(b):
    if isinstance(b, str):
        b = b.encode()
    return struct.pack("<I", len(b)) + b


def stat_bytes(kind, size, modified):
    return struct.pack("<BQq", kind, size, modified)


def filter_bytes(folders=(), files=(), gitignore=True):
    out = struct.pack("<I", len(folders)) + b"".join(s(p) for p in folders)
    out += struct.pack("<I", len(files)) + b"".join(s(p) for p in files)
    return out + bytes([gitignore])


class Payload:
    def __init__(self, data):
        self.data = data
        self.at = 0

    def take(self, fmt):
        v = struct.unpack_from(fmt, self.data, self.at)
        self.at += struct.calcsize(fmt)
        return v[0] if len(v) == 1 else v

    def str(self):
        n = self.take("<I")
        v = self.data[self.at:self.at + n]
        self.at += n
        return v


class Agent:
    def __init__(self, path, *args):
        # TM-05: the shell a terminal runs, without the user's start-up files.
        env = dict(os.environ, SHELL="/bin/sh")
        self.p = subprocess.Popen([path, *args], stdin=subprocess.PIPE, stdout=subprocess.PIPE, env=env)
        self.id = 0
        self.replies = {}
        self.events = queue.Queue()
        self.lock = threading.Lock()
        self.reader = threading.Thread(target=self.read_loop, daemon=True)
        self.reader.start()

    def read_loop(self):
        while True:
            header = self.p.stdout.read(4)
            if len(header) < 4:
                return
            body = self.p.stdout.read(struct.unpack("<I", header)[0])
            fid, t, payload = struct.unpack("<I", body[:4])[0], body[4], body[5:]
            if t == EVENT:
                kind, path = payload[0], Payload(payload[1:]).str().decode()
                self.events.put((kind, path))
            else:
                self.queue(fid).put((t, payload))

    def queue(self, fid):
        with self.lock:
            return self.replies.setdefault(fid, queue.Queue())

    def send(self, type_, payload=b""):
        self.id += 1
        self.p.stdin.write(struct.pack("<IIB", 5 + len(payload), self.id, type_) + payload)
        self.p.stdin.flush()
        return self.id

    # A request's replies up to its last one: StatReply for Stat, HelloReply for Hello, else
    # Done, SearchDone, Exited or Error (ReadFile and WriteFile send a StatReply before it).
    def collect(self, rid, type_, timeout=30):
        last = {STAT: STAT_REPLY, HELLO: HELLO_REPLY, TERMINAL_STATE: TERMINAL_STATE_REPLY}.get(type_, DONE)
        frames = []
        while True:
            t, p = self.queue(rid).get(timeout=timeout)
            frames.append((t, p))
            if t in (last, SEARCH_DONE, EXITED, ERROR):
                return frames

    def request(self, type_, payload=b"", timeout=30):
        return self.collect(self.send(type_, payload), type_, timeout)

    def wait_event(self, kind, path, timeout=5):
        deadline = time.time() + timeout
        while time.time() < deadline:
            try:
                k, p = self.events.get(timeout=deadline - time.time())
            except queue.Empty:
                break
            if (k, p) == (kind, path):
                return True
        return False

    def drain_events(self, settle=0.4):
        time.sleep(settle)
        seen = []
        while not self.events.empty():
            seen.append(self.events.get())
        return seen


def check(cond, what):
    if not cond:
        raise SystemExit(f"FAIL: {what}")
    print(f"ok    {what}")


def error_code(frames):
    t, p = frames[-1]
    return struct.unpack_from("<I", p)[0] if t == ERROR else None


def write(path, data, mode=None):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb" if isinstance(data, bytes) else "w") as fh:
        fh.write(data)
    if mode is not None:
        os.chmod(path, mode)


def main():
    exe = os.path.abspath(sys.argv[1])
    agent = Agent(exe)
    with tempfile.TemporaryDirectory() as tmp:
        root = os.path.realpath(tmp)
        test_hello(agent)
        test_stat_and_list(agent, root)
        test_list_files(agent, root)
        test_read_write(agent, root)
        test_read_range(agent, root)
        test_watch(agent, root)
        test_find(agent, root)
        test_remove(agent, root)
        test_tree_operations(agent, root)
        if shutil.which("git"):
            test_git(agent, root)
        else:
            print("skip  git: not installed")
        test_terminal(agent, root)
        test_errors(agent)
        agent.send(QUIT)
        check(agent.p.wait(timeout=5) == 0, "quit")
    test_install(exe)
    print("PASSED")


def test_hello(agent):
    t, p = agent.queue(0).get(timeout=10)  # said at once, without being asked
    r = Payload(p)
    protocol, version, system, machine, home = r.take("<I"), r.str(), r.str(), r.str(), r.str()
    check(t == HELLO_REPLY and protocol == 6 and home, f"hello: {version.decode()} on {system.decode()} {machine.decode()}")
    [(t, _)] = agent.request(HELLO)
    check(t == HELLO_REPLY, "hello on request too")


def test_stat_and_list(agent, root):
    write(f"{root}/a/f.txt", "1234567")
    os.makedirs(f"{root}/a/sub")
    os.symlink("sub", f"{root}/a/link-to-sub")
    os.symlink("missing", f"{root}/a/dangling")
    [(t, p)] = agent.request(STAT, s(f"{root}/a/f.txt"))
    kind, size, modified = struct.unpack("<BQq", p)
    check(t == STAT_REPLY and kind == 0 and size == 7 and modified > 0, "stat a file")
    [(t, p)] = agent.request(STAT, s(f"{root}/a"))
    check(p[0] == 1, "stat a folder")
    frames = agent.request(STAT, s(f"{root}/nope"))
    check(error_code(frames) == NOT_FOUND, "stat a missing path: NotFound")

    frames = agent.request(LIST_DIRECTORY, s(f"{root}/a"))
    entries = {}
    for t, p in frames:
        if t == ENTRIES:
            r = Payload(p)
            for _ in range(r.take("<I")):
                name = r.str().decode()
                entries[name] = r.take("<B")
    check(frames[-1][0] == DONE, "list a folder")
    check(entries == {"f.txt": 0, "sub": 1, "link-to-sub": 1, "dangling": 0},
          "a link counts as its target, a dangling one as a file")
    check(error_code(agent.request(LIST_DIRECTORY, s(f"{root}/a/f.txt"))) is not None, "listing a file is an error")


def list_files(agent, root, **kw):
    frames = agent.request(LIST_FILES, s(root) + filter_bytes(**kw))
    out = []
    for t, p in frames:
        if t == PATHS:
            r = Payload(p)
            out += [r.str().decode() for _ in range(r.take("<I"))]
    return frames[-1][0], out


def test_list_files(agent, root):
    base = f"{root}/project"
    for path in ["README.md", "b.txt", "A.txt", "debug.log", "src/main.cpp", "src/main.o", "src/util/str.h",
                 "docs/guide.md", ".git/HEAD", "node_modules/x/index.js", "build/out.bin"]:
        write(f"{base}/{path}", "x\n")
    write(f"{base}/.gitignore", "*.log\nbuild/\n")
    t, files = list_files(agent, base, folders=[".git", "node_modules"], files=["*.o"])
    check(t == DONE and files == [".gitignore", "A.txt", "b.txt", "README.md", "docs/guide.md", "src/main.cpp",
                                  "src/util/str.h"], "list the files of a folder, as the index does")
    t, files = list_files(agent, base, gitignore=False)
    check("debug.log" in files and "build/out.bin" in files and ".git/HEAD" in files, "without .gitignore and excludes")
    check(error_code(agent.request(LIST_FILES, s(f"{root}/nope") + filter_bytes())) == NOT_FOUND,
          "listing a missing folder: NotFound")


def test_read_write(agent, root):
    path = f"{root}/rw/script.sh"
    write(path, "old", mode=0o751)
    data = bytes(range(256)) * 4096  # 1 MiB, every byte value
    frames = agent.request(READ_FILE, s(path))
    before = struct.unpack("<BQq", frames[0][1])
    check(frames[0][0] == STAT_REPLY and before[1] == 3, "read: the stat comes first")

    # A stale stat: the server's file changed since it was read.
    frames = agent.request(WRITE_FILE, s(path) + b"\x01" + stat_bytes(0, 3, before[2] - 1) + data)
    check(error_code(frames) == CONFLICT, "write over a file that changed: Conflict")
    check(open(path, "rb").read() == b"old", "and the file is untouched")
    frames = agent.request(WRITE_FILE, s(path) + b"\x01" + stat_bytes(*before) + data)
    after = struct.unpack("<BQq", frames[0][1])
    check(frames[-1][0] == DONE and after[1] == len(data), "write 1 MiB with the right stat")
    check(open(path, "rb").read() == data, "written bytes are exact")
    check(os.stat(path).st_mode & 0o7777 == 0o751, "write keeps the permissions")
    check(not [n for n in os.listdir(os.path.dirname(path)) if "plumacode" in n], "no temporary file left")

    frames = agent.request(READ_FILE, s(path))
    body = b"".join(p for t, p in frames if t == DATA)
    check(frames[-1][0] == DONE and body == data, f"read 1 MiB back in {len(frames) - 2} chunks")

    # QA-02: a read can be cancelled (a tab closed while its file comes): it stops, with an
    # Error, long before the end of a large file.
    big = f"{root}/rw/big.bin"
    with open(big, "wb") as f:
        f.truncate(1 << 30)  # 1 GiB, sparse
    rid = agent.send(READ_FILE, s(big))
    agent.send(CANCEL, struct.pack("<I", rid))
    frames = agent.collect(rid, READ_FILE, timeout=60)
    got = sum(len(p) for t, p in frames if t == DATA)
    check(frames[-1][0] == ERROR and b"cancelled" in frames[-1][1] and got < (1 << 30),
          f"a cancelled read stops: {got >> 20} MiB of 1024")
    os.remove(big)
    check(agent.request(STAT, s(path))[-1][0] == STAT_REPLY, "and the agent goes on")

    # A new file gets the default permissions; a link is written through.
    new = f"{root}/rw/new.txt"
    frames = agent.request(WRITE_FILE, s(new) + b"\x00" + stat_bytes(0, 0, 0) + b"hello")
    umask = os.umask(0)
    os.umask(umask)
    check(frames[-1][0] == DONE and os.stat(new).st_mode & 0o777 == 0o666 & ~umask, "a new file: 0666 less the umask")
    os.symlink("new.txt", f"{root}/rw/link.txt")
    agent.request(WRITE_FILE, s(f"{root}/rw/link.txt") + b"\x00" + stat_bytes(0, 0, 0) + b"through")
    check(os.path.islink(f"{root}/rw/link.txt") and open(new).read() == "through", "a link is kept, its target written")
    check(error_code(agent.request(WRITE_FILE, s(f"{root}/no/dir/f") + b"\x00" + stat_bytes(0, 0, 0)))
          == NOT_FOUND, "writing into a missing folder: NotFound")

    check(agent.request(CREATE_FILE, s(f"{root}/rw/created.txt"))[-1][0] == DONE, "create a file")
    check(error_code(agent.request(CREATE_FILE, s(f"{root}/rw/created.txt"))) == EXISTS, "create it again: Exists")


def test_read_range(agent, root):
    path = f"{root}/range/data.bin"
    data = bytes(range(256)) * 4096  # 1 MiB
    write(path, data)

    def read(offset, length):
        frames = agent.request(READ_RANGE, s(path) + struct.pack("<QQ", offset, length))
        return frames, b"".join(p for t, p in frames if t == DATA)

    frames, body = read(1000, 70000)
    stat = struct.unpack("<BQq", frames[0][1])
    check(frames[0][0] == STAT_REPLY and stat[1] == len(data), "range: the whole file's stat comes first")
    check(frames[-1][0] == DONE and body == data[1000:71000], "range: the bytes asked for")
    frames, body = read(len(data) - 10, 100)
    check(frames[-1][0] == DONE and body == data[-10:], "range: fewer at the end")
    frames, body = read(len(data) + 5, 10)
    check(frames[-1][0] == DONE and body == b"", "range: nothing past the end")
    frames, _ = read(0, (64 << 20) + 1)
    check(error_code(frames) == INVALID, "range: longer than the limit is refused")
    frames, _ = read(0, 2 ** 63 + 5)
    check(error_code(frames) == INVALID, "range: absurd lengths are refused")
    frames = agent.request(READ_RANGE, s(path) + struct.pack("<Q", 5))
    check(error_code(frames) == INVALID, "range: a short request is refused")
    check(error_code(agent.request(READ_RANGE, s(f"{root}/range/none") + struct.pack("<QQ", 0, 1))) == NOT_FOUND,
          "range: a missing file")


def test_watch(agent, root):
    d = f"{root}/w"
    f = f"{d}/doc.txt"
    write(f, "1")
    agent.drain_events()
    check(agent.request(WATCH, bytes([FOLDER_CHANGED]) + s(d))[-1][0] == DONE, "watch a folder")
    check(agent.request(WATCH, bytes([FILE_CHANGED]) + s(f))[-1][0] == DONE, "watch a file")
    write(f"{d}/new.txt", "x")
    check(agent.wait_event(FOLDER_CHANGED, d), "a new entry: the folder changed")
    with open(f, "a") as fh:
        fh.write("2")
    check(agent.wait_event(FILE_CHANGED, f), "an append: the file changed")
    # An atomic save, as editors do it: a new file renamed over the old one.
    write(f"{d}/.doc.tmp", "3")
    os.rename(f"{d}/.doc.tmp", f)
    check(agent.wait_event(FILE_CHANGED, f), "an atomic save: the file changed")
    time.sleep(0.2)
    with open(f, "a") as fh:  # still watched after the replacement
        fh.write("4")
    check(agent.wait_event(FILE_CHANGED, f, timeout=5), "a later write to the new file: changed again")
    os.remove(f)
    check(agent.wait_event(FILE_CHANGED, f), "deleted: the file changed")
    write(f, "back")
    check(agent.wait_event(FILE_CHANGED, f, timeout=5), "created again: the file changed")
    # Many changes at once: one event per path once they settle.
    agent.drain_events()
    for i in range(50):
        with open(f, "a") as fh:
            fh.write(str(i))
    seen = agent.drain_events(settle=1.2)
    check(seen.count((FILE_CHANGED, f)) <= 3, f"50 writes: {seen.count((FILE_CHANGED, f))} event(s)")
    # What the system cannot watch yet (its folder does not exist) is polled until it can.
    later = f"{root}/w-later/doc.txt"
    agent.request(WATCH, bytes([FILE_CHANGED]) + s(later))
    write(later, "made")
    check(agent.wait_event(FILE_CHANGED, later, timeout=5), "a file in a folder made later: changed")
    time.sleep(1.5)  # watched by the system now
    with open(later, "a") as fh:
        fh.write("more")
    check(agent.wait_event(FILE_CHANGED, later, timeout=5), "and then written: changed again")
    agent.request(UNWATCH, bytes([FILE_CHANGED]) + s(later))
    agent.request(UNWATCH, bytes([FOLDER_CHANGED]) + s(d))
    agent.request(UNWATCH, bytes([FILE_CHANGED]) + s(f))
    agent.drain_events()
    write(f"{d}/other.txt", "x")
    with open(f, "a") as fh:
        fh.write("5")
    check(agent.drain_events(settle=1.5) == [], "unwatched: no more events")


def find(agent, root, pattern, regex=False, case=False, word=False, where="", max_size=50 << 20, max_matches=10000,
         **kw):
    payload = s(root) + filter_bytes(**kw) + s(pattern) + bytes([regex, case, word]) + s(where)
    payload += struct.pack("<QI", max_size, max_matches)
    frames = agent.request(FIND_IN_FILES, payload)
    hits = []
    for t, p in frames:
        if t == HITS:
            r = Payload(p)
            order, path, n = r.take("<I"), r.str().decode(), r.take("<I")
            for _ in range(n):
                line, column, length, cut = r.take("<I"), r.take("<I"), r.take("<I"), r.take("<I")
                text, more = r.str(), r.take("<B")
                hits.append((order, path, line, column, length, cut, text, more))
    hits.sort()
    t, p = frames[-1]
    searched, matches, complete = struct.unpack("<IIB", p) if t == SEARCH_DONE else (0, 0, 0)
    return t, hits, searched, matches, complete


def test_find(agent, root):
    base = f"{root}/find"
    write(f"{base}/a.cpp", "int main() {\n    return value_1 + Value_2;\n}\n")
    write(f"{base}/b.txt", "no match here\nvalue_3\r\n")
    write(f"{base}/sub/c.cpp", "café value_4\n" + "x" * 500 + "value_5" + "y" * 500 + "\n")
    write(f"{base}/bin.dat", b"value_6\x00\x00binary")
    write(f"{base}/ignored.log", "value_7\n")
    write(f"{base}/.gitignore", "*.log\n")
    t, hits, searched, matches, complete = find(agent, base, "value_\\d", regex=True, case=True)
    found = [(h[1], h[2], h[3]) for h in hits]
    check(t == SEARCH_DONE and complete == 1, "find in files")
    check(found == [("a.cpp", 2, 11), ("b.txt", 2, 0), ("sub/c.cpp", 1, 6), ("sub/c.cpp", 2, 500)],
          "matches: file, line and byte column (binary and ignored files skipped)")
    check(matches == 4 and searched == 4, f"counted: {matches} matches in {searched} files")
    long_hit = hits[-1]
    check(long_hit[5] == 440 and long_hit[6].startswith(b"x") and long_hit[6].endswith(b"y") and len(long_hit[6]) < 300
          and long_hit[7] == 1, "a long line is cut around the match")
    check(hits[0][6] == b"    return value_1 + Value_2;" and hits[0][7] == 0, "the line comes as it is")
    _, hits, *_ = find(agent, base, "value_", case=False)
    check(len(hits) == 5, "any case: Value_2 too")
    _, hits, *_ = find(agent, base, "value", word=True)
    check(hits == [], "whole word: value_ is not the word value")
    _, hits, *_ = find(agent, base, "value", where="*.cpp,-sub/")
    check({h[1] for h in hits} == {"a.cpp"}, "where: *.cpp without sub/")
    _, hits, _, matches, complete = find(agent, base, "value", max_matches=2)
    check(len(hits) == 2 and matches == 2 and complete == 0, f"stops at the limit, incomplete: {len(hits)} hits")
    t, *_ = find(agent, base, "(unclosed", regex=True)
    check(t == ERROR, "an invalid regular expression is an error")

    # A long search can be cancelled, even inside a file, and quick requests are answered
    # meanwhile. (The pattern backtracks a lot on every line: seconds per file.)
    big = f"{root}/big"
    for i in range(40):
        write(f"{big}/f{i}.txt", "line of text without the word\n" * 200)
    payload = s(big) + filter_bytes() + s("(?:\\w+\\s*)+\\d$") + bytes([1, 0, 0]) + s("")
    rid = agent.send(FIND_IN_FILES, payload + struct.pack("<QI", 50 << 20, 10000))
    time.sleep(0.3)
    start = time.time()
    [(t, _)] = agent.request(STAT, s(big))
    check(t == STAT_REPLY and time.time() - start < 1, f"a stat during a search: {1000 * (time.time() - start):.0f} ms")
    start = time.time()
    agent.send(CANCEL, struct.pack("<I", rid))
    frames = agent.collect(rid, FIND_IN_FILES)
    t, p = frames[-1]
    check(t == SEARCH_DONE and struct.unpack("<IIB", p)[2] == 0 and time.time() - start < 2,
          f"a cancelled search ends at once, incomplete: {1000 * (time.time() - start):.0f} ms")


def test_remove(agent, root):
    write(f"{root}/gone.txt", "x")
    check(agent.request(REMOVE_FILE, s(f"{root}/gone.txt"))[-1][0] == DONE and not os.path.exists(f"{root}/gone.txt"),
          "remove: a file")
    check(error_code(agent.request(REMOVE_FILE, s(f"{root}/gone.txt"))) == NOT_FOUND, "remove: one that is not there")
    os.makedirs(f"{root}/keep", exist_ok=True)
    check(error_code(agent.request(REMOVE_FILE, s(f"{root}/keep"))) is not None and os.path.isdir(f"{root}/keep"),
          "remove: never a folder")


def test_tree_operations(agent, root):
    # FT-01: the file tree's New Folder, Rename and Delete.
    base = f"{root}/tree"
    check(agent.request(MAKE_FOLDER, s(base))[-1][0] == DONE and os.path.isdir(base), "make folder")
    check(error_code(agent.request(MAKE_FOLDER, s(base))) == EXISTS, "make folder: one that is there")
    write(f"{base}/a.txt", "a")
    write(f"{base}/b.txt", "b")
    check(agent.request(RENAME, s(f"{base}/a.txt") + s(f"{base}/c.txt"))[-1][0] == DONE
          and os.path.exists(f"{base}/c.txt") and not os.path.exists(f"{base}/a.txt"), "rename")
    check(error_code(agent.request(RENAME, s(f"{base}/c.txt") + s(f"{base}/b.txt"))) == EXISTS
          and open(f"{base}/b.txt").read() == "b", "rename: never over another")
    os.makedirs(f"{root}/outside", exist_ok=True)
    write(f"{root}/outside/kept.txt", "k")
    write(f"{base}/deep/er/x.txt", "x")
    os.symlink(f"{root}/outside", f"{base}/link")
    check(agent.request(REMOVE_TREE, s(base))[-1][0] == DONE and not os.path.exists(base)
          and os.path.exists(f"{root}/outside/kept.txt"), "remove tree: all of it, links not followed")
    check(error_code(agent.request(REMOVE_TREE, s(base))) == NOT_FOUND, "remove tree: one that is not there")
    check(error_code(agent.request(REMOVE_TREE, s("/"))) is not None, "remove tree: never /")
    # FT-02: Duplicate, and Option-drag: a copy, never over another, links as links.
    write(f"{base}/sub/one.txt", "one")
    os.chmod(f"{base}/sub/one.txt", 0o750)
    os.symlink("one.txt", f"{base}/sub/link")
    check(agent.request(COPY_TREE, s(f"{base}/sub") + s(f"{base}/copy"))[-1][0] == DONE
          and open(f"{base}/copy/one.txt").read() == "one"
          and os.stat(f"{base}/copy/one.txt").st_mode & 0o777 == 0o750
          and os.readlink(f"{base}/copy/link") == "one.txt", "copy tree")
    check(error_code(agent.request(COPY_TREE, s(f"{base}/sub/one.txt") + s(f"{base}/copy/one.txt"))) == EXISTS
          and open(f"{base}/copy/one.txt").read() == "one", "copy tree: never over another")
    check(error_code(agent.request(COPY_TREE, s(f"{base}/sub") + s(f"{base}/sub/in"))) is not None
          and not os.path.exists(f"{base}/sub/in"), "copy tree: not into itself")
    check(error_code(agent.request(COPY_TREE, s(f"{base}/none") + s(f"{base}/other"))) == NOT_FOUND
          and not os.path.exists(f"{base}/other"), "copy tree: one that is not there")
    shutil.rmtree(base)


def run_git(agent, folder, args, env=None, data=b"", timeout=30):
    env = env or {}
    payload = s(folder) + struct.pack("<I", len(args)) + b"".join(s(a) for a in args)
    payload += struct.pack("<I", len(env)) + b"".join(s(k) + s(v) for k, v in env.items()) + s(data)
    rid = agent.send(RUN_GIT, payload)
    return rid, agent.collect(rid, RUN_GIT, timeout)


def git_result(frames):
    out, err = b"", b""
    for t, p in frames:
        if t == OUTPUT:
            r = Payload(p)
            stream, data = r.take("<B"), r.str()
            if stream == 1:
                out += data
            else:
                err += data
    t, p = frames[-1]
    if t != EXITED:
        return None, None, out, err
    started, code = struct.unpack("<Bi", p)
    return started, code, out, err


# GT-44: the server's git, in a folder, with variables and an input.
def test_git(agent, root):
    repo = f"{root}/repo"
    os.makedirs(repo)
    started, code, out, err = git_result(run_git(agent, repo, ["init", "-q", "-b", "main"])[1])
    check(started == 1 and code == 0 and os.path.isdir(f"{repo}/.git"), "git: init")
    write(f"{repo}/a.txt", "hello\n")
    started, code, out, err = git_result(run_git(agent, repo, ["status", "--porcelain"], {"LC_ALL": "C"})[1])
    check(code == 0 and out == b"?? a.txt\n", "git: status, its stdout")
    started, code, out, err = git_result(run_git(agent, repo, ["hash-object", "--stdin"], data=b"hello\n")[1])
    check(code == 0 and out.strip() == b"ce013625030ba8dba906f756967f9e9ca394464a", "git: the input on stdin")
    started, code, out, err = git_result(run_git(agent, repo, ["config", "--get", "x.y"],
                                                 {"GIT_CONFIG_PARAMETERS": "'x.y=from-env'"})[1])
    check(code == 0 and out.strip() == b"from-env", "git: the variables given")
    started, code, out, err = git_result(run_git(agent, repo, ["no-such-command"])[1])
    check(started == 1 and code != 0 and b"not a git command" in err, "git: its stderr and exit code")
    check(error_code(run_git(agent, f"{root}/missing", ["status"])[1]) == NOT_FOUND, "git: a folder that is not there")
    # A long one, cancelled: killed, with exit code -1.
    rid = agent.send(RUN_GIT, s(repo) + struct.pack("<I", 2) + s("hash-object") + s("--stdin") + struct.pack("<I", 0)
                     + s(b"x" * (1 << 16)))
    agent.collect(rid, RUN_GIT)
    payload = s(repo) + struct.pack("<I", 3) + s("-c") + s("alias.wait=!sleep 30") + s("wait")
    payload += struct.pack("<I", 0) + s(b"")
    rid = agent.send(RUN_GIT, payload)
    time.sleep(0.5)
    start = time.time()
    agent.send(CANCEL, struct.pack("<I", rid))
    started, code, out, err = git_result(agent.collect(rid, RUN_GIT, timeout=10))
    check(code == -1 and time.time() - start < 5, f"git: cancelled, in {1000 * (time.time() - start):.0f} ms")


# TM-05: a terminal on the server: the shell's output, typed input, its size, what runs and where,
# hung up by Cancel, and its exit code.
def test_terminal(agent, root):
    folder = f"{root}/term"
    os.makedirs(folder, exist_ok=True)
    rid = agent.send(OPEN_TERMINAL, s(folder) + struct.pack("<II", 24, 80) + struct.pack("<I", 1) + s("PLUMA_TEST=yes"))
    seen = b""

    def until(text, timeout=10):
        nonlocal seen
        deadline = time.time() + timeout
        while text not in seen and time.time() < deadline:
            try:
                t, p = agent.queue(rid).get(timeout=max(0.05, deadline - time.time()))
            except queue.Empty:
                break
            if t == OUTPUT:
                seen += p[5:]
            elif t in (EXITED, ERROR):
                return t, p
        return None

    def type_(text):
        agent.send(TERMINAL_INPUT, struct.pack("<I", rid) + s(text))

    type_("echo he''llo $PLUMA_TEST; stty size\n")
    until(b"24 80")
    check(b"hello yes" in seen and b"24 80" in seen, "terminal: the shell's output, the variables, its size")
    agent.send(TERMINAL_RESIZE, struct.pack("<III", rid, 30, 100))
    type_("stty size\n")
    until(b"30 100")
    check(b"30 100" in seen, "terminal: resized")
    # What runs and where: from /proc on Linux and libproc on macOS (not known elsewhere yet).
    if sys.platform.startswith("linux") or sys.platform == "darwin":
        deadline = time.time() + 5  # the stty before may still be in front a moment
        while True:
            [(t, p)] = agent.request(TERMINAL_STATE, struct.pack("<I", rid))
            r = Payload(p)
            program, where, others = r.str(), r.str(), r.take("<B")
            if program in (b"sh", b"bash", b"dash") or time.time() > deadline:
                break
            time.sleep(0.1)
        check(t == TERMINAL_STATE_REPLY and program in (b"sh", b"bash", b"dash") and os.path.realpath(where.decode()) == folder
              and others == 0, f"terminal: the shell in front, in its folder ({program.decode()} in {where.decode()})")
        type_("cd .. && sleep 30\n")
        deadline = time.time() + 5
        while time.time() < deadline:
            [(t, p)] = agent.request(TERMINAL_STATE, struct.pack("<I", rid))
            r = Payload(p)
            program, where, others = r.str(), r.str(), r.take("<B")
            if program == b"sleep":
                break
            time.sleep(0.1)
        check(program == b"sleep" and others == 1 and os.path.realpath(where.decode()) == root,
              f"terminal: a command in front, where it runs ({program.decode()} in {where.decode()})")
    else:
        print(f"skip  terminal: what runs and where ({sys.platform})")
        type_("sleep 30\n")
    start = time.time()
    agent.send(CANCEL, struct.pack("<I", rid))
    end = until(b"\0never", timeout=10)
    check(end is not None and end[0] == EXITED and time.time() - start < 5, "terminal: hung up")
    [(t, p)] = agent.request(TERMINAL_STATE, struct.pack("<I", rid))
    check(t == TERMINAL_STATE_REPLY and Payload(p).str() == b"", "terminal: gone once it ended")

    rid = agent.send(OPEN_TERMINAL, s(f"{root}/not-there") + struct.pack("<III", 24, 80, 0))
    seen = b""
    type_("pwd; exit 3\n")
    end = until(b"\0never", timeout=10)
    started, code = struct.unpack("<Bi", end[1]) if end and end[0] == EXITED else (0, 0)
    check(end is not None and end[0] == EXITED and started == 1 and code == 3, f"terminal: its exit code ({code})")
    check(os.path.expanduser("~").encode() in seen, "terminal: a folder not there: the home folder")


def test_errors(agent):
    check(error_code(agent.request(99)) == INVALID, "an unknown request: Invalid")
    check(error_code(agent.request(STAT, b"\x05\x00")) == INVALID, "a malformed one: Invalid")
    check(agent.request(HELLO)[-1][0] == HELLO_REPLY, "and the agent keeps going")


# R-06: an agent cleans up the other versions that no agent runs from.
def test_install(exe):
    with tempfile.TemporaryDirectory() as tmp:
        base = os.path.realpath(tmp)
        mine = f"{base}/9.9.9-aaaaaaaaaaaa"
        os.makedirs(mine)
        shutil.copy(exe, f"{mine}/plumacode-agent")
        old = f"{base}/0.1.0-bbbbbbbbbbbb"
        busy = f"{base}/0.2.0-cccccccccccc"
        fresh = f"{base}/0.3.0-dddddddddddd"
        other = f"{base}/not-an-agent"
        for d in (old, busy, fresh, other):
            os.makedirs(d)
            write(f"{d}/plumacode-agent", "x")
        long_ago = time.time() - 3600
        for d in (old, busy, other):
            os.utime(d, (long_ago, long_ago))
        # `busy` is held by a running agent (started with a folder to clean that does not exist).
        shutil.copy(exe, f"{busy}/plumacode-agent")
        holder = subprocess.Popen([f"{busy}/plumacode-agent", f"{base}/elsewhere"], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE)
        holder.stdout.read(4)
        os.utime(busy, (long_ago, long_ago))
        a = Agent(f"{mine}/plumacode-agent", base)
        a.queue(0).get(timeout=10)
        check(not os.path.exists(old), "install: an old version nobody runs is removed")
        check(os.path.exists(busy), "install: a version an agent runs from stays")
        check(os.path.exists(fresh), "install: one installed minutes ago stays")
        check(os.path.exists(other), "install: other folders are not touched")
        for p in (a.p, holder):
            p.stdin.close()
            p.wait(timeout=5)


main()
