// hal/serial.c  |  Run COM1 and wake the monitor on either console input.
//
// One CPU polls the UART with ordinary interrupts masked. It opens a
// brief interrupt window to sleep for input. See docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "uart.h"
#include "hal.h"
#include "q35/apic.h"
#include "execution.h"
#include "board.h"
#include "cpu.h"
#include "keyboard.h"
#include "q35/uart_io.h"

// Only a checked binding can supply normal input. Until then the
// designated port and the board reset are for emergency output only.
static struct console_resources active = {
    .port = COM1_PORT, .clock = COM1_CLOCK, .reset = EMERGENCY_RESET
};
static volatile int condition;
static volatile uint64_t interrupts;

// Every LSR read can acknowledge BREAK, including transmitter polling.
// Only enable interrupts in the idle wait. No concurrent queue consumer.
static uint8_t status(void) {
    uint8_t sample = in8(active.port + LSR);
    condition = uart_condition(condition, sample);
    return sample;
}

[[noreturn]] static void reset_board(void) {
    // Only the board-approved byte can reach this fixed reset port.
    // A missing device, stuck transmitter or failed reset cannot call
    // STOP recursively or return to a command interpreter.
    out8(RESET_PORT, active.reset);
    cpu_halt();
}

void serial_init(void) {
    if (!uart_prepare(active.port, active.clock)) reset_board();
}

void bind_console(const struct console_resources *resources) {
    if (!uart_prepare(resources->port, resources->clock)) reset_board();
    active = *resources;
    condition = 0;
}

void serial_write(uint8_t byte) {
    if (!uart_wait(active.port, 0x20, &condition)) reset_board();
    out8(active.port + DATA, byte);
}

bool serial_write_data(uint8_t byte) {
    // A large export could take seconds. serial_write polls the line
    // status on every byte, so stop at the first observed BREAK or error
    // instead of waiting for the receiver's ACK at the end of the frame.
    serial_write(byte);
    return !condition;
}

[[noreturn]] void stop(const char *reason) {
    const char *prefix = "\r\nSTOP  ";
    while (*prefix) serial_write(*prefix++);
    while (*reason) serial_write(*reason++);
    serial_write('\r');
    serial_write('\n');
    reset_board();
}

void console_interrupt(void) {
    // A pending CPU vector can outlive the UART event. Bit 0 set means
    // nothing is pending. Either way, signal End Of Interrupt to the local
    // APIC at offset B0. A keyboard IRQ uses the same entry and wakes the
    // same loop. Leave both devices' data bytes for console_read.
    if (!(in8(active.port + IIR) & 1)) {
        status();
        ++interrupts;
    }
    console_wake(false);
    acknowledge_interrupt();
}

uint64_t serial_interrupts(void) {
    return interrupts;
}

struct input console_read(void) {
    for (;;) {
        uint8_t sample = status();
        if (condition) {
            // A real BREAK can leave a synthetic zero in the receive FIFO.
            // Test the saved line condition before fetching a data byte.
            int event = condition;
            condition = 0;
            out8(active.port + IIR, 3); // discard uncertain receiver contents
            return (struct input){COM1, event};
        }
        if (sample & 1) return (struct input){COM1, in8(active.port + DATA)};
        int key = keyboard_poll();
        if (key != NO_KEY) return (struct input){KEYBOARD, key};
        console_wake(true);
        cpu_wait();
    }
}

bool process_break(void) {
    // During RUN, drain the UART on each timer tick so ordinary bytes
    // cannot hide a later BREAK or become a command at the next prompt.
    // status() saves the first line condition even on an IRQ path.
    for (unsigned i = 0; i < 16; ++i) {
        uint8_t sample = status();
        if (condition == SERIAL_BREAK) {
            condition = 0;
            out8(active.port + IIR, 3);
            return true;
        }
        condition = 0;
        if (!(sample & 1)) break;
        in8(active.port + DATA);
    }
    return false;
}

int serial_read(void) {
    // Drain key events too. A local Return must never end a frame or
    // submit a half-typed command when the prompt comes back.
    for (;;) {
        struct input event = console_read();
        if (event.source == COM1) return event.byte;
    }
}

int serial_after_reset(void) {
    // Q35 fixture only. Offset 7 is the UART's scratch register. Neither
    // incoming bytes nor BREAK can change it. The trusted QMP adapter
    // observes Q (quarantined), replaces both ends of the COM1 stream,
    // writes C (changed), then sends BREAK to wake the sleeping CPU.
    // The old connection can still deliver an entire, plausible dialogue
    // while we wait. Discard everything, even ENQ or another BREAK.
    out8(active.port + SCR, 'Q');
    while (serial_read() != SERIAL_BREAK || in8(active.port + SCR) != 'C') {}

    // Only now can we discard the last on-device bytes without more old
    // traffic arriving. FIFO control bits 0, 1 and 2 enable the queues
    // and clear receive and transmit respectively. Clear saved errors
    // before inviting the host to send its first new byte.
    out8(active.port + IIR, 7);
    status();
    condition = 0;
    out8(active.port + SCR, 'E');
    int first = serial_read();
    out8(active.port + SCR, 0);
    return first;
}

void route_console(const struct machine *state) {
    start_interrupts(&state->apics, &active);
    if (active.keyboard && state->screen.pixels && keyboard_routable() && keyboard_init())
        enable_input(KEY_INPUT);
    enable_input(UART_INPUT);
    // Enable received data (bit 0) and line status (bit 2, including BREAK).
    out8(active.port + IER, 5);
    if (in8(active.port + IER) != 5) stop("COM1 enable");
}

void quiesce_console(void) {
    cpu_mask_interrupts();
    stop_interrupts();
    // LCR still selects the data registers. Disable UART interrupts,
    // discard queued input and wait for both FIFO and shift register
    // empty (TEMT, bit 6). Leave the port ready for polled output.
    out8(active.port + IER, 0);
    if (in8(active.port + IER) || in8(active.port + LCR) != 3) stop("GO UART");
    out8(active.port + IIR, 3);
    if (!uart_wait(active.port, 0x40, &condition)) reset_board();
}
