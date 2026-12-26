// monitor/disk.c  |  Check the device path and GPT evidence before publication.
//
// OVMF has exited. The driver has already stopped and the result belongs
// to the monitor. The firmware evidence and native reads bind the result
// to the selected boot partition. See ../driver/docs/README.md.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "disk.h"
#include "../driver/gpt.h"
#include "../hal/q35/route.h"

static bool same(struct disk_conflict *why, const char *field,
                 const void *left, const void *right, unsigned count) {
    const uint8_t *a = left, *b = right;
    for (unsigned i = 0; i < count; ++i) {
        if (a[i] != b[i]) {
            *why = (struct disk_conflict){field, i, a[i], b[i]};
            return false;
        }
    }
    return true;
}

static bool match_identity(const struct handoff *boot, const struct nvme_report *r,
                           const struct nvme_identity *controller, uint16_t requester,
                           struct boot_route *route, struct disk_conflict *why) {
    // An EUI can be zero. Bind the PCI requester and complete Controller
    // identity as well as the Namespace and capacity to the boot evidence.
    *why = (struct disk_conflict){.field = "boot route"};
    if (!r || !controller || !q35_boot_route(boot, requester, route)) return false;
    why->field = "unsupported block format";
    return r->block_bytes == 512 && r->blocks
        && same(why, "namespace", &route->nsid, &r->nsid, sizeof r->nsid)
        && same(why, "EUI", route->eui, r->eui, sizeof r->eui)
        && same(why, "controller", controller, &r->controller, sizeof r->controller)
        && same(why, "blocks", &boot->disk_blocks, &r->blocks, sizeof r->blocks);
}

bool identity_match(const struct handoff *boot, const struct nvme_report *r,
                    const struct nvme_identity *controller, uint16_t requester,
                    struct disk_conflict *why) {
    struct boot_route route;
    return match_identity(boot, r, controller, requester, &route, why);
}

bool boot_match(const struct handoff *boot, const struct nvme_report *r,
                const struct nvme_identity *controller, uint64_t block, uint16_t requester,
                struct disk_conflict *why) {
    struct boot_route route;
    if (!match_identity(boot, r, controller, requester, &route, why)) return false;
    why->field = "block request";
    if (r->mode != NVME_READ_BLOCK || r->lba != block || block >= r->blocks) return false;

    struct gpt_partition esp;
    why->field = "invalid primary GPT";
    return gpt_esp(r, route.partition_number, &esp)
        && same(why, "disk GUID", boot->disk_guid, esp.disk_guid, sizeof boot->disk_guid)
        && same(why, "ESP GUID", route.partition_guid, esp.guid, sizeof route.partition_guid)
        && same(why, "first LBA", &route.first_lba, &esp.first, sizeof esp.first)
        && same(why, "sectors", &route.sectors, &esp.sectors, sizeof esp.sectors)
        && same(why, "GPT header", boot->disk_header, r->header, sizeof boot->disk_header);
}
