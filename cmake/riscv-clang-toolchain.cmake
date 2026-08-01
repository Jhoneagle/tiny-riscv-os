# Bare-metal RISC-V cross-compile via Clang/LLVM (native Windows friendly).
# Use: cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/riscv-clang-toolchain.cmake

set(CMAKE_SYSTEM_NAME      Generic)      # no host OS: freestanding target
set(CMAKE_SYSTEM_PROCESSOR riscv64)

set(triple riscv64-unknown-elf)

set(CMAKE_C_COMPILER          clang)
set(CMAKE_C_COMPILER_TARGET   ${triple})
set(CMAKE_ASM_COMPILER        clang)
set(CMAKE_ASM_COMPILER_TARGET ${triple})

# Clang links via lld; llvm-objcopy/objdump replace binutils.
set(CMAKE_OBJCOPY llvm-objcopy CACHE FILEPATH "")
set(CMAKE_OBJDUMP llvm-objdump CACHE FILEPATH "")

# The compiler check must NOT try to link a hosted executable (there is no libc).
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

# ISA / ABI / code model shared by C and assembly.
set(_riscv_arch "-march=rv64gc -mabi=lp64d -mcmodel=medany")
set(CMAKE_C_FLAGS_INIT   "${_riscv_arch}")
set(CMAKE_ASM_FLAGS_INIT "${_riscv_arch}")
