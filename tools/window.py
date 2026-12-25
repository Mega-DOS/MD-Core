"""tools/window.py  |  Operate a headless Q35 from a local Tk window.

The window shows QEMU pixels and sends key events only while focused.
The launching terminal retains COM1. See docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

from concurrent.futures import ThreadPoolExecutor
import os
import select
import sys
import tkinter as tk

from keyboard import type_keys
from screen import capture


class Window:
    def __init__(self, root, port, worker):
        self.worker = worker
        self.job = None
        self.root, self.port = root, port
        self.terminal = sys.stdin
        self.pending = bytearray()
        self.loading = False
        self.picture = tk.Label(root, borderwidth=0, highlightthickness=0, background="black")
        self.picture.pack()
        self.picture.bind("<Button-1>", lambda event: self.picture.focus_set())
        root.title("Mega-DOS  •  Q35  •  PS/2")
        root.resizable(False, False)
        root.bind("<KeyPress>", self.press)
        root.protocol("WM_DELETE_WINDOW", root.quit)
        self.refresh = True
        self.retry = None

    def press(self, event):
        if self.job or self.loading:
            return
        # Tk translates the host layout. QEMU turns the corresponding US
        # key presses and releases into scan codes, just as in the tests.
        special = {"BackSpace": "\b", "Delete": "\x7f", "Return": "\r", "KP_Enter": "\r"}
        char = special.get(event.keysym, event.char)
        if len(char) == 1 and (char in "\b\x7f\r" or " " <= char <= "~"):
            type_keys(self.port, char)
            self.refresh = True
            # A key event can be acknowledged before the CPU has painted
            # it. Take one follow-up frame after a burst, then stay idle.
            if self.retry is not None:
                self.root.after_cancel(self.retry)
            self.retry = self.root.after(120, self.repaint)

    def repaint(self):
        self.retry = None
        self.refresh = True

    def paint(self):
        width, height, rgb = capture(self.port)
        header = f"P6\n{width} {height}\n255\n".encode()
        self.image = tk.PhotoImage(master=self.root, data=header + rgb, format="PPM")
        self.picture.configure(image=self.image)
        self.refresh = False

    def command(self, line):
        if line == ":quit":
            self.root.quit()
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
            self.root.title("Mega-DOS  •  COM1 transfer  •  :break in Terminal to interrupt")
            return
        else:
            reply = self.port.operator(line)
        self.show(reply)

    def show(self, reply):
        self.loading = reply == b"READY LOAD\r\n"
        sys.stdout.buffer.write(reply)
        sys.stdout.buffer.flush()
        self.refresh = True

    def poll(self):
        try:
            self.update()
        except (RuntimeError, OSError, UnicodeError) as error:
            print(f"COM1 stopped: {error}", file=sys.stderr)
            self.root.quit()
            return
        self.root.after(20, self.poll)

    def update(self):
        # One worker owns both COM1 and QMP during file I/O. Keep Tk
        # responsive to close and terminal BREAK, but suspend key events,
        # screenshots and serial reads until the worker gives them back.
        if self.job and self.job.done():
            self.show(self.job.result())
            self.job = None
            self.root.title("Mega-DOS  •  Q35  •  PS/2")
        readers = [] if self.job else [self.port.reader]
        if self.terminal:
            readers.append(self.terminal)
        readable, _, _ = select.select(readers, [], [], 0)
        if not self.job and self.port.reader in readable:
            data = self.port.read()
            if not data:
                self.root.quit()
                return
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
        if not self.job and self.refresh:
            self.paint()


def operate(port, greeting):
    print("PS/2 in the guest window. COM1 here. Type :break or :quit here to control QEMU.")
    print("Host files  :load NAME PATH   :save NAME PATH   :dump NAME PATH")
    print(greeting.decode(), end="", flush=True)
    root = tk.Tk()
    with ThreadPoolExecutor(max_workers=1) as worker:
        window = Window(root, port, worker)
        try:
            window.poll()
            root.mainloop()
        finally:
            port.cancel.set()
            root.destroy()
