// monitor/tests/test_transfer.c  |  Interrupt each field of a real upload.
//
// Supply the HAL events directly to the same receiver and RAM pool the
// guest uses. See ../docs/README.md for the companion live Q35 checks.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../transfer.h"
#include "../../hal/uart.h"

// The ten-byte example in serial-protocol.md includes literal NUL, SOH,
// STX, ETX, EOT and FF. No payload value has any special significance.
static const uint8_t example[] = {
    1, '1', '0', 2, 0, 1, 2, 3, 4, 28, 29, 30, 31, 255,
    3, '9', '7', '7', 'A', '2', 'C', 'F', '0', 4
};

static int input[64];
static size_t next, count, sent, resets;
static uint8_t output[64];

int serial_read(void) {
    assert(next < count);
    return input[next++];
}

void serial_write(uint8_t byte) {
    assert(sent < sizeof output);
    output[sent++] = byte;
}

bool serial_write_data(uint8_t byte) {
    serial_write(byte);
    return true;
}

int serial_after_reset(void) {
    // Each return represents the first event on a replacement link.
    // A byte other than ENQ or a new line fault must force another reset.
    static const int attempts[] = {6, SERIAL_ERROR, SERIAL_BREAK, 5};
    struct buffer_info b;
    assert(buffer_describe(0, &b) && b.state == INCOMPLETE);
    assert(output[sent-1] == 0x15 && resets < 4);
    return attempts[resets++];
}

static void check(const uint8_t *bytes, size_t n, int fault, size_t prefix, bool complete) {
    assert(!buffer_create("TEST", "10"));
    buffer_id id = buffer_find("TEST");
    assert(!buffer_begin(id, 0));
    next = count = sent = resets = 0;
    assert(n + 1 <= sizeof input / sizeof input[0]);
    for (size_t i = 0; i < n; ++i) input[count++] = bytes[i];
    if (fault) input[count++] = fault;
    assert(receive_upload(id, false, false) == complete);
    assert(next == count);
    assert(resets == (complete ? 0 : 4));
    const char *reply = complete ? "READY LOAD\r\n\006" : "READY LOAD\r\n\025\025\025\025\006";
    assert(sent == strlen(reply) && !memcmp(output, reply, sent));

    struct buffer_info b;
    assert(buffer_describe(0, &b) && b.length == prefix);
    assert(b.state == (complete ? COMPLETE : INCOMPLETE));
    uint8_t byte;
    for (size_t i = 0; i < prefix; ++i)
        assert(buffer_read(id, i, &byte) && byte == example[4+i]);
    assert(!buffer_read(id, prefix, &byte));
    assert(buffer_begin(id, 0)); // Neither result can be overwritten.
    assert(!buffer_drop(id));
}

int main(void) {
    // Inject bit 3 into a ready UART (61 hex). Preserve the indication
    // across a second, clean status read just like transmitter polling.
    int framing = uart_condition(0, 0x69);
    int interrupt = uart_condition(0, 0x71);
    assert(framing == SERIAL_ERROR && interrupt == SERIAL_BREAK);
    assert(!uart_condition(0, 0x61));
    assert(uart_condition(framing, 0x61) == SERIAL_ERROR);
    assert(uart_condition(interrupt, 0x69) == SERIAL_BREAK);
    assert(uart_condition(framing, 0x79) == SERIAL_BREAK);
    assert(uart_condition(0, 0x62) == SERIAL_ERROR);
    assert(uart_condition(0, 0x64) == SERIAL_ERROR);
    check(example, sizeof example, 0, 10, true);
    for (size_t cut = 0; cut < sizeof example; ++cut) {
        size_t prefix = cut <= 4 ? 0 : cut >= 14 ? 10 : cut - 4;
        check(example, cut, interrupt, prefix, false);
        check(example, cut, framing, prefix, false);
    }
    // A bad size is rejected at the first impossible digit. An empty
    // size cannot stand for zero and the receiver never waits for data.
    check((const uint8_t *)"\00111", 3, 0, 0, false);
    check((const uint8_t *)"\001\002", 2, 0, 0, false);
    check((const uint8_t *)"\001-", 2, 0, 0, false);
    check((const uint8_t *)"\n", 1, 0, 0, false);
    puts("Upload passed, BREAK and UART error at all 24 cuts retained only incomplete prefixes");
}
