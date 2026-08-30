cmake_minimum_required(VERSION 3.20)
project(tiny-riscv-os LANGUAGES C ASM)

# --- Kernel image -----------------------------------------------------------
add_executable(kernel.elf
    src/entry.S
    src/trap.S
    src/swtch.S
    user/initcode.S
    src/uart.c
    src/printf.c
    src/sbi.c
    src/trap.c
    src/kalloc.c
    src/vm.c
    src/proc.c
    src/syscall.c
    src/main.c
)

target_include_directories(kernel.elf PRIVATE src)

target_compile_options(kernel.elf PRIVATE
    -Wall -Wextra
    -ffreestanding -nostdlib -fno-common -fno-stack-protector
    -mcmodel=medany -O2 -g
    -march=rv64gc -mabi=lp64d
)

# Link with lld and our linker script; relink if the script changes.
target_link_options(kernel.elf PRIVATE
    -nostdlib -ffreestanding -fuse-ld=lld
    -T ${CMAKE_SOURCE_DIR}/kernel.ld
)
set_target_properties(kernel.elf PROPERTIES LINK_DEPENDS ${CMAKE_SOURCE_DIR}/kernel.ld)

# --- QEMU / inspection targets ---------------------------------------------
set(QEMU qemu-system-riscv64)
set(QEMUOPTS -machine virt -bios default -nographic)

# Boot in QEMU. Exit with: Ctrl-A then X.
add_custom_target(run
    COMMAND ${QEMU} ${QEMUOPTS} -kernel $<TARGET_FILE:kernel.elf>
    DEPENDS kernel.elf
    USES_TERMINAL                       # give QEMU the console for -nographic
)

# Same, but halt at reset and expose a gdb stub on :1234.
# In another shell: riscv-none-elf-gdb kernel.elf  ->  target remote :1234
add_custom_target(debug
    COMMAND ${QEMU} ${QEMUOPTS} -kernel $<TARGET_FILE:kernel.elf> -s -S
    DEPENDS kernel.elf
    USES_TERMINAL
)

# Disassembly for inspecting the linked image.
add_custom_target(dump
    COMMAND ${CMAKE_OBJDUMP} -d $<TARGET_FILE:kernel.elf>
    DEPENDS kernel.elf
)
