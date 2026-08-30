# Embed the compiled user program (flat binary) into the kernel image, bracketed
# by user_start / user_end so proc.c's userinit can copy it into the user address
# space. The .bin is produced by objcopy from fstest.elf; the build passes
# -I<build-dir> so the .incbin path resolves.

.section .text.user,"a",@progbits
.globl user_start
user_start:
.incbin "fstest.bin"
.globl user_end
user_end:
