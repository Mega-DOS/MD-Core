// microkernel/object_kind.h  |  Classify private resources inside the microkernel.
//
// A tag tells kernel code what kind of resource it has. A grant decides
// who may use it. See README.md for the boundary.
//
// Mega-DOS contributors and OpenAI Codex. MIT, see LICENSE.

#ifndef MD_MICROKERNEL_OBJECT_KIND_H
#define MD_MICROKERNEL_OBJECT_KIND_H

// Private kernel tags. Keep them out of launch records and external formats.
enum md_kernel_object_kind {
    MD_KERNEL_OBJECT_INVALID = 0,
    MD_KERNEL_OBJECT_MONITOR_BUFFER = 1
};

#endif
