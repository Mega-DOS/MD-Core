"""tools/window.py  |  Operate a headless Q35 from a local window.

The Mac viewer and Tk show the same QEMU pixels. Key events only reach
the guest while the window has focus. The launching terminal retains
COM1. See docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import select
import struct
import subprocess
import sys
import time

from keyboard import type_keys
from screen import capture


class MacView:
    """AppKit owns the desktop event loop in a separate host process."""

    def __init__(self):
        source = Path(__file__).resolve().with_name("mac_view.m")
        binary = source.parents[1] / ".build/md-screen"
        subprocess.run(["clang", "-fobjc-arc", "-Wall", "-Wextra", "-Werror",
                        source, "-framework", "AppKit", "-o", binary], check=True)
        self.proc = subprocess.Popen([binary], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.closed = False

    def keys(self):
        # These are private pipes. A literal control byte from COM1 can
        # never become a key press or a viewer command.
        if not select.select([self.proc.stdout], [], [], 0)[0]:
            return ""
        keys = os.read(self.proc.stdout.fileno(), 256)
        if not keys:
            self.closed = True
            if self.proc.wait(timeout=3):
                raise RuntimeError("The native Mac viewer stopped unexpectedly")
        return keys.decode("ascii")

    def paint(self, width, height, rgb):
        self.proc.stdin.write(struct.pack(">cII", b"F", width, height))
        self.proc.stdin.write(rgb)
        self.proc.stdin.flush()

    def busy(self, active):
        self.proc.stdin.write(b"B" if active else b"R")
        self.proc.stdin.flush()

    def close(self):
        # EOF tells the viewer to quit when the terminal exits first.
        try:
            self.proc.stdin.close()
        except BrokenPipeError:
            pass
        self.proc.stdout.close()
        try:
            self.proc.wait(timeout=3)
        except subprocess.TimeoutExpired:
            self.proc.terminate()
            self.proc.wait()


class TkView:
    def __init__(self):
        import tkinter as tk
        self.tk = tk
        self.root = tk.Tk()
        self.closed = False
        self.typed = []
        self.picture = tk.Label(self.root, borderwidth=0, highlightthickness=0, background="black")
        self.picture.pack()
        self.picture.bind("<Button-1>", lambda event: self.picture.focus_set())
        self.busy(False)
        self.root.resizable(False, False)
        self.root.bind("<KeyPress>", self.press)
        self.root.protocol("WM_DELETE_WINDOW", self.quit)

    def quit(self):
        self.closed = True

    def press(self, event):
        special = {"BackSpace": "\b", "Delete": "\x7f", "Return": "\r", "KP_Enter": "\r"}
        char = special.get(event.keysym, event.char)
        if len(char) == 1 and (char in "\b\x7f\r" or " " <= char <= "~"):
            self.typed.append(char)

    def keys(self):
        self.root.update()
        typed = "".join(self.typed)
        self.typed.clear()
        return typed

    def paint(self, width, height, rgb):
        header = f"P6\n{width} {height}\n255\n".encode()
        self.image = self.tk.PhotoImage(master=self.root, data=header + rgb, format="PPM")
        self.picture.configure(image=self.image)

    def busy(self, active):
        self.root.title("Mega-DOS  •  COM1 transfer  •  :break in Terminal to interrupt"
                        if active else "Mega-DOS  •  Q35  •  PS/2")

    def close(self):
        self.root.destroy()


class Window:
    def __init__(self, view, port, worker):
        self.worker = worker
        self.job = None
        self.view, self.port = view, port
        self.terminal = sys.stdin
        self.pending = bytearray()
        self.loading = False
        self.running = False
        self.handed_off = False
        self.tail = b""
        self.refresh = True
        self.retry = None

    def command(self, line):
        if line == ":quit":
            self.view.closed = True
            return
        if self.handed_off:
            print("GO submitted. Type :quit to end QEMU.", flush=True)
            return
        if self.running and line != ":break":
            print("Program running. Type :break or :quit", flush=True)
            return
        if self.job:
            if line == ":break":
                self.port.cancel.set()
            else:
                print("Transfer in progress. Type :break to interrupt it.", flush=True)
            return
        # Bare LOAD is the manual interruption demo. Until BREAK, keep
        # terminal text and file commands away from its open receiver.
        if self.loading:
            if line != ":break":
                print("Type :break to interrupt LOAD", flush=True)
                return
            self.port.execute("chardev-send-break", id="com1")
            self.port.expect(b"\x15")
            self.port.recover()
            reply = b"INCOMPLETE  COM1 recovered\r\n*"
        elif line.lstrip().lower().startswith((":load", ":save", ":dump")):
            self.port.cancel.clear()
            self.job = self.worker.submit(self.port.operator, line)
            self.view.busy(True)
            return
        else:
            reply = self.port.operator(line)
            if reply is None:
                # update() continues to copy unsolicited COM1 bytes.
                self.handed_off = True
                self.refresh = True
                return
        self.show(reply)

    def show(self, reply):
        self.loading = reply == b"READY LOAD\r\n"
        self.observe(reply)
        sys.stdout.buffer.write(reply)
        sys.stdout.buffer.flush()
        self.refresh = True

    def observe(self, data):
        # The PS/2 operator can launch a test too. A pipe can split
        # either the running announcement or the next prompt.
        self.tail = (self.tail + data)[-16:]
        if self.tail.endswith(b"\r\n*"):
            self.running = False
        elif self.tail.endswith(b"Running\r\n"):
            self.running = True

    def update(self):
        keys = self.view.keys()
        if self.view.closed:
            return
        if keys and not self.job and not self.loading and not self.running:
            type_keys(self.port, keys)
            self.refresh = True
            # QMP may acknowledge a key before the guest paints it. Take
            # a follow-up frame after a burst, then leave QEMU idle.
            self.retry = time.monotonic() + 0.12
        # One worker owns both COM1 and QMP during file I/O. Keep the UI
        # responsive to close and terminal BREAK, but suspend key events,
        # screenshots and serial reads until the worker gives them back.
        if self.job and self.job.done():
            self.show(self.job.result())
            self.job = None
            self.view.busy(False)
        readers = [] if self.job else [self.port.reader]
        if self.terminal:
            readers.append(self.terminal)
        readable, _, _ = select.select(readers, [], [], 0)
        if not self.job and self.port.reader in readable:
            data = self.port.read()
            if not data:
                self.view.closed = True
                return
            self.observe(data)
            sys.stdout.buffer.write(data)
            sys.stdout.buffer.flush()
            if b"*" in data or data.endswith(b"\n"):
                self.refresh = True
        if self.terminal in readable:
            # Leave host line editing in charge of COM1. A closed input
            # pipe should leave the keyboard window usable.
            data = os.read(self.terminal.fileno(), 4096)
            if not data:
                self.terminal = None
            else:
                self.pending.extend(data)
        # One read can split a path or contain several pasted commands.
        if b"\n" in self.pending:
            line, _, self.pending = self.pending.partition(b"\n")
            self.command(line.rstrip(b"\r").decode())
        if self.retry and time.monotonic() >= self.retry:
            self.refresh = True
            self.retry = None
        if not self.job and self.refresh and not self.view.closed:
            self.view.paint(*capture(self.port))
            self.refresh = False


def operate(port, greeting):
    print("PS/2 in the guest window. COM1 here. Type :break or :quit here to control QEMU.")
    print("Host files  :load NAME PATH   :save NAME PATH   :dump NAME PATH")
    print(greeting.decode(), end="", flush=True)
    view = MacView() if sys.platform == "darwin" else TkView()
    with ThreadPoolExecutor(max_workers=1) as worker:
        window = Window(view, port, worker)
        try:
            while not view.closed:
                window.update()
                time.sleep(0.02)
        finally:
            port.cancel.set()
            view.close()
