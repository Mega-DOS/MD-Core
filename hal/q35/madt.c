// hal/q35/madt.c  |  Decode Q35 interrupt routing before touching APIC MMIO.
//
// The caller supplies retained ACPI bytes. This decoder checks the one-CPU
// Q35 profile. See ../docs/README.md#where-the-interrupt-routes-came-from.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#include "madt.h"
#include "acpi.h"

enum { CPU = 0, IO = 1, OVERRIDE = 2, NMI = 4, LOCAL_OVERRIDE = 5 };
enum {
    HEADER = 44, CPU_BYTES = 8, IO_BYTES = 12, OVERRIDE_BYTES = 10,
    NMI_BYTES = 6, LOCAL_OVERRIDE_BYTES = 12,
};
enum {
    REVISION = 3, PC_AT_PICS = 1, CPU_ENABLED = 1, ALL_CPUS = 0xff, CASCADE_IRQ = 2,
    MAX_BYTES = HEADER + CPU_BYTES + IO_BYTES + NMI_BYTES + LOCAL_OVERRIDE_BYTES
        + (Q35_ISA_IRQS - 1) * OVERRIDE_BYTES,
    ACTIVE_LOW = 1u << 13, LEVEL_TRIGGERED = 1u << 15, PAGE_BYTES = 4096,
};

static bool irq_flags(uint16_t value, uint32_t *entry) {
    // MPS INTI packs polarity and trigger as two-bit fields. Zero
    // conforms to this wiring's default, active-high and edge-triggered.
    unsigned polarity = value & 3, trigger = value >> 2 & 3;
    if (value >> 4 || polarity == 2 || trigger == 2) return false;
    *entry = (polarity == 3 ? ACTIVE_LOW : 0) | (trigger == 3 ? LEVEL_TRIGGERED : 0);
    return true;
}

bool q35_madt(const uint8_t *table, size_t bytes, struct madt *out) {
    if (bytes < HEADER || bytes > MAX_BYTES || read_le32(table) != 0x43495041 /* APIC */
        || read_le32(table + 4) != bytes || table[8] != REVISION
        || read_le32(table + 40) != PC_AT_PICS || !checksum(table, (unsigned)bytes)) return false;

    // The header names the local APIC. An ISA override replaces the
    // default identity route, including its polarity and trigger.
    struct madt m;
    m.local = read_le32(table + 36);
    m.overrides = 0;
    for (unsigned irq = 0; irq < Q35_ISA_IRQS; ++irq)
        m.isa[irq] = (struct irq_route){irq, 0};

    bool cpu = false, io = false, nmi = false, local_override = false;
    uint8_t cpu_uid = 0, nmi_uid = 0;
    for (size_t at = HEADER; at < bytes;) {
        if (bytes - at < 2) return false;
        const uint8_t *p = table + at;
        unsigned length = p[1];
        if (length < 2 || length > bytes - at) return false;
        switch (p[0]) {
            case CPU:
                // A single enabled local APIC record describes the BSP.
                // 0xff is the xAPIC physical broadcast destination.
                if (cpu || length != CPU_BYTES || p[3] == 0xff
                    || read_le32(p + 4) != CPU_ENABLED) return false;
                cpu = true;
                cpu_uid = p[2];
                m.cpu_id = p[3];
                break;
            case IO:
                if (io || length != IO_BYTES || p[3]) return false;
                io = true;
                m.io_id = p[2];
                m.io = read_le32(p + 4);
                m.first_gsi = read_le32(p + 8);
                break;
            case OVERRIDE: {
                if (length != OVERRIDE_BYTES || p[2] || p[3] >= Q35_ISA_IRQS
                    || p[3] == CASCADE_IRQ) return false;
                unsigned irq = p[3], bit = 1u << irq;
                struct irq_route *route = &m.isa[irq];
                if ((m.overrides & bit) || !irq_flags(read_le16(p + 8), &route->flags))
                    return false;
                m.overrides |= bit;
                route->gsi = read_le32(p + 4);
                break;
            }
            case NMI:
                // NMI delivery in the local APIC requires edge triggering.
                if (nmi || length != NMI_BYTES || p[5] > 1
                    || !irq_flags(read_le16(p + 3), &m.nmi_flags)
                    || (m.nmi_flags & LEVEL_TRIGGERED)) return false;
                nmi = true;
                nmi_uid = p[2];
                m.lint = p[5];
                break;
            case LOCAL_OVERRIDE:
                if (local_override || length != LOCAL_OVERRIDE_BYTES || read_le16(p + 2))
                    return false;
                local_override = true;
                m.local = read_le64(p + 4);
                break;
            default:
                return false;
        }
        at += length;
    }

    if (!cpu || !io || !nmi || (nmi_uid != ALL_CPUS && nmi_uid != cpu_uid)
        || !m.local || m.local % PAGE_BYTES || m.local > UINT64_MAX - PAGE_BYTES
        || !m.io || m.io % PAGE_BYTES || m.local == m.io)
        return false;

    // On PC/AT, IRQ2 cascades the PICs. The Q35 PIT may therefore
    // occupy GSI2. Every other ISA source needs an unambiguous route.
    for (unsigned irq = 0; irq < Q35_ISA_IRQS; ++irq) {
        if (irq == CASCADE_IRQ) continue;
        if ((m.overrides & (1u << irq)) && m.isa[irq].gsi < m.first_gsi) return false;
        for (unsigned earlier = 0; earlier < irq; ++earlier)
            if (earlier != CASCADE_IRQ && m.isa[irq].gsi == m.isa[earlier].gsi) return false;
    }
    __builtin_memcpy_inline(out, &m, sizeof m);
    return true;
}

static bool in_range(const struct madt *m, unsigned pins, uint32_t gsi) {
    return gsi >= m->first_gsi && gsi - m->first_gsi < pins;
}

bool q35_pin(const struct madt *m, unsigned pins, unsigned source, unsigned *pin) {
    if (source >= Q35_ISA_IRQS || source == CASCADE_IRQ || !pins || pins > Q35_IO_PINS_MAX
        || m->first_gsi > UINT32_MAX - (pins - 1) || !in_range(m, pins, m->isa[source].gsi))
        return false;
    for (unsigned irq = 0; irq < Q35_ISA_IRQS; ++irq)
        if ((m->overrides & (1u << irq)) && !in_range(m, pins, m->isa[irq].gsi)) return false;
    *pin = m->isa[source].gsi - m->first_gsi;
    return true;
}
