// hal/tests/test_identity.c  |  Check a controller reply against PCI evidence.
//
// The host supplies the first Identify page. Only Q35 proves DMA delivery.
// See ../docs/dma.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include <assert.h>
#include <string.h>
#include "../q35/identity.h"

int main(void) {
    uint8_t page[4096];
    struct nvme_identity id;
    memset(page, 0xa5, sizeof page);
    assert(!strcmp(controller_reply(page, 0x1b36, &id), "DMA allowed write")); // no transfer
    page[0] = 0x36;
    page[1] = 0x1b;
    assert(!strcmp(controller_reply(page, 0x1b36, &id), "DMA allowed write")); // only the vendor arrived
    memset(page + 4, ' ', 68);
    memcpy(page + 4, "MD0001-ALTERNATE-XYZ", 20);
    memcpy(page + 24, "QEMU NVMe Ctrl", 14);
    memcpy(page + 64, "9.0", 3);
    assert(!controller_reply(page, 0x1b36, &id));
    assert(!memcmp(&id, page, sizeof id));
    assert(!strcmp(controller_reply(page, 0x8086, &id), "NVMe controller identity")); // PCI and Identify disagree
    page[23] = 0;
    assert(!strcmp(controller_reply(page, 0x1b36, &id), "DMA allowed write"));
    memset(page + 4, ' ', 20);
    assert(!strcmp(controller_reply(page, 0x1b36, &id), "DMA allowed write"));
}
