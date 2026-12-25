// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.
// Optional local CLI entry for UTM 5's QEMU framework on macOS.
extern void qemu_init(int, char **);
extern int qemu_main_loop(void);
extern void qemu_cleanup(int);
int main(int argc, char **argv) {
    qemu_init(argc, argv);
    int result = qemu_main_loop();
    qemu_cleanup(result);
    return result;
}
