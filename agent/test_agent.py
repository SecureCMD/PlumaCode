#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 SecureCMD
#
# Protocol smoke test for plumacode-agent, with no dependencies beyond Python 3, so it runs on
# every server system the agent supports (Linux, macOS, FreeBSD).
#
#   test_agent.py PATH-TO-AGENT
#
# Starts the agent on a pipe and checks Hello, Stat, ListTree, Write (atomic, keeps permissions),
# Read and the error replies, in a temporary folder.

import os
import struct
import subprocess
import sys
import tempfile
import time

HELLO, LIST_TREE, READ, WRITE, STAT, QUIT = 1, 2, 3, 4, 5, 6
HELLO_REPLY, TREE_CHUNK, DONE, DATA, ERROR, STAT_REPLY = 0x81, 0x82, 0x83, 0x84, 0x85, 0x86


def s(b):
    return struct.pack("<I", len(b)) + b


class Agent:
    def __init__(self, path):
        self.p = subprocess.Popen([path], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.id = 0

    def send(self, type_, payload=b""):
        self.id += 1
        self.p.stdin.write(struct.pack("<IIB", 5 + len(payload), self.id, type_) + payload)
        self.p.stdin.flush()
        return self.id

    def frame(self):
        size = struct.unpack("<I", self.read(4))[0]
        body = self.read(size)
        return struct.unpack("<I", body[:4])[0], body[4], body[5:]

    def read(self, n):
        data = b""
        while len(data) < n:
            chunk = self.p.stdout.read(n - len(data))
            if not chunk:
                raise SystemExit("agent closed the connection")
            data += chunk
        return data

    def request(self, type_, payload=b""):
        rid = self.send(type_, payload)
        frames = []
        while True:
            fid, t, p = self.frame()
            assert fid == rid, f"reply for {fid}, expected {rid}"
            frames.append((t, p))
            if t in (DONE, ERROR, HELLO_REPLY, STAT_REPLY):
                return frames


def check(cond, what):
    if not cond:
        raise SystemExit(f"FAIL: {what}")
    print(f"ok    {what}")


def strings(p):
    out = []
    while p:
        n = struct.unpack("<I", p[:4])[0]
        out.append(p[4:4 + n].decode())
        p = p[4 + n:]
    return out


def main():
    agent = Agent(os.path.abspath(sys.argv[1]))
    with tempfile.TemporaryDirectory() as root:
        root = os.path.realpath(root)
        for d in range(20):
            os.makedirs(f"{root}/d{d}/sub")
            for f in range(50):
                with open(f"{root}/d{d}/sub/f{f}.txt", "w") as fh:
                    fh.write("x" * f)
        os.symlink("d0", f"{root}/link")

        [(t, p)] = agent.request(HELLO)
        version, system, machine = strings(p)
        check(t == HELLO_REPLY, f"hello: {version} on {system} {machine}")

        [(t, p)] = agent.request(STAT, s(f"{root}/d1/sub/f7.txt".encode()))
        kind, size, mtime = struct.unpack("<BQq", p)
        check(t == STAT_REPLY and kind == 0 and size == 7 and mtime > 0, "stat a file")

        [(t, p)] = agent.request(STAT, s(f"{root}/missing".encode()))
        check(t == ERROR and struct.unpack("<I", p[:4])[0] != 0, "stat a missing file is an error")

        start = time.perf_counter()
        frames = agent.request(LIST_TREE, s(root.encode()))
        entries = {}
        for t, p in frames:
            while t == TREE_CHUNK and p:
                kind, size, _ = struct.unpack("<BQq", p[:17])
                n = struct.unpack("<I", p[17:21])[0]
                entries[p[21:21 + n].decode()] = kind
                p = p[21 + n:]
        ms = (time.perf_counter() - start) * 1000
        check(frames[-1][0] == DONE and len(entries) == 20 * 52 + 1,
              f"list tree: {len(entries)} entries in {ms:.0f} ms")
        check(entries["link"] == 2 and "link/sub" not in entries, "links are listed, not followed")

        target = f"{root}/d2/sub/script.sh"
        with open(target, "w") as fh:
            fh.write("old")
        os.chmod(target, 0o751)
        data = bytes(range(256)) * 4096  # 1 MiB, every byte value
        [(t, _)] = agent.request(WRITE, s(target.encode()) + data)
        check(t == DONE, "write 1 MiB")
        with open(target, "rb") as fh:
            check(fh.read() == data, "written bytes are exact")
        check(os.stat(target).st_mode & 0o7777 == 0o751, "write keeps the permissions")
        check(not [n for n in os.listdir(f"{root}/d2/sub") if "plumacode" in n], "no temporary file left")

        frames = agent.request(READ, s(target.encode()))
        check(frames[-1][0] == DONE and b"".join(p for t, p in frames if t == DATA) == data,
              f"read 1 MiB back in {len(frames) - 1} chunks")

        [(t, _)] = agent.request(WRITE, s(f"{root}/no/such/dir/file".encode()) + b"x")
        check(t == ERROR, "writing into a missing folder is an error")

        [(t, _)] = agent.request(99)
        check(t == ERROR, "an unknown request is an error, and the agent keeps going")
        [(t, _)] = agent.request(HELLO)
        check(t == HELLO_REPLY, "still answering")

        agent.send(QUIT)
        check(agent.p.wait(timeout=5) == 0, "quit")
    print("PASSED")


main()
