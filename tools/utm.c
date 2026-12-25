// tools/utm.c  |  Start the local UTM emulator from a command line on macOS.
//
// This host program gives the runner the same argument and exit path as
// a standalone QEMU binary. No part enters the guest. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

extern void qemu_init(int, char **);
extern int qemu_main_loop(void);
extern void qemu_cleanup(int);
int main(int argc, char **argv) {
    qemu_init(argc, argv);
    int result = qemu_main_loop();
    qemu_cleanup(result);
    return result;
}
