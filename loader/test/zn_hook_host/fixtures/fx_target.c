// Exporter: the function every fixture imports.
__attribute__((visibility("default"))) int fx_target(int x) { return x + 1; }
__attribute__((visibility("default"))) int fx_other(int x) { return x * 2; }
