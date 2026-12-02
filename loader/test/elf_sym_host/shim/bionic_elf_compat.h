// Bionic <elf.h> names that glibc spells per class (bionic/libc/include/elf.h).
#pragma once
#include <elf.h>
#ifndef ELF_ST_TYPE
#define ELF_ST_TYPE(x) ((x) & 0xf)
#endif
