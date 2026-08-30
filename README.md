# Tiny RISC-V OS

A minimal kernel written from scratch in C for the QEMU `virt` RISC-V machine.

**Status:** M5 (in progress) — filesystem. So far: a virtio-blk driver with
interrupt-driven block I/O (PLIC + `sleep`/`wakeup`), a buffer cache, a
write-ahead log for crash-safe writes, and an inode layer (superblock, block
bitmap, direct/indirect block maps, `readi`/`writei`) over the log. M4 (user
processes: `ecall` → `sys_write`/`sys_exit`) is complete.

## Prerequisites (native Windows — no VM)

The whole toolchain is native Win32. Install via `winget`:
```
winget install --id LLVM.LLVM -e
winget install --id Kitware.CMake -e
winget install --id Ninja-build.Ninja -e
winget install --id SoftwareFreedomConservancy.QEMU -e
```
Two installers don't self-register on `PATH` — add them (User → Path) and reopen
the terminal:
- `C:\Program Files\LLVM\bin`  (clang, lld, llvm-objdump, lldb)
- `C:\Program Files\qemu`      (qemu-system-riscv64)

Record the exact versions you used:
```
clang --version
cmake --version
ninja --version
qemu-system-riscv64 --version
```
Verified working with: Clang 22.1.8, CMake 4.4.0, Ninja 1.13.2,
QEMU 11.0.50. (WSL2/Ubuntu works as a fallback with the equivalent apt
packages: `clang lld llvm cmake ninja-build qemu-system-misc`.)

## Build & run
```
cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/riscv-clang-toolchain.cmake
cmake --build build                    # produces build/kernel.elf
cmake --build build --target run       # boots it under OpenSBI in QEMU
```
Expected output (paging self-test, then a user process and a disk-I/O thread
run concurrently):
```
tiny-riscv-os: hello from S-mode!
M2: Sv39 paging enabled.
M2 selftest: wrote deadbeefcafef00d via VA 0x40000000, read ... via PA ... -- OK
walk va 0x40000000:
  L2 idx 1 pte ... -> pa ...
  L1 idx 0 pte ... -> pa ...
  L0 idx 0 pte ... -> pa ...
hello from U-mode via sys_write!
sys_write: rejected bad user pointer 0x40000000
initcode: exit(0)
fs: blank disk -- formatting
fs: size=1024 nblocks=977 ninodes=200 inodestart=33 bmapstart=46
fs: inode 1 write+read 13 blocks (size=13312) -- OK
```
The `run`/`debug` targets attach a 1 MiB raw disk (`build/fs.img`, created once
by the `fsimg` step) as a virtio-mmio block device, forced to the modern
(version 2) interface with `-global virtio-mmio.force-legacy=false`. The kernel
formats a blank disk on first boot, so that `fs: … formatting` line appears only
once; later boots skip it and hand out the next free inode (inode 2, 3, …),
which is itself proof the filesystem persists. To start over, delete
`build/fs.img` and let the `fsimg` step recreate it blank.

Two things run under the scheduler: the U-mode `initcode` process and a kernel
`fs_test` thread. `initcode` makes three syscalls — a `sys_write` that prints
the greeting, a second `sys_write` with a deliberately unmapped pointer (the
kernel validates it in `copyin` and returns −1 instead of faulting), and
`sys_exit`, which retires the process. `fs_test` mounts the filesystem, allocates
a file inode, writes 13 blocks through `writei` (past the 12 direct blocks, so
the indirect block is exercised) each as its own log transaction, then reads them
back and verifies. Its disk I/O **sleeps** until the disk's PLIC interrupt wakes
it — so the greeting (printed while `fs_test` is asleep) appears before the fs
lines. `fs_test` powers the machine off when done, so QEMU exits on its own. (If
you need to quit a hung run, use **Ctrl-A** then **X**.)

> Clang is inherently a cross-compiler — the RISC-V target is selected by
> `cmake/riscv-clang-toolchain.cmake` (triple `riscv64-unknown-elf`), so no
> separate cross-toolchain is needed. CMake is the single cross-platform build
> (Windows, WSL2/Linux, macOS); to use GCC instead, point the toolchain file's
> compiler vars at `riscv64-unknown-elf-gcc` and reconfigure.

## Debug
```
cmake --build build --target debug     # QEMU halts at reset, gdb stub on :1234
# in another shell (LLDB ships with LLVM):
lldb build/kernel.elf
(lldb) gdb-remote 1234
(lldb) breakpoint set --name kernel_main
(lldb) continue
```
`cmake --build build --target dump` disassembles the linked image
(`llvm-objdump`). Inspect load addresses with
`llvm-readobj --program-headers build/kernel.elf` (this LLVM package omits
`llvm-readelf`).

## How it boots
1. QEMU starts; the built-in **OpenSBI** firmware runs in M-mode at
   `0x80000000`.
2. OpenSBI jumps to the loaded kernel at **`0x80200000`** in **S-mode**
   (this is why `kernel.ld` links at `0x80200000`, not `0x80000000`).
3. `src/entry.S` (`.text.entry`, kept first by the linker script) sets `sp`,
   zeroes `.bss`, and calls `kernel_main`.
4. `kernel_main` prints via the NS16550 UART at `0x10000000` (MMIO), installs
   the trap vector (`stvec`), and arms the timer.
5. Each S-mode timer interrupt traps into `kernelvec` (`src/trap.S`) →
   `trap_handler` (`src/trap.c`), which prints a tick and re-arms the timer via
   the SBI `set_timer` call. A synchronous exception is decoded
   (`scause/sepc/stval`) and halted instead of silently looping.
6. Before the timer is armed, `kinit` (`src/kalloc.c`) builds a free list of
   4 KiB pages from the kernel's end to `PHYSTOP`, and `kvminit`/`kvminithart`
   (`src/vm.c`) build an Sv39 kernel page table (identity-mapping kernel text
   R+X, the rest of RAM R+W, and the UART/virtio/PLIC/CLINT MMIO) and switch
   paging on.
7. `kernel_main` calls `scheduler` (`src/proc.c`), which round-robins over
   runnable procs. `swtch` (`src/swtch.S`) saves one proc's callee-saved
   registers and restores the next's. A proc runs with interrupts enabled, so
   each timer tick preempts it via `yield`; the scheduler runs with interrupts
   off during a switch so a tick can't corrupt it, but idles with interrupts on
   (via `wfi`) when nothing is runnable, so a device interrupt can wake a
   sleeping proc.
8. `userinit` (`src/proc.c`) creates the first **user process** from the
   `initcode` blob embedded by `user/initcode.S`, mapping it into the low
   (`PTE_U`) part of the page table. The scheduler enters it via `usertrapret`,
   which `sret`s to U-mode. A syscall (`ecall`) or timer trap from user lands in
   `uservec` (`src/trap.S`) → `usertrap` (`src/trap.c`); `syscall` (`src/syscall.c`)
   dispatches `sys_write`/`sys_exit`. To keep M4 small there is no trampoline:
   the kernel stays mapped (non-`U`) in the same table the user runs on, so the
   trap path needs no `satp` switch. `sys_write` copies the user buffer in via
   `copyin`, which validates every user pointer (rejecting anything not mapped
   `PTE_U`) rather than trusting it.

The disk is interrupt-driven. `virtio_disk_init` (`src/virtio_disk.c`) scans the
eight virtio-mmio slots for the block device and configures its split-virtqueue
rings; `plicinit`/`plicinithart` (`src/plic.c`) route the device's IRQ to hart
0's S-mode external line. `virtio_disk_rw` submits a request and `sleep`s; when
the disk finishes it raises an interrupt that the trap path routes (via the
PLIC) to `virtio_disk_intr`, which `wakeup`s the sleeper. `sleep`/`wakeup`
(`src/proc.c`) block and unblock a proc on a wait channel, with interrupts
disabled around the state change so a completion can't be missed.

Above the driver sits the **buffer cache** (`src/bio.c`): a fixed pool of block
buffers on an LRU list. `bread` returns a locked buffer, reading from disk only
on a cache miss; `bwrite` writes a buffer back through the driver; `brelse`
releases it. Each buffer has a sleeplock (built on `sleep`/`wakeup`) held across
its disk I/O so two threads never touch the same block at once — the poor-man's
substitute for the spinlocks that arrive with SMP.

On top of the cache is a **write-ahead log** (`src/log.c`) for crash-safe
writes. A transaction runs between `begin_op` and `end_op`; blocks changed
inside it are handed to `log_write` (which pins them in the cache). When the last
open op ends, `commit` first copies the changed blocks into the log area and
writes the log header — the moment that header lands with a nonzero count, the
transaction is durable — then installs the blocks to their real homes and clears
the header. A crash before the header write loses the whole transaction; a crash
after it is repaired at next boot by `initlog`, which redoes the install. So a
multi-block write is all-or-nothing.

On top of the log is the **inode layer** (`src/fs.c`). The disk is divided (per
the superblock in block 1) into log, inode, bitmap, and data regions; `fsinit`
reads the superblock and, on a blank disk, formats one in-kernel (an offline
`mkfs` host tool is the usual approach, but this native-Windows setup has no
guaranteed host C toolchain, so the kernel does it). `balloc` allocates zeroed
data blocks from the bitmap; `bmap` maps a file offset to a disk block through 12
direct addresses plus one single-indirect block; `ialloc`/`iget`/`ilock`/
`iupdate` manage inodes (cached in a small table, each with a sleeplock);
`readi`/`writei` copy bytes to/from a file, allocating blocks on demand. Every
disk-modifying call runs inside a log transaction, so it is crash-safe.

## Files
```
CMakeLists.txt                   primary build (Clang/LLVM + Ninja)
cmake/riscv-clang-toolchain.cmake  bare-metal RISC-V cross target for CMake
kernel.ld                        linker script (base 0x80200000, .text.entry first)
src/entry.S                      boot entry: set stack, zero .bss, call kernel_main
src/trap.S                       kernel + user trap vectors (save/restore, uservec/userret)
src/trap.c                       trap handlers (timer, external, user), timer setup
src/swtch.S                      thread context switch (callee-saved registers)
src/sbi.c                        SBI ecall wrappers (set_timer, shutdown)
src/kalloc.c                     physical 4 KiB page allocator (free list)
src/vm.c                         Sv39 page tables (walk, mappages, kvminit, copyin)
src/proc.c                       procs + scheduler + userinit + sleep/wakeup
src/syscall.c                    syscall dispatch (sys_write, sys_exit)
src/plic.c                       PLIC driver (device IRQ routing, claim/complete)
src/virtio.h                     virtio-mmio registers + virtqueue layout
src/virtio_disk.c                virtio-blk driver (init, block rw, completion intr)
src/bio.c                        buffer cache (bread/bwrite/brelse over the disk)
src/log.c                        write-ahead log (begin_op/end_op, commit, recovery)
src/fs.c                         inode layer (superblock, bitmap, bmap, readi/writei)
user/initcode.S                  first user program (embedded, runs in U-mode)
src/memlayout.h                  QEMU virt physical memory map + user VA constants
src/riscv.h                      S-mode CSR accessors, paging macros, bit defs
src/uart.c                       polled 16550 UART console
src/printf.c                     tiny freestanding printf
src/main.c                       kernel_main
```

## What's next (rest of M5)
Inodes and block allocation are in place. Remaining: directories and pathname
resolution (`dirlookup`/`dirlink`/`namei`), per-process file descriptors, and the
file syscalls (`open`/`read`/`write`/`close`/`dup`/`fstat`) so a user program can
open a file by name, write, close, reopen, and read it back.
