import fcntl
import os
import pty
import re
import select
import signal
import struct
import subprocess
import termios
import time


class Screen:
    def __init__(self, w, h):
        self.size(w, h)
        self.alt = False
        self.cursor = True

    def size(self, w, h):
        self.w, self.h = w, h
        self.cells = [[" "] * w for _ in range(h)]
        self.x = self.y = 0
        self.rest = b""

    def feed(self, data):
        data = self.rest + data
        self.rest = b""
        i = 0
        while i < len(data):
            if data[i] == 27:
                m = re.match(rb"\x1b\[([?0-9;]*)([@-~])", data[i:])
                if not m:
                    if len(data) - i < 20:
                        self.rest = data[i:]
                        return
                    raise AssertionError("odd escape %r" % data[i:i + 20])
                self.csi(m.group(1).decode(), m.group(2).decode())
                i += m.end()
                continue
            if data[i] in b"\r\n":
                self.x = 0
                self.y = min(self.h - 1, self.y + (data[i] == 10))
                i += 1
                continue
            n = 1 if data[i] < 0x80 else 2 if data[i] < 0xE0 else 3 if data[i] < 0xF0 else 4
            if i + n > len(data):
                self.rest = data[i:]
                return
            if not self.alt and self.x >= self.w:
                self.x = 0
                self.y = min(self.h - 1, self.y + 1)
            if self.x >= self.w or self.y >= self.h:
                raise AssertionError("drew outside the screen at %d,%d" % (self.x, self.y))
            self.cells[self.y][self.x] = data[i:i + n].decode("utf-8", "replace")
            self.x += 1
            i += n

    def csi(self, args, op):
        if op == "H":
            y, x = (int(v or 1) for v in (args.split(";") + ["", ""])[:2])
            self.y, self.x = y - 1, x - 1
        elif op == "J":
            self.cells = [[" "] * self.w for _ in range(self.h)]
        elif args == "?1049":
            self.alt = op == "h"
        elif args == "?25":
            self.cursor = op == "h"

    def text(self):
        return "\n".join("".join(r).rstrip() for r in self.cells)


class Term:
    KEYS = {"up": b"\x1b[A", "down": b"\x1b[B", "right": b"\x1b[C", "left": b"\x1b[D", "enter": b"\r", "esc": b"\x1b", "tab": b"\t", "pgup": b"\x1b[5~", "pgdn": b"\x1b[6~", "end": b"\x1b[F", "home": b"\x1b[H", "ctrl-c": b"\x03", "ctrl-u": b"\x15"}

    def __init__(self, argv, w=80, h=24, env=None):
        self.screen = Screen(w or 80, h or 24)
        self.raw = b""
        self.master, self.slave = pty.openpty()
        self.resize(w, h, False)
        self.before = termios.tcgetattr(self.slave)
        full = {k: v for k, v in os.environ.items() if k not in ("DISPLAY", "WAYLAND_DISPLAY", "GOOME_BACKEND", "NO_COLOR")}
        full.update({"TERM": "xterm-256color", "LC_ALL": "C.UTF-8"})
        for k, v in (env or {}).items():
            if v is None:
                full.pop(k, None)
            else:
                full[k] = v

        def own_tty():
            os.setsid()
            fcntl.ioctl(0, termios.TIOCSCTTY, 0)

        self.p = subprocess.Popen(argv, stdin=self.slave, stdout=self.slave, stderr=self.slave, preexec_fn=own_tty, env=full)

    def resize(self, w, h, tell=True):
        fcntl.ioctl(self.master, termios.TIOCSWINSZ, struct.pack("HHHH", h, w, 0, 0))
        if tell:
            self.screen.size(w, h)
            os.kill(self.p.pid, signal.SIGWINCH)

    def pump(self, wait=0.05):
        end = time.time() + 1
        while time.time() < end and select.select([self.master], [], [], wait)[0]:
            try:
                data = os.read(self.master, 65536)
            except OSError:
                return
            if not data:
                return
            self.raw += data
            self.screen.feed(data)

    def wait(self, want, timeout=15):
        end = time.time() + timeout
        while time.time() < end:
            self.pump()
            if want in self.screen.text() and "One moment" not in self.screen.text():
                return self.screen.text()
        raise AssertionError("never saw %r in:\n%s" % (want, self.screen.text()))

    def key(self, *names):
        for n in names:
            os.write(self.master, self.KEYS.get(n) or n.encode())
            self.pump(0.08)
        return self.screen.text()

    def done(self, timeout=10):
        end = time.time() + timeout
        while self.p.poll() is None and time.time() < end:
            self.pump()
        self.pump()
        if self.p.poll() is None:
            self.p.kill()
            raise AssertionError("still running:\n" + self.screen.text())
        return self.p.returncode

    def restored(self):
        return termios.tcgetattr(self.slave) == self.before and not self.screen.alt and self.screen.cursor

    def close(self):
        if self.p.poll() is None:
            self.p.kill()
            self.p.wait()
        os.close(self.master)
        os.close(self.slave)
