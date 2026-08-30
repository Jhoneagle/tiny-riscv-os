# Tiny RISC-V OS

A minimal kernel written from scratch in C for the QEMU `virt` RISC-V machine.

**Status:** M6 — multi-hart / SMP: complete. The kernel boots all four harts
(`-smp 4`), each running its own scheduler on its own stack; kernel threads
migrate freely across harts. Every shared structure (the page-allocator free
list, the process table/scheduler, the buffer cache, the log, the inode and
open-file tables, the disk driver, the console) is now covered by a real
spinlock (`amoswap`) with nested interrupt-disable (`push_off`/`pop_off`), and
harts wake each other with SBI IPIs. A stress test hammers the allocator and
scheduler from six worker threads across all harts with no corruption, and the
M5 filesystem + user round-trip still passes under true concurrency.

Earlier: M5 — filesystem. A U-mode C program opens a file by name, writes,
closes, reopens, and reads the same bytes back through `open`/`read`/`write`/
`close` syscalls, over a virtio-blk driver, buffer cache, write-ahead log, inode
layer, and directories/pathnames — and the data persists across reboots.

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
Expected output (paging self-test, the SMP stress test across all harts, then
the filesystem mount and the user program's file round-trip):
```
tiny-riscv-os: hello from S-mode!
M2: Sv39 paging enabled.
M2 selftest: wrote deadbeefcafef00d via VA 0x40000000, read ... via PA ... -- OK
walk va 0x40000000:
  L2 idx 1 pte ... -> pa ...
  L1 idx 0 pte ... -> pa ...
  L0 idx 0 pte ... -> pa ...
M6: SMP stress test -- 6 workers x 30000 iters over 4 harts
hart 2: online
hart 0: online
hart 3: online
  worker 1 done: 60000 allocs, ran on harts 0xf (1/6)
  ... (each worker's mask 0xf means it ran on all four harts)
M6: stress test OK -- 360000 total allocs, free list intact
fs: size=1024 nblocks=977 ninodes=200 inodestart=33 bmapstart=46
fstest: file round-trip OK
fstest: exit(0)
```
The three `hart N: online` lines come from the non-boot harts (QEMU/OpenSBI picks
the boot hart by lottery, so which id is missing varies from run to run). Each
worker's `harts 0xf` bitmask shows it was scheduled on all four harts — proof
that threads migrate. `fs: blank disk -- formatting` also appears on the very
first boot, before `fs.img` has a filesystem.
The `run`/`debug` targets boot QEMU with `-smp 4` (four harts) and attach a 1 MiB
raw disk (`build/fs.img`, created once by the `fsimg` step) as a virtio-mmio
block device, forced to the modern (version 2) interface with
`-global virtio-mmio.force-legacy=false`. The kernel
formats a blank disk on first boot, so the `fs: … formatting` line appears only
once; on later boots the file is already there and still reads back correctly —
proof the filesystem persists. To start over, delete `build/fs.img` and let the
`fsimg` step recreate it blank.

A kernel `init` thread mounts the filesystem, then launches the U-mode program
`fstest` (`user/fstest.c`, compiled to its own RISC-V ELF, flattened, and
embedded in the kernel image). `fstest` runs entirely in user mode and makes
real syscalls: `open("/hello.txt", O_CREATE|O_RDWR)`, `write`, `close`, then
`open(..., O_RDONLY)`, `read`, `close`, and compares — printing the result via
`write` to the console and ending with `exit`. When it exits, `init` powers the
machine off, so QEMU exits on its own. (If you need to quit a hung run, use
**Ctrl-A** then **X**.)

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
8. A kernel `init` thread mounts the filesystem, then `userinit` (`src/proc.c`)
   creates the first **user process** from the embedded user program
   (`user/fstest.c`, bracketed by `user/uprog.S`), copying it into the low
   (`PTE_U`) part of the page table. The scheduler enters it via `usertrapret`,
   which `sret`s to U-mode. A syscall (`ecall`) or timer trap from user lands in
   `uservec` (`src/trap.S`) → `usertrap` (`src/trap.c`); `syscall`
   (`src/syscall.c`) dispatches it. There is no trampoline: the kernel stays
   mapped (non-`U`) in the same table the user runs on, so the trap path needs no
   `satp` switch. User pointers are never trusted — `copyin`/`copyout`/
   `copyinstr` (`src/vm.c`) translate and validate them (rejecting anything not
   mapped `PTE_U`) and bounce the bytes through the kernel.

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

Directories are just files of `struct dirent { inum, name }`: `dirlookup` scans a
directory for a name, `dirlink` adds one (the formatter seeds the root directory
with `.`/`..`). `namei` resolves an absolute path by walking components from the
root, `dirlookup`-ing each. So a file can be created, linked into the root by
name, and later reopened with `namei("/name")`.

**SMP (M6).** QEMU boots with `-smp 4`. The boot hart (chosen by an OpenSBI
lottery — *not* necessarily hart 0) runs `kernel_main`, builds all the shared
structures, then releases the other harts through the **SBI HSM** `hart_start`
call (`start_secondary_harts`); each enters `_hart_start` (`src/entry.S`) on its
own stack, records its id in `tp`, and joins the scheduler via `hart_main`. Every
hart runs the same round-robin `scheduler` over one shared process table, so a
thread runs on whatever hart picks it up next — threads migrate.

Correctness under true concurrency rests on **spinlocks** (`src/spinlock.c`):
`acquire`/`release` built on `amoswap` (the `__sync` atomics), each bracketed by
`push_off`/`pop_off` — a per-hart nested interrupt-disable that restores the
prior state only when the outermost lock is released. Every shared structure has
a covering lock: the kalloc free list, the process table (one lock guarding all
scheduling state, `sleep`/`wakeup`, and the scheduler scan), the buffer cache,
the log, the inode and open-file tables, the virtio disk, and the console. The
lock order is a strict DAG (subsystem locks → the process-table lock; the log
lock → the buffer-cache lock), so there is no lock-order inversion. `sleep` now
takes the lock guarding its condition and releases it atomically with going to
sleep. `wakeup` marks sleepers runnable and then sends an **SBI IPI** (a
supervisor software interrupt, cleared in the trap handler) to the other harts so
an idle one picks the woken thread up promptly instead of waiting for its next
timer tick. Because the boot hart isn't fixed, device IRQs are enabled on every
hart's PLIC context (the PLIC hands the claim to exactly one); `tp` is reloaded
from the trapframe in `uservec`, since user code can clobber it.

The top layer turns all this into **file descriptors and syscalls**. A
`struct file` (`src/file.c`) is a reference to an inode plus a cursor and access
mode; each process has an `ofile[]` table indexed by fd. `open` (with `O_CREATE`)
resolves or creates the inode, allocates a file and the lowest free fd; `read`/
`write` move bytes via `fileread`/`filewrite` (which `copyout`/`copyin` between
the user buffer and the disk, one block per log transaction); `close` drops the
reference. The user program (`user/fstest.c`) is a freestanding RISC-V binary
with `ecall` stubs (`user/usys.S`), linked at `USER_TEXT` (`user/user.ld`),
flattened to a raw binary, and embedded in the kernel via `user/uprog.S`.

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
src/vm.c                         Sv39 page tables (walk, mappages, copyin/out/instr)
src/spinlock.c                   SMP spinlocks (acquire/release, push_off/pop_off)
src/proc.c                       procs + per-hart scheduler + userinit + sleep/wakeup
src/syscall.c                    syscall dispatch (open/read/write/close/exit)
src/file.c                       open-file objects (filealloc/read/write/close)
src/plic.c                       PLIC driver (device IRQ routing, claim/complete)
src/virtio.h                     virtio-mmio registers + virtqueue layout
src/virtio_disk.c                virtio-blk driver (init, block rw, completion intr)
src/bio.c                        buffer cache (bread/bwrite/brelse over the disk)
src/log.c                        write-ahead log (begin_op/end_op, commit, recovery)
src/fs.c                         inode layer + directories + pathname lookup (namei)
src/fcntl.h                      open() flags (shared with user programs)
user/fstest.c                    user program: file open/write/close/read round-trip
user/usys.S                      user syscall stubs + _start
user/uprog.S                     embeds the compiled user binary into the kernel
user/user.ld                     user linker script (base USER_TEXT)
src/memlayout.h                  QEMU virt physical memory map + user VA constants
src/riscv.h                      S-mode CSR accessors, paging macros, bit defs
src/uart.c                       polled 16550 UART console
src/printf.c                     tiny freestanding printf
src/main.c                       kernel_main
```

## What's next (M7)
Shell + userland — assemble the pieces into an interactive system: `fork`, `exec`
(load an ELF from the M5 filesystem), `wait`, `exit`, plus `pipe` and I/O
redirection; a line-buffered console driver feeding `read` on fd 0; and a tiny
`sh` with a handful of coreutils (`echo`, `cat`, `ls`, `wc`) stored in `fs.img`,
so you can type `ls`, `cat README`, or `echo hi | wc` at a prompt.
