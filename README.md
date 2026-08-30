# Tiny RISC-V OS

A minimal kernel written from scratch in C for the QEMU `virt` RISC-V machine.

**Status:** M5 (in progress) — filesystem. Stage 1 landed: a virtio-blk driver
reads and writes disk blocks. M4 (user processes: `ecall` → `sys_write`/
`sys_exit`) is complete.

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
Expected output (paging + disk self-tests, then the first user process runs):
```
tiny-riscv-os: hello from S-mode!
M2: Sv39 paging enabled.
M2 selftest: wrote deadbeefcafef00d via VA 0x40000000, read ... via PA ... -- OK
walk va 0x40000000:
  L2 idx 1 pte ... -> pa ...
  L1 idx 0 pte ... -> pa ...
  L0 idx 0 pte ... -> pa ...
M5 disk selftest: wrote+read block 1 (1024 bytes) -- OK
M4: launching first user process (initcode).
hello from U-mode via sys_write!
sys_write: rejected bad user pointer 0x40000000
initcode: exit(0) -- shutting down
```
The `run`/`debug` targets attach a 1 MiB raw disk (`build/fs.img`, created once
by the `fsimg` step) as a virtio-mmio block device, forced to the modern
(version 2) interface with `-global virtio-mmio.force-legacy=false`.
`initcode` runs in U-mode and makes three syscalls: a `sys_write` that prints the
greeting, a second `sys_write` with a deliberately unmapped pointer (the kernel
validates it in `copyin` and returns −1 instead of faulting), and `sys_exit`,
which powers the machine off via SBI — so QEMU exits on its own. (If you need to
quit a hung run, use **Ctrl-A** then **X**.)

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
   R+X, the rest of RAM R+W, and the UART/CLINT MMIO) and switch paging on.
7. `kernel_main` calls `scheduler` (`src/proc.c`), which round-robins over
   runnable procs. `swtch` (`src/swtch.S`) saves one proc's callee-saved
   registers and restores the next's. A proc runs with interrupts enabled, so
   each timer tick preempts it via `yield`; the scheduler itself runs with
   interrupts off so a tick can't corrupt a switch in flight.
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

Before any of the user-facing steps, `virtio_disk_init` (`src/virtio_disk.c`)
scans the eight virtio-mmio slots for the block device and configures its
split-virtqueue rings; a boot self-test then writes a block and reads it back to
prove `virtio_disk_rw` works. Completion is polled for now — interrupt-driven
completion via the PLIC lands with the buffer cache in a later M5 stage.

## Files
```
CMakeLists.txt                   primary build (Clang/LLVM + Ninja)
cmake/riscv-clang-toolchain.cmake  bare-metal RISC-V cross target for CMake
kernel.ld                        linker script (base 0x80200000, .text.entry first)
src/entry.S                      boot entry: set stack, zero .bss, call kernel_main
src/trap.S                       kernel + user trap vectors (save/restore, uservec/userret)
src/trap.c                       trap handlers, timer setup, user trap path
src/swtch.S                      thread context switch (callee-saved registers)
src/sbi.c                        SBI ecall wrappers (set_timer, shutdown)
src/kalloc.c                     physical 4 KiB page allocator (free list)
src/vm.c                         Sv39 page tables (walk, mappages, kvminit, copyin)
src/proc.c                       procs + round-robin scheduler + userinit
src/syscall.c                    syscall dispatch (sys_write, sys_exit)
src/virtio.h                     virtio-mmio registers + virtqueue layout
src/virtio_disk.c                virtio-blk driver (init, block read/write)
user/initcode.S                  first user program (embedded, runs in U-mode)
src/memlayout.h                  QEMU virt physical memory map + user VA constants
src/riscv.h                      S-mode CSR accessors, paging macros, bit defs
src/uart.c                       polled 16550 UART console
src/printf.c                     tiny freestanding printf
src/main.c                       kernel_main
```

## What's next (rest of M5)
The block device is up; the filesystem stack goes on top of it: a buffer cache
with interrupt-driven completion (PLIC), a write-ahead log for crash safety,
inodes + directories + a bitmap allocator, per-process file descriptors, and the
file syscalls (`open`/`read`/`write`/`close`/`dup`/`fstat`) — plus an offline
`mkfs` to build `fs.img`.
