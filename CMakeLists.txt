cmake_minimum_required(VERSION 3.20)
project(tiny-riscv-os LANGUAGES C ASM)

# Flags shared by the kernel and user programs (both freestanding RISC-V).
set(RISCV_FLAGS
    -Wall -Wextra
    -ffreestanding -nostdlib -fno-common -fno-stack-protector
    -mcmodel=medany -O2 -g
    -march=rv64gc -mabi=lp64d
)

# --- User program -----------------------------------------------------------
# A freestanding U-mode program, linked at USER_TEXT and flattened to a raw
# binary that the kernel embeds and copies into the user address space.
add_executable(fstest.elf
    user/usys.S
    user/fstest.c
)
target_include_directories(fstest.elf PRIVATE src user)
target_compile_options(fstest.elf PRIVATE ${RISCV_FLAGS})
target_link_options(fstest.elf PRIVATE
    -nostdlib -ffreestanding -fuse-ld=lld
    -T ${CMAKE_SOURCE_DIR}/user/user.ld
)
set_target_properties(fstest.elf PROPERTIES LINK_DEPENDS ${CMAKE_SOURCE_DIR}/user/user.ld)

find_program(LLVM_OBJCOPY NAMES llvm-objcopy objcopy REQUIRED)
set(FSTEST_BIN ${CMAKE_BINARY_DIR}/fstest.bin)
add_custom_command(OUTPUT ${FSTEST_BIN}
    COMMAND ${LLVM_OBJCOPY} -O binary $<TARGET_FILE:fstest.elf> ${FSTEST_BIN}
    DEPENDS fstest.elf
    COMMENT "Flattening user program -> fstest.bin"
)
add_custom_target(fstest_bin DEPENDS ${FSTEST_BIN})

# uprog.S .incbin's fstest.bin; give it the build dir on the include path and
# make it rebuild when the binary changes.
set_source_files_properties(user/uprog.S PROPERTIES
    OBJECT_DEPENDS ${FSTEST_BIN}
    COMPILE_OPTIONS "-I${CMAKE_BINARY_DIR}"
)

# --- Kernel image -----------------------------------------------------------
add_executable(kernel.elf
    src/entry.S
    src/trap.S
    src/swtch.S
    user/uprog.S
    src/uart.c
    src/printf.c
    src/sbi.c
    src/trap.c
    src/kalloc.c
    src/vm.c
    src/spinlock.c
    src/proc.c
    src/syscall.c
    src/file.c
    src/plic.c
    src/virtio_disk.c
    src/bio.c
    src/log.c
    src/fs.c
    src/main.c
)
add_dependencies(kernel.elf fstest_bin)

target_include_directories(kernel.elf PRIVATE src)

target_compile_options(kernel.elf PRIVATE ${RISCV_FLAGS})

# Link with lld and our linker script; relink if the script changes.
target_link_options(kernel.elf PRIVATE
    -nostdlib -ffreestanding -fuse-ld=lld
    -T ${CMAKE_SOURCE_DIR}/kernel.ld
)
set_target_properties(kernel.elf PROPERTIES LINK_DEPENDS ${CMAKE_SOURCE_DIR}/kernel.ld)

# --- QEMU / inspection targets ---------------------------------------------
set(QEMU qemu-system-riscv64)
# force-legacy=false selects the modern (version 2) virtio-mmio interface our
# driver speaks; QEMU otherwise defaults these transports to legacy (version 1).
set(QEMUOPTS -machine virt -bios default -nographic -smp 4
    -global virtio-mmio.force-legacy=false)

# A blank raw disk backing the virtio-blk device. Created once (only if absent),
# so data written by the kernel persists across runs.
set(FSIMG ${CMAKE_BINARY_DIR}/fs.img)
add_custom_command(OUTPUT ${FSIMG}
    COMMAND qemu-img create -f raw ${FSIMG} 1M
    COMMENT "Creating blank 1 MiB disk image (fs.img)"
)
add_custom_target(fsimg DEPENDS ${FSIMG})

# Attach fs.img as a virtio-mmio block device.
set(DISKOPTS
    -drive file=${FSIMG},if=none,format=raw,id=x0
    -device virtio-blk-device,drive=x0,bus=virtio-mmio-bus.0
)

# Boot in QEMU. Exit with: Ctrl-A then X.
add_custom_target(run
    COMMAND ${QEMU} ${QEMUOPTS} -kernel $<TARGET_FILE:kernel.elf> ${DISKOPTS}
    DEPENDS kernel.elf ${FSIMG}
    USES_TERMINAL                       # give QEMU the console for -nographic
)

# Same, but halt at reset and expose a gdb stub on :1234.
# In another shell: riscv-none-elf-gdb kernel.elf  ->  target remote :1234
add_custom_target(debug
    COMMAND ${QEMU} ${QEMUOPTS} -kernel $<TARGET_FILE:kernel.elf> ${DISKOPTS} -s -S
    DEPENDS kernel.elf ${FSIMG}
    USES_TERMINAL
)

# Disassembly for inspecting the linked image.
add_custom_target(dump
    COMMAND ${CMAKE_OBJDUMP} -d $<TARGET_FILE:kernel.elf>
    DEPENDS kernel.elf
)
