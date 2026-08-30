/* Minimal virtio-blk driver for the QEMU `virt` machine (M5, stage 1).
 *
 * Speaks the modern (version 2) virtio-mmio split-virtqueue protocol. A block
 * request is a 3-descriptor chain: [header][data][status]. We offer the chain
 * on the available ring, notify the device, and poll the used ring for
 * completion. Interrupt-driven completion (PLIC + sleep/wakeup) arrives with
 * the buffer cache in a later stage; polling keeps this first slice small and
 * needs only one request outstanding at a time. */

#include <stdint.h>

#include "kalloc.h"
#include "memlayout.h"
#include "printf.h"
#include "proc.h"
#include "riscv.h"
#include "spinlock.h"
#include "virtio.h"
#include "virtio_disk.h"

/* QEMU's `virt` machine exposes 8 virtio-mmio slots; which one the disk lands
 * in depends on the QEMU version and command line, so we scan for it at init
 * and access registers relative to the discovered base. */
#define VIRTIO_MMIO_STRIDE 0x1000UL
#define VIRTIO_MMIO_COUNT  8

static uint64_t vbase;

/* Access a virtio-mmio register by offset. */
#define R(off) ((volatile uint32_t *)(vbase + (off)))

static struct disk {
    struct virtq_desc *desc;  /* descriptor table (one page) */
    struct virtq_avail *avail; /* available ring (one page) */
    struct virtq_used *used;   /* used ring (one page) */

    char free[NUM];            /* is descriptor i free? */
    uint16_t used_idx;         /* our position in the used ring */

    /* Per-request bookkeeping, indexed by the head descriptor. */
    struct {
        char status; /* device writes 0 here on success */
        char done;   /* set by the poll loop when the request completes */
    } info[NUM];

    struct virtio_blk_req ops[NUM]; /* request headers, one per descriptor */

    struct spinlock lock; /* guards the rings, free map, and per-request info */
} disk;

static void panic(const char *msg)
{
    kprintf("panic: %s\n", msg);
    for (;;)
        __asm__ volatile("wfi");
}

void virtio_disk_init(void)
{
    /* Find the slot holding a modern (version 2) virtio-blk device (id 2). */
    for (int i = 0; i < VIRTIO_MMIO_COUNT; i++) {
        uint64_t b = VIRTIO0 + (uint64_t)i * VIRTIO_MMIO_STRIDE;
        if (*(volatile uint32_t *)(b + VIRTIO_MMIO_MAGIC_VALUE) == 0x74726976 &&
            *(volatile uint32_t *)(b + VIRTIO_MMIO_VERSION) == 2 &&
            *(volatile uint32_t *)(b + VIRTIO_MMIO_DEVICE_ID) == 2 &&
            *(volatile uint32_t *)(b + VIRTIO_MMIO_VENDOR_ID) == 0x554d4551) {
            vbase = b;
            break;
        }
    }
    if (vbase == 0)
        panic("virtio_disk_init: no virtio-blk device in any slot");

    initlock(&disk.lock, "virtio_disk");

    uint32_t status = 0;
    status |= VIRTIO_CONFIG_S_ACKNOWLEDGE;
    *R(VIRTIO_MMIO_STATUS) = status;
    status |= VIRTIO_CONFIG_S_DRIVER;
    *R(VIRTIO_MMIO_STATUS) = status;

    /* Negotiate features: turn off everything we do not implement. */
    uint64_t features = *R(VIRTIO_MMIO_DEVICE_FEATURES);
    features &= ~(1 << VIRTIO_BLK_F_RO);
    features &= ~(1 << VIRTIO_BLK_F_SCSI);
    features &= ~(1 << VIRTIO_BLK_F_CONFIG_WCE);
    features &= ~(1 << VIRTIO_BLK_F_MQ);
    features &= ~(1 << VIRTIO_F_ANY_LAYOUT);
    features &= ~(1 << VIRTIO_RING_F_EVENT_IDX);
    features &= ~(1 << VIRTIO_RING_F_INDIRECT_DESC);
    *R(VIRTIO_MMIO_DRIVER_FEATURES) = features;

    status |= VIRTIO_CONFIG_S_FEATURES_OK;
    *R(VIRTIO_MMIO_STATUS) = status;

    status = *R(VIRTIO_MMIO_STATUS);
    if (!(status & VIRTIO_CONFIG_S_FEATURES_OK))
        panic("virtio_disk_init: device rejected our features");

    /* Configure queue 0. */
    *R(VIRTIO_MMIO_QUEUE_SEL) = 0;
    if (*R(VIRTIO_MMIO_QUEUE_READY))
        panic("virtio_disk_init: queue already ready");

    uint32_t max = *R(VIRTIO_MMIO_QUEUE_NUM_MAX);
    if (max == 0)
        panic("virtio_disk_init: queue 0 has no size");
    if (max < NUM)
        panic("virtio_disk_init: queue too small");

    /* kalloc hands out zeroed, page-aligned, physically-contiguous pages, which
     * is exactly what the split virtqueue rings require. */
    disk.desc = (struct virtq_desc *)kalloc();
    disk.avail = (struct virtq_avail *)kalloc();
    disk.used = (struct virtq_used *)kalloc();
    if (!disk.desc || !disk.avail || !disk.used)
        panic("virtio_disk_init: out of memory for rings");

    *R(VIRTIO_MMIO_QUEUE_NUM) = NUM;
    *R(VIRTIO_MMIO_QUEUE_DESC_LOW) = (uint64_t)disk.desc;
    *R(VIRTIO_MMIO_QUEUE_DESC_HIGH) = (uint64_t)disk.desc >> 32;
    *R(VIRTIO_MMIO_DRIVER_DESC_LOW) = (uint64_t)disk.avail;
    *R(VIRTIO_MMIO_DRIVER_DESC_HIGH) = (uint64_t)disk.avail >> 32;
    *R(VIRTIO_MMIO_DEVICE_DESC_LOW) = (uint64_t)disk.used;
    *R(VIRTIO_MMIO_DEVICE_DESC_HIGH) = (uint64_t)disk.used >> 32;

    *R(VIRTIO_MMIO_QUEUE_READY) = 1;

    for (int i = 0; i < NUM; i++)
        disk.free[i] = 1;

    status |= VIRTIO_CONFIG_S_DRIVER_OK;
    *R(VIRTIO_MMIO_STATUS) = status;
}

/* Grab a free descriptor, or -1 if none. */
static int alloc_desc(void)
{
    for (int i = 0; i < NUM; i++) {
        if (disk.free[i]) {
            disk.free[i] = 0;
            return i;
        }
    }
    return -1;
}

static void free_desc(int i)
{
    disk.desc[i].addr = 0;
    disk.desc[i].len = 0;
    disk.desc[i].flags = 0;
    disk.desc[i].next = 0;
    disk.free[i] = 1;
}

/* Allocate the 3 descriptors a block request needs. */
static int alloc3_desc(int *idx)
{
    for (int i = 0; i < 3; i++) {
        idx[i] = alloc_desc();
        if (idx[i] < 0) {
            for (int j = 0; j < i; j++)
                free_desc(idx[j]);
            return -1;
        }
    }
    return 0;
}

void virtio_disk_rw(uint64_t blockno, uint8_t *data, int write)
{
    uint64_t sector = blockno * (BSIZE / 512);

    acquire(&disk.lock);

    int idx[3];
    if (alloc3_desc(idx) != 0)
        panic("virtio_disk_rw: no free descriptors");

    /* Descriptor 0: the request header (device reads it). */
    struct virtio_blk_req *req = &disk.ops[idx[0]];
    req->type = write ? VIRTIO_BLK_T_OUT : VIRTIO_BLK_T_IN;
    req->reserved = 0;
    req->sector = sector;

    disk.desc[idx[0]].addr = (uint64_t)req;
    disk.desc[idx[0]].len = sizeof(*req);
    disk.desc[idx[0]].flags = VRING_DESC_F_NEXT;
    disk.desc[idx[0]].next = idx[1];

    /* Descriptor 1: the data buffer. On a read the device writes into it. */
    disk.desc[idx[1]].addr = (uint64_t)data;
    disk.desc[idx[1]].len = BSIZE;
    disk.desc[idx[1]].flags = write ? 0 : VRING_DESC_F_WRITE;
    disk.desc[idx[1]].flags |= VRING_DESC_F_NEXT;
    disk.desc[idx[1]].next = idx[2];

    /* Descriptor 2: a one-byte status the device writes (0 == success). */
    disk.info[idx[0]].status = 0xff;
    disk.info[idx[0]].done = 0;
    disk.desc[idx[2]].addr = (uint64_t)&disk.info[idx[0]].status;
    disk.desc[idx[2]].len = 1;
    disk.desc[idx[2]].flags = VRING_DESC_F_WRITE;
    disk.desc[idx[2]].next = 0;

    /* Offer the chain head on the available ring and notify the device. */
    disk.avail->ring[disk.avail->idx % NUM] = idx[0];
    __sync_synchronize();
    disk.avail->idx += 1;
    __sync_synchronize();
    *R(VIRTIO_MMIO_QUEUE_NOTIFY) = 0; /* queue number */

    /* Sleep until the interrupt handler marks this request done. disk.lock
     * guards the done flag, and sleep releases it while blocked, so a completion
     * cannot wake us before we are actually asleep. */
    while (disk.info[idx[0]].done == 0)
        sleep(&disk.info[idx[0]], &disk.lock);

    char st = disk.info[idx[0]].status;
    free_desc(idx[0]);
    free_desc(idx[1]);
    free_desc(idx[2]);

    release(&disk.lock);

    if (st != 0)
        panic("virtio_disk_rw: device reported an error");
}

/* Device-interrupt handler: called from the trap path when the PLIC reports the
 * disk's IRQ. Acks the device, then drains the used ring, waking the sleeper
 * waiting on each completed request. */
void virtio_disk_intr(void)
{
    acquire(&disk.lock);

    /* Acking lets the device raise the interrupt again for future requests. */
    *R(VIRTIO_MMIO_INTERRUPT_ACK) = *R(VIRTIO_MMIO_INTERRUPT_STATUS) & 0x3;
    __sync_synchronize();

    while (disk.used_idx != disk.used->idx) {
        __sync_synchronize();
        int id = disk.used->ring[disk.used_idx % NUM].id;
        disk.info[id].done = 1;
        wakeup(&disk.info[id]); /* acquires ptable_lock: order disk.lock -> ptable */
        disk.used_idx++;
    }

    release(&disk.lock);
}
