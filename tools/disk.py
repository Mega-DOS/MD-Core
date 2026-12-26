"""tools/disk.py  |  Put one EFI application on a disposable GPT/FAT32 disk.

Build in memory. All offsets below are relative to the disk or to a view
of its EFI partition. Adapted from MD-Design scripts/probe-uefi/build.py.
See docs/README.md for how the guest finds the file.

Copyright (c) 2026 Mega-DOS contributors. Co-authored with OpenAI Codex.
MIT, see LICENSE. Never attach two copies with the same disk identifiers.
"""

from struct import pack_into
from uuid import UUID
from zlib import crc32

ESP_TYPE = UUID("c12a7328-f81f-11d2-ba4b-00a0c93ec93b").bytes_le


def gpt_disk(*, alternate=False):
    """Build the selected disposable GPT fixture and return its ESP view."""
    # Numbers here are logical blocks of 512 bytes. Leave room for the
    # primary and backup partition tables. Both layouts fit the FAT below.
    if alternate:
        first, length, table_lba, partition = 4096, 122880, 8, 7
        disk_guid = UUID("f9719bb6-e96d-44a5-a679-d452e6382727")
        esp_guid = UUID("f22ae5b6-015e-4c8c-af5b-116236bb0f59")
    else:
        first, length, table_lba, partition = 2048, 131072, 2, 1
        disk_guid = UUID("220ca03b-e151-46ab-9a6b-9a2f752d2d99")
        esp_guid = UUID("621face0-e982-46fa-8695-06b32c278c5d")
    last = first + length + 2048 - 1
    disk = bytearray((last + 1) * 512)
    # A protective MBR entry of type EE marks the GPT disk as occupied
    # for older utilities. The actual partition record goes in entries.
    pack_into("<B3sB3sII", disk, 446, 0, b"\0\2\0", 0xEE, b"\xff" * 3, 1, last)
    disk[510:512] = b"\x55\xaa"
    entries = bytearray(128 * 128)
    pack_into("<16s16sQQQ72s", entries, (partition - 1) * 128,
              ESP_TYPE, esp_guid.bytes_le,
              first, first + length - 1, 0, "EFI System".encode("utf-16le"))
    # The GPT copies point to each other. Each header covers its own
    # location and the checksum of its entry array. Compute the header
    # checksum while its own checksum field is still zero.
    for here, other, table in [(1, last, table_lba), (last, 1, last - 32)]:
        disk[table * 512:table * 512 + len(entries)] = entries
        header = bytearray(92)
        pack_into("<8sIIIIQQQQ16sQIII", header, 0, b"EFI PART", 0x10000, 92, 0, 0,
                  here, other, table_lba + 32, last - 33, disk_guid.bytes_le,
                  table, 128, 128, crc32(entries))
        pack_into("<I", header, 16, crc32(header))
        disk[here * 512:here * 512 + len(header)] = header

    # FAT32, 512-byte clusters, root at cluster 2. Both copies of boot and FSInfo.
    volume = memoryview(disk)[first * 512:(first + length) * 512]
    pack_into("<3s8sHBHBHHBHHHIIIHHIHH12xBBBI11s8s", volume, 0, b"\xeb\x58\x90",
              b"MSWIN4.1", 512, 1, 32, 2, 0, 0, 248, 0, 63, 255, first, length,
              1024, 0, 0, 2, 1, 6, 128, 0, 41, 20261224, b"NO NAME    ", b"FAT32   ")
    volume[510:512] = b"\x55\xaa"
    return disk, volume


def disk_image(image, arch="x86_64", *, alternate=False):
    fallback = {"x86_64": b"BOOTX64 EFI", "aarch64": b"BOOTAA64EFI"}[arch]
    disk, volume = gpt_disk(alternate=alternate)
    # From here on use offsets into the partition. Skip 32 reserved sectors
    # and two 1024-sector FATs. Cluster numbers start at 2, the root directory.
    root = (32 + 2 * 1024) * 512
    eof = 0x0fffffff
    fat = [0x0ffffff8, eof, eof, eof, eof]
    efi, boot = 3, 4

    def offset(cluster):
        return root + (cluster - 2) * 512

    def record(directory, index, name, cluster, size=0):
        pack_into("<11sB14xHI", volume, directory + index * 32,
                  name.ljust(11), 32 if size else 16, cluster, size)

    # Spell the firmware fallback path one directory at a time. FAT short
    # names store eight name bytes followed by three extension bytes. The
    # dot in BOOTX64.EFI is implicit.
    record(root, 0, b"EFI", efi)
    record(offset(efi), 0, b".", efi)
    record(offset(efi), 1, b"..", 0)
    record(offset(efi), 2, b"BOOT", boot)
    record(offset(boot), 0, b".", boot)
    record(offset(boot), 1, b"..", efi)

    # One contiguous chain, followed by free space.
    cluster = len(fat)
    if not image or len(image) > len(volume) - offset(cluster):
        raise ValueError("Invalid image size")
    record(offset(boot), 2, fallback, cluster, len(image))
    fat.extend(range(cluster + 1, cluster + (len(image) + 511) // 512))
    fat.append(eof)
    volume[offset(cluster):offset(cluster) + len(image)] = image
    for sector in (32, 1056):
        pack_into(f"<{len(fat)}I", volume, sector * 512, *fat)
    free = (len(volume) - offset(len(fat))) // 512
    pack_into("<I480xIII12xI", volume, 512, 0x41615252, 0x61417272,
              free, len(fat), 0xAA550000)
    volume[6 * 512:8 * 512] = volume[:1024]
    # Check the actual boot record and bytes in the completed partition.
    # The first data cluster follows the three directory clusters.
    file = offset(boot) + 2 * 32
    if (volume[file:file+11] != fallback or volume[offset(cluster):offset(cluster)+len(image)] != image):
        raise ValueError(f"{arch}: wrong EFI disk payload")
    return disk
