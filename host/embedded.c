/* ShellUI controller watcher embedded into the host payload.
 * Path comes from CMake (VOLBRIDGE_SHELLUI_ELF). */
#ifndef VOLBRIDGE_SHELLUI_ELF
#define VOLBRIDGE_SHELLUI_ELF "../build/bin/vol_shellui.elf"
#endif

__asm__(
    ".global vol_shellui_elf_start\n"
    ".type   vol_shellui_elf_start, @object\n"
    ".align  16\n"
    "vol_shellui_elf_start:\n"
    ".incbin \"" VOLBRIDGE_SHELLUI_ELF "\"\n"
    "vol_shellui_elf_end:\n");
