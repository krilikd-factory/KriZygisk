// ELF symbol fixture, second translation unit.
static int fx_dup = 2;
int *fx_dup_b = &fx_dup;
static int fx_ambig_b __asm__("_ZL8fx_ambig.b") = 6;
int *fx_keep_ambig_b = &fx_ambig_b;
__attribute__((noinline, used)) static int fx_local_b(int x) { return x - fx_dup; }
int (*volatile fx_keep_local_b)(int) = fx_local_b;
