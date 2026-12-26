"""tools/check_process.py  |  Observe containment across the Q35 command boundary.

Use the hardware view over QMP to check retained state after each
return to the prompt. See docs/README.md.

Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
"""

import re

from check_screen import video_bytes
from check_guest import HELP, banner, check_status, physical, require


def check_refusal(port, reason):
    output, _ = port.proc.communicate(timeout=30)
    require(port.proc.returncode == 0 and b"MEGA-DOS MACHINE MONITOR" not in output
            and output.endswith(f"\r\nSTOP  {reason}\r\n".encode()),
            f"Guest did not refuse before user code: {output[-160:]!r}")
    print(f"STOP   {reason}, reset before user code")


def check_process(port):
    ready = banner(port)
    status = port.line(b"STATUS").decode()
    scratch = int(re.search(r"Physical scratch ([0-9A-F]+)", status)[1], 16)
    require(port.line(f"POKE {scratch:X} 6D".encode()).endswith(b"  6D\r\n*"), "Scratch setup")
    require(port.line(b"CREATE KEEP 1K") == b"OK\r\n*", "Reservation setup")
    require(port.line(b"PUT KEEP 4D44") == b"OK\r\n*", "Buffer setup")
    inventory = port.line(b"BUFFERS")
    for i in range(3):
        reply = port.line(b"TEST USER")
        require(reply == b"User CS 33  exit 51\r\n*", f"Ring 3 exit {i}: {reply!r}")
        require(port.line(b"HELP").decode() == HELP, "Prompt after exit")
        denied = port.line(b"TEST FAULT")
        require(denied == f"User CS 33  fault 14  error 7  address {scratch:X}\r\n*".encode(),
                f"Supervisor write did not fault: {denied!r}")
        require(physical(port, scratch, "b") == [0x6d], "Changed kernel memory")
        require(port.line(b"BUFFERS") == inventory, "Changed reservations")
    check_status(port, ready, port.line(b"STATUS").decode(), video_bytes(port))
    print("User   repeated ring 3 exit, intact scratch, buffers and kernel CPU mappings")


def check_timer(port):
    # Each run keeps a counter in RAX, a register marker and a copy
    # on its stack. A timer must recover it without a voluntary trap.
    for _ in range(3):
        reply = port.line(b"TEST TIMER")
        require(re.fullmatch(rb"Timer 4 preemptions  progress [1-9]\d*  stack intact\r\n"
                             rb"User CS 33  fault 6  error 0\r\n\*", reply),
                f"Failed to resume ring 3: {reply!r}")
        require(port.line(b"TEST USER") == b"User CS 33  exit 51\r\n*", "Lost the next launch")
    print("Timer  four preemptions, preserved progress, fault after resume, relaunch")
