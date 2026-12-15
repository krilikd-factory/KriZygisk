// ELF symbol fixture, first translation unit (see ../run.sh for the link variants).
#include <stdio.h>

int fx_export_func(int x) { return x + 1; }
int fx_export_data = 42;

// Locals: only in .symtab (and in .gnu_debugdata for the MiniDebugInfo variant).
static int fx_local_counter = 7;
__attribute__((noinline, used)) static int fx_local_func(int x) { return x * fx_local_counter; }
int (*volatile fx_keep_local)(int) = fx_local_func;

// The same local name in both translation units (fx_dup), and prefix families: one unique,
// one with a match in each unit.
static int fx_dup = 1;
int *fx_dup_a = &fx_dup;
static int fx_unique __asm__("_ZL9fx_unique.llvm.1") = 3;
int *fx_keep_unique = &fx_unique;
static int fx_ambig_a __asm__("_ZL8fx_ambig.a") = 4;
int *fx_keep_ambig_a = &fx_ambig_a;

// Two names for one address.
int fx_alias_target(void) { return 5; }
int fx_alias(void) __attribute__((alias("fx_alias_target")));

// A function symbol without a size, and an import.
__asm__(".text\n.globl fx_nosize\n.type fx_nosize,%function\nfx_nosize:\n ret\n");
void fx_call_puts(void) { puts("fx"); }

// Locals the linear .symtab lookups must skip: a function without a size and a sized
// symbol of no type.
__asm__(".text\n.type fx_local_nosize,%function\nfx_local_nosize:\n ret\n"
        ".data\nfx_local_notype:\n .long 0\n.size fx_local_notype, 4\n.text\n");
