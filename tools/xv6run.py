#!/usr/bin/env python3
"""Boot xv6 in QEMU, run shell commands, and return their output.

As a module:

    with Xv6(["SCHED=rr", "CPUS=3"]) as vm:
        out = vm.run("schedviz -s")

From the shell:

    tools/xv6run.py SCHED=rr CPUS=3 -- "schedviz mixed" "schedinfo"
"""

import os
import re
import select
import signal
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PROMPT = re.compile(r"^\$ $", re.M)


class Xv6Error(Exception):
    pass


class Xv6:
    def __init__(self, make_args, verbose=False, boot_timeout=60):
        self.make_args = list(make_args)
        self.verbose = verbose
        self.boot_timeout = boot_timeout
        self.proc = None
        self.out = b""

    def __enter__(self):
        self.start()
        return self

    def __exit__(self, *exc):
        self.stop()

    def build(self):
        r = subprocess.run(["make", "-s"] + self.make_args +
                           ["kernel/kernel", "fs.img"], cwd=ROOT,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if r.returncode != 0:
            raise Xv6Error("build failed:\n" +
                           r.stdout.decode("utf-8", "replace"))

    def start(self):
        self.build()
        self.proc = subprocess.Popen(["make", "-s", "qemu"] + self.make_args,
                                     cwd=ROOT, stdin=subprocess.PIPE,
                                     stdout=subprocess.PIPE,
                                     stderr=subprocess.STDOUT,
                                     start_new_session=True)
        if not self._read_until_prompt(0, self.boot_timeout):
            self.stop()
            raise Xv6Error("xv6 did not boot")

    def _read_until_prompt(self, start, timeout):
        deadline = time.time() + timeout
        while True:
            if PROMPT.search(self.out[start:].decode("utf-8", "replace")):
                return True
            left = deadline - time.time()
            if left <= 0:
                return False
            r, _, _ = select.select([self.proc.stdout], [], [], min(left, 0.2))
            if not r:
                continue
            buf = os.read(self.proc.stdout.fileno(), 4096)
            if not buf:
                return False
            self.out += buf
            if self.verbose:
                sys.stderr.write(buf.decode("utf-8", "replace"))

    def run(self, cmd, timeout=120):
        """Run cmd in the xv6 shell; return its output (without the echoed
        command line and the final prompt)."""
        start = len(self.out)
        self.proc.stdin.write((cmd + "\n").encode())
        self.proc.stdin.flush()
        if not self._read_until_prompt(start, timeout):
            raise Xv6Error("timeout running %r" % cmd)
        text = self.out[start:].decode("utf-8", "replace")
        text = PROMPT.split(text)[0]
        lines = text.split("\n")
        if lines and lines[0].strip() == cmd.strip():
            lines = lines[1:]
        return "\n".join(lines)

    def stop(self):
        if self.proc is None:
            return
        for sig in (signal.SIGTERM, signal.SIGKILL):
            try:
                os.killpg(self.proc.pid, sig)
            except ProcessLookupError:
                break
            try:
                self.proc.wait(timeout=3)
                break
            except subprocess.TimeoutExpired:
                pass
        self.proc = None


def main():
    if "--" not in sys.argv:
        print("usage: %s [MAKEVAR=value ...] -- cmd [cmd ...]" % sys.argv[0])
        sys.exit(2)
    i = sys.argv.index("--")
    with Xv6(sys.argv[1:i]) as vm:
        for cmd in sys.argv[i + 1:]:
            sys.stdout.write("$ %s\n%s" % (cmd, vm.run(cmd)))


if __name__ == "__main__":
    main()
