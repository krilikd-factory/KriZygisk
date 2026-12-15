// Importer: calls fx_target through its PLT/GOT (or GOT only with -fno-plt).
// FX_TAG makes otherwise identical copies distinct files.
int fx_target(int);
int fx_other(int);
#ifndef FX_TAG
#define FX_TAG 0
#endif
__attribute__((visibility("default"))) int fx_user_call(int x) { return fx_target(x) + FX_TAG * 0; }
__attribute__((visibility("default"))) int fx_user_other(int x) { return fx_other(x); }
__attribute__((visibility("default"))) int fx_user_tag(void) { return FX_TAG; }
