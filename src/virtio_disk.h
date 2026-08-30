#ifndef VIRTIO_DISK_H
#define VIRTIO_DISK_H

#include <stdint.h>

/* Block size handed to/from the disk. A multiple of the 512-byte hardware
 * sector; 1024 matches the xv6 filesystem this milestone is heading toward. */
#define BSIZE 1024

void virtio_disk_init(void); /* reset and configure the virtio-blk device */

/* Read or write one BSIZE block synchronously. `data` must be BSIZE bytes in
 * kernel RAM (its physical address is used for DMA). write != 0 writes to disk,
 * otherwise reads into `data`. Polls for completion. */
void virtio_disk_rw(uint64_t blockno, uint8_t *data, int write);

/* Handle a disk completion interrupt (called from the trap path via the PLIC). */
void virtio_disk_intr(void);

#endif /* VIRTIO_DISK_H */
