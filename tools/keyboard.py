"""tools/keyboard.py  |  Send local key presses through QEMU's keyboard.

Only QMP sees these host events. The guest reads the resulting scan codes
from the emulated PS/2 port. See docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

# QEMU names physical keys. Invert a US layout to get the base key and
# optional Shift for a printable character from the host window.
NAMES = dict(zip("-=[]\\;',./`", (
    "minus", "equal", "bracket_left", "bracket_right", "backslash", "semicolon",
    "apostrophe", "comma", "dot", "slash", "grave_accent")))
NAMES.update({" ": "spc", "\r": "ret", "\b": "backspace", "\x7f": "delete"})
SHIFT = dict(zip("!@#$%^&*()_+{}|:\"<>?~", "1234567890-=[]\\;',./`"))


def tap(port, code, shift=False):
    def event(name, down):
        return {"type": "key", "data": {"key": {"type": "qcode", "data": name}, "down": down}}

    events = [event(code, True), event(code, False)]
    if shift:
        events = [event("shift", True), *events, event("shift", False)]
    port.execute("input-send-event", events=events)


def type_keys(port, text):
    for char in text:
        key = SHIFT.get(char, char.lower())
        tap(port, NAMES.get(key, key), char in SHIFT or char.isupper())
