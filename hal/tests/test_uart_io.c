// hal/tests/test_uart_io.c  |  Exercise the Q35 UART through port I/O.
//
// The fake supplies line status and models the UART's overlapping
// registers. The guest still needs to verify delivery on Q35.
// See ../docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include <assert.h>
#include <setjmp.h>
#include <stdint.h>

static struct fake_uart {
    uint8_t line_status, line_control, interrupt_enable, modem_control;
    uint8_t divisor_low, divisor_high, scratch, fifo_control, fifo_capability;
    bool scratch_stuck, divisor_stuck, latch_stuck;
    unsigned reads, writes;
} device;

static uint8_t in8(uint16_t port) {
    ++device.reads;
    switch (port) {
        case 0x3f8:
            // Presence and configuration must leave DATA to the receiver.
            assert(device.line_control & 0x80);
            return device.divisor_low;
        case 0x3f9: return device.line_control & 0x80 ? device.divisor_high : device.interrupt_enable;
        case 0x3fa: return device.fifo_control & 1 ? 1 | device.fifo_capability : 1;
        case 0x3fb: return device.line_control;
        case 0x3fc: return device.modem_control;
        case 0x3fd: return device.line_status;
        case 0x3ff: return device.scratch;
    }
    assert(false);
    return 0;
}

static jmp_buf halted;
static unsigned reset_byte;

[[noreturn]] static void cpu_halt(void) { longjmp(halted, 1); }

static void out8(uint16_t port, uint8_t data) {
    ++device.writes;
    switch (port) {
        case 0xcf9: reset_byte = data; return;
        case 0x3f8:
            assert(device.line_control & 0x80);
            if (!device.divisor_stuck) device.divisor_low = data;
            return;
        case 0x3f9:
            if (device.line_control & 0x80) device.divisor_high = data;
            else device.interrupt_enable = data;
            return;
        case 0x3fa: device.fifo_control = data; return;
        case 0x3fb: if (!device.latch_stuck) device.line_control = data; return;
        case 0x3fc: device.modem_control = data; return;
        case 0x3ff: if (!device.scratch_stuck) device.scratch = data; return;
    }
    assert(false);
}

#include "../q35/uart_io.h"

static void wait_for_transmitter(void) {
    volatile int condition = 0;
    device.line_status = 0x30; // Transmitter ready and BREAK in the same sample.
    assert(uart_wait(0x3f8, 0x20, &condition));
    assert(condition == SERIAL_BREAK);

    device.reads = 0;
    device.line_status = 0xff; // The idle bus must not look ready or report BREAK.
    condition = 0;
    assert(!uart_wait(0x3f8, 0x20, &condition));
    assert(!condition);
    assert(device.reads == 1);
    assert(uart_sample(COM1_PORT, &condition) == UINT8_MAX && !condition);

    device.reads = 0;
    device.line_status = 0x20; // Can accept data, but the shift register is busy.
    assert(!uart_wait(0x3f8, 0x40, &condition));
    assert(device.reads > 1 && device.reads <= 1000000);
    device.line_status = 0;
    device.reads = 0;
    assert(!uart_wait(COM1_PORT, 0x20, &condition));
    assert(device.reads == 1000000);
    device.line_status = 0x60;
    assert(uart_wait(0x3f8, 0x40, &condition));
    device.line_control = 0x83; // DATA and IER now alias the divisor.
    device.writes = 0;
    assert(!uart_wait(COM1_PORT, 0x20, &condition));
    assert(!uart_disable(COM1_PORT) && !device.writes);
    device.line_control = 3;
    assert(uart_disable(COM1_PORT) && device.writes == 1);
}

static void prepare_designated_uart(void) {
    const struct fake_uart firmware = {
        .line_status = 0x61, .line_control = 0x1a, .interrupt_enable = 1,
        .divisor_low = 12, .divisor_high = 1, .scratch = 0x23, .fifo_capability = 0xc0,
    };
    device = firmware;
    assert(!uart_prepare(0x2f8, 1843200));
    assert(!uart_prepare(0x3f8, 3686400));
    assert(!device.reads && !device.writes);

    device.line_status = 0xff;
    assert(!uart_prepare(0x3f8, 1843200));
    assert(!device.writes);

    device = firmware;
    device.scratch_stuck = true;
    assert(!uart_prepare(0x3f8, 1843200));
    assert(device.interrupt_enable == 1 && !device.modem_control);

    device = firmware;
    device.latch_stuck = true;
    assert(!uart_prepare(0x3f8, 1843200));

    device = firmware;
    device.divisor_stuck = true;
    assert(!uart_prepare(0x3f8, 1843200));
    assert(device.line_control == 0x1a && device.divisor_high == 1);
    assert(device.interrupt_enable == 1 && !device.modem_control);

    device = firmware;
    device.fifo_capability = 0x80; // Original 16550 with unusable FIFOs.
    assert(!uart_prepare(0x3f8, 1843200));
    assert(device.line_control == 0x1a && !device.fifo_control);
    assert(device.divisor_low == 12 && device.divisor_high == 1);
    assert(device.interrupt_enable == 1 && !device.modem_control);

    device = firmware;
    assert(uart_prepare(0x3f8, 1843200));
    assert(device.line_control == 3); // Eight bits, no parity, one stop bit.
    assert(device.divisor_low == 1 && !device.divisor_high);
    assert(!device.interrupt_enable && (device.modem_control & 8));
    assert(device.fifo_control == 7); // FIFO enabled, stale queues cleared.
    assert(!device.scratch);
}

static void failed_diagnostic_stops_once(void) {
    // A returning reset write models hardware that failed to reset.
    // The only possible continuation must be the terminal CPU halt.
    struct console_resources r = {.port = COM1_PORT, .reset = 0x0f};
    device = (struct fake_uart){.line_control = 3};
    volatile int pending = 0;
    if (!setjmp(halted)) {
        uart_send(&r, 'S', &pending);
        assert(false);
    }
    assert(device.reads == 1000000 && device.writes == 1 && reset_byte == 0x0f);
    r.reset = 0; // Hardware disproved the assumed board identity.
    device.writes = 0;
    if (!setjmp(halted)) reset_board(&r);
    assert(device.writes == 0);
}

int main(void) {
    failed_diagnostic_stops_once();
    wait_for_transmitter();
    prepare_designated_uart();
}
