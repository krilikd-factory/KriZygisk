// K17: libFuzzer target for libzygisk's ELF readers (loader/src/common): znn::ElfImage, the ZN
// symbol resolver (section headers, hash tables, .symtab, MiniDebugInfo in .gnu_debugdata via
// xz-embedded), and ElfParser::ElfImage (linker and libc private symbols). The input is written
// to a file; ElfParser finds libraries through /proc/self/maps, so the file is mapped for it.
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

#include <string>

#include "elf_parser.hpp"
#include "elf_util.h"

// Logging goes nowhere: a finding is a sanitizer report, not a log line.
extern "C" int __android_log_print(int, const char *, const char *, ...) { return 0; }

static std::string g_path;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (g_path.empty()) {
        const char *dir = getenv("KZ_FUZZ_TMP");
        g_path = std::string(dir ? dir : "/tmp") + "/libkzfuzz_" + std::to_string(getpid()) + ".so";
    }
    int fd = open(g_path.c_str(), O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return 0;
    if (size) (void) !write(fd, data, size);
    {
        // Every caller in libzygisk (api_newSymbolResolver, resolveLibrarySymbol) checks valid()
        // first and drops an invalid image, so lookup on one is outside the contract.
        znn::ElfImage img(g_path, 0);
        if (img.valid())
            for (const char *s : {"main", "fx_local_func", "__loader_dlopen", "_start"}) (void) img.lookup(s, false);
        if (img.valid()) (void) img.lookup("fx_", true);
    }
    if (size) {
        void *m = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
        if (m != MAP_FAILED) {
            {
                ElfParser::ElfImage img(g_path.substr(g_path.rfind('/') + 1));
                (void) img.findSymbolAddress("main");
                (void) img.findSymbolAddress("__dl__ZL6solist");
            }
            munmap(m, size);
        }
    }
    close(fd);
    return 0;
}
