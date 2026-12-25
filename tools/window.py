"""tools/window.py  |  Operate a headless Q35 from a local Tk window.

The window shows QEMU pixels and sends key events only while focused.
The launching terminal retains COM1. See docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

import os
import select
import sys
import tkinter as tk

from keyboard import type_keys
from screen import capture


class Window:
    def __init__(self, root, port):
        self.root, self.port = root, port
        self.terminal = sys.stdin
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

    def poll(self):
        # A keyboard reply can arrive at any time. Poll both sources.
        # Only a transfer failure suspends input to replace the link.
        readers = [self.port.reader]
        if self.terminal:
            readers.append(self.terminal)
        readable, _, _ = select.select(readers, [], [], 0)
        if self.port.reader in readable:
            data = self.port.read()
            if not data:
                self.root.quit()
                return
            # The text window never receives a binary payload. A NAK
            # means an upload aborted. Stop accepting terminal input
            # until the adapter has replaced both queues and seen ACK *.
            if b"\x15" in data:
                try:
                    self.port.recover()
                except Exception as error:
                    print(f"COM1 recovery failed: {error}", file=sys.stderr)
                    self.root.quit()
                    return
                data = data.split(b"\x15")[0] + b"INCOMPLETE  COM1 recovered\r\n*"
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
            elif data.rstrip(b"\r\n") == b":quit":
                self.root.quit()
                return
            elif data.rstrip(b"\r\n") == b":break":
                self.port.execute("chardev-send-break", id="com1")
            else:
                self.port.write(data)
        if self.refresh:
            self.paint()
        self.root.after(20, self.poll)


def operate(port, greeting):
    print("PS/2 in the guest window. COM1 here. Type :break or :quit here to control QEMU.")
    print(greeting.decode(), end="", flush=True)
    root = tk.Tk()
    window = Window(root, port)
    try:
        window.poll()
        root.mainloop()
    finally:
        root.destroy()
