#ifndef VIRTIO_H
#define VIRTIO_H

#include <stdint.h>

/* virtio-mmio register offsets and split-virtqueue layout for the modern
 * (version 2) interface, as exposed by QEMU's `virt` machine. Mirrors the
 * subset the xv6-riscv driver uses. All registers are 32-bit. */

#define VIRTIO_MMIO_MAGIC_VALUE     0x000 /* 0x74726976 ("virt") */
#define VIRTIO_MMIO_VERSION         0x004 /* version; must be 2 */
#define VIRTIO_MMIO_DEVICE_ID       0x008 /* 2 == block device */
#define VIRTIO_MMIO_VENDOR_ID       0x00c /* 0x554d4551 ("QEMU") */
#define VIRTIO_MMIO_DEVICE_FEATURES 0x010
#define VIRTIO_MMIO_DRIVER_FEATURES 0x020
#define VIRTIO_MMIO_QUEUE_SEL       0x030 /* select queue, write-only */
#define VIRTIO_MMIO_QUEUE_NUM_MAX   0x034 /* max size of current queue, ro */
#define VIRTIO_MMIO_QUEUE_NUM       0x038 /* size of current queue, wo */
#define VIRTIO_MMIO_QUEUE_READY     0x044 /* ready bit */
#define VIRTIO_MMIO_QUEUE_NOTIFY    0x050 /* write-only */
#define VIRTIO_MMIO_INTERRUPT_STATUS 0x060 /* read-only */
#define VIRTIO_MMIO_INTERRUPT_ACK   0x064 /* write-only */
#define VIRTIO_MMIO_STATUS          0x070 /* read/write */
#define VIRTIO_MMIO_QUEUE_DESC_LOW  0x080 /* physical address for descriptor table */
#define VIRTIO_MMIO_QUEUE_DESC_HIGH 0x084
#define VIRTIO_MMIO_DRIVER_DESC_LOW 0x090 /* physical address for available ring */
#define VIRTIO_MMIO_DRIVER_DESC_HIGH 0x094
#define VIRTIO_MMIO_DEVICE_DESC_LOW 0x0a0 /* physical address for used ring */
#define VIRTIO_MMIO_DEVICE_DESC_HIGH 0x0a4

/* status register bits */
#define VIRTIO_CONFIG_S_ACKNOWLEDGE 1
#define VIRTIO_CONFIG_S_DRIVER      2
#define VIRTIO_CONFIG_S_DRIVER_OK   4
#define VIRTIO_CONFIG_S_FEATURES_OK 8

/* device/driver feature bits we negotiate off */
#define VIRTIO_BLK_F_RO              5
#define VIRTIO_BLK_F_SCSI           7
#define VIRTIO_BLK_F_CONFIG_WCE     11
#define VIRTIO_BLK_F_MQ             12
#define VIRTIO_F_ANY_LAYOUT         27
#define VIRTIO_RING_F_INDIRECT_DESC 28
#define VIRTIO_RING_F_EVENT_IDX     29

/* number of descriptors in the ring (must be a power of two) */
#define NUM 8

/* a single descriptor: points at a buffer and optionally chains to the next */
struct virtq_desc {
    uint64_t addr;
    uint32_t len;
    uint16_t flags;
    uint16_t next;
};
#define VRING_DESC_F_NEXT  1 /* chains to another descriptor via `next` */
#define VRING_DESC_F_WRITE 2 /* device writes this buffer (vs. reads it) */

/* the available ring: descriptor chain heads the driver offers to the device */
struct virtq_avail {
    uint16_t flags;
    uint16_t idx;        /* driver increments after adding a chain head */
    uint16_t ring[NUM];  /* chain heads */
    uint16_t unused;
};

/* the used ring: chain heads the device has finished with */
struct virtq_used_elem {
    uint32_t id;  /* head of the completed descriptor chain */
    uint32_t len;
};
struct virtq_used {
    uint16_t flags;
    uint16_t idx; /* device increments after completing a chain */
    struct virtq_used_elem ring[NUM];
};

/* block-request types and header (first descriptor of every request) */
#define VIRTIO_BLK_T_IN  0 /* read the disk */
#define VIRTIO_BLK_T_OUT 1 /* write the disk */

struct virtio_blk_req {
    uint32_t type;
    uint32_t reserved;
    uint64_t sector; /* 512-byte sector number */
};

#endif /* VIRTIO_H */
